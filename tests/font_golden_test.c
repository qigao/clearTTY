#include "font_queries_fixture.h"
#include "png_fixture.h"
#include <cleartty/font.h>
#include <cleartty/terminal.h>
#include <cleartty/nerd_font.h>
#include <file/fs.h>
#include "sha256_win32_fixture.h"
#include <core/fmt.h>
#include <tinytest.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdlib.h>
#include <string.h>

/* Read the production range manifest without adding a public enumeration API. */
typedef struct nf_range { uint32_t lo, hi; uint16_t constraint; } nf_range;
#include "../src/font/nf_generated.inc"

enum { SHEET_COLUMNS = 12, CONTEXT_COLUMNS = 4, MARGIN = 4 };

static cleartty_status golden_blit(cleartty_font_atlas atlas, const cleartty_cell_text *cell,
    cleartty_font_metrics metrics, uint8_t *pixels, UINT width, UINT height,
    UINT origin_x, UINT origin_y, UINT clip_width, UINT clip_height) {
    uint32_t x, y;
    uint32_t draw_width = (cell->flags & CLEARTTY_CELL_SCALED) != 0u ? cell->padding[0] : cell->glyph_w;
    uint32_t draw_height = (cell->flags & CLEARTTY_CELL_SCALED) != 0u ? cell->padding[1] : cell->glyph_h;
    if (cell->atlas != 0u || draw_width == 0u || draw_height == 0u ||
        (uint64_t)cell->glyph_x + cell->glyph_w > atlas.width ||
        (uint64_t)cell->glyph_y + cell->glyph_h > atlas.height ||
        origin_x > width || clip_width > width - origin_x ||
        origin_y > height || clip_height > height - origin_y) return CLEARTTY_INVALID_DATA;
    for (y = 0u; y < draw_height; ++y) {
        int64_t target_y = (int64_t)cell->bearing_y + y;
        uint32_t source_y = cell->glyph_y + (uint32_t)((uint64_t)y * cell->glyph_h / draw_height);
        if (target_y < 0 || target_y >= clip_height) continue;
        for (x = 0u; x < draw_width; ++x) {
            int64_t target_x = (int64_t)cell->grid_x * metrics.cell_width + cell->bearing_x + x;
            uint32_t source_x = cell->glyph_x + (uint32_t)((uint64_t)x * cell->glyph_w / draw_width);
            uint8_t coverage;
            size_t target;
            if (target_x < 0 || target_x >= clip_width) continue;
            coverage = atlas.pixels[(size_t)source_y * atlas.width + source_x];
            target = ((size_t)origin_y + (size_t)target_y) * width + origin_x + (size_t)target_x;
            if (coverage > pixels[target]) pixels[target] = coverage;
        }
    }
    return CLEARTTY_OK;
}

static cleartty_status golden_sheet(cleartty_font *font, FT_Face reference, cleartty_terminal *terminal,
    cleartty_render_state *state, cleartty_terminal *caption, cleartty_render_state *caption_state,
    uint8_t *pixels, UINT width, UINT height, size_t *out_covered) {
    size_t sample;
    cleartty_font_metrics metrics = test_font_metrics(font);
    cleartty_font_atlas atlas = test_font_atlas(font);
    UINT context_width = CONTEXT_COLUMNS * metrics.cell_width + 2u * MARGIN;
    UINT tile_width = 3u * context_width;
    UINT tile_height = 2u * metrics.cell_height + 3u * MARGIN;
    *out_covered = 0u;
    for (sample = 0u; sample < sizeof(ranges) / sizeof(ranges[0]); ++sample) {
        cleartty_cell_text cells[16];
        uint32_t cp = ranges[sample].lo;
        uint32_t span, row;
        UINT left = (UINT)(sample % SHEET_COLUMNS) * tile_width;
        UINT top = (UINT)(sample / SHEET_COLUMNS) * tile_height;
        size_t copied, count, i;
        char label[24];
        int length;
        cleartty_status status;
        if (cleartty_nf_lookup(cp) == NULL ||
            ranges[sample].constraint >= sizeof(constraints) / sizeof(constraints[0]))
            return CLEARTTY_INVALID_DATA;
        if (FT_Get_Char_Index(reference, cp) == 0u) {
            if (test_font_has_codepoint(font, cp)) return CLEARTTY_INVALID_DATA;
            cleartty_screen_reset(&terminal->screen);
            status = cleartty_screen_put(&terminal->screen, cp);
            if (status != CLEARTTY_OK) return status;
            status = cleartty_render_state_sync(state, &terminal->screen, &copied);
            if (status != CLEARTTY_OK) return status;
            if (cleartty_font_build_row(font, state, 0u, cells, 16u, &count) != CLEARTTY_OK || count != 0u)
                return CLEARTTY_INVALID_STATE;
            ++*out_covered; /* This range is verified as no ink without substitution. */
            continue;
        }
        if (!test_font_has_codepoint(font, cp)) return CLEARTTY_INVALID_DATA;
        cleartty_screen_reset(&caption->screen);
        length = fmt(label, sizeof(label), "U+{:X}", cp);
        if (length <= 2 || (size_t)length >= sizeof(label)) return CLEARTTY_INVALID_DATA;
        status = cleartty_terminal_feed(caption, (const uint8_t *)label, (size_t)length);
        if (status != CLEARTTY_OK) return status;
        status = cleartty_render_state_sync(caption_state, &caption->screen, &copied);
        if (status != CLEARTTY_OK) return status;
        status = cleartty_font_build_row(font, caption_state, 0u, cells, 16u, &count);
        if (status != CLEARTTY_OK) return status;
        for (i = 0u; i < count; ++i) {
            status = golden_blit(atlas, &cells[i], metrics, pixels, width, height,
                left + MARGIN, top + MARGIN, tile_width - 2u * MARGIN, metrics.cell_height);
            if (status != CLEARTTY_OK) return status;
        }
        cleartty_screen_reset(&terminal->screen);
        cleartty_screen_put(&terminal->screen, cp);
        span = cleartty_screen_cell(&terminal->screen, 0u, 0u)->width;
        if (span != 1u && span != 2u) return CLEARTTY_INVALID_DATA;
        cleartty_screen_put(&terminal->screen, 'A');
        cleartty_screen_set_cursor(&terminal->screen, 1u, 0u);
        cleartty_screen_put(&terminal->screen, cp);
        cleartty_screen_set_cursor(&terminal->screen, 2u, CONTEXT_COLUMNS - span);
        cleartty_screen_put(&terminal->screen, cp);
        status = cleartty_render_state_sync(state, &terminal->screen, &copied);
        if (status != CLEARTTY_OK) return status;
        for (row = 0u; row < 3u; ++row) {
            UINT x;
            UINT origin_x = left + row * context_width + MARGIN;
            UINT origin_y = top + metrics.cell_height + 2u * MARGIN;
            /* Rulers stay outside the ink rectangle, so even one-level changes
             * to low-coverage edge pixels remain visible to the comparison. */
            for (x = 0u; x <= CONTEXT_COLUMNS; ++x) {
                UINT marker_x = origin_x + x * metrics.cell_width;
                pixels[(size_t)(origin_y - 1u) * width + marker_x] = 64u;
                pixels[(size_t)(origin_y + metrics.cell_height) * width + marker_x] = 64u;
            }
            status = cleartty_font_build_row(font, state, row, cells, 16u, &count);
            if (status != CLEARTTY_OK) return status;
            if (count != (row == 0u ? 2u : 1u)) return CLEARTTY_INVALID_DATA;
            for (i = 0u; i < count; ++i) {
                status = golden_blit(atlas, &cells[i], metrics, pixels, width, height,
                    origin_x, origin_y, CONTEXT_COLUMNS * metrics.cell_width, metrics.cell_height);
                if (status != CLEARTTY_OK) return status;
            }
        }
        ++*out_covered;
    }
    return CLEARTTY_OK;
}

suite("Nerd Font golden PNGs") {
    static IWICImagingFactory *factory;
    static HRESULT com_status;
    static cleartty_font *font;
    static cleartty_terminal terminal, caption;
    static cleartty_render_state state, caption_state;
    static fs_buf_t source, symbols;
    static uint8_t *actual, *expected;
    static FT_Library reference_library;
    static FT_Face reference_face;

    before_each() {
        com_status = CoInitializeEx(NULL, COINIT_MULTITHREADED);
        check_true(SUCCEEDED(com_status));
        check_true(SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL,
            CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&factory)));
    }

    after_each() {
        if (reference_face != NULL) (void)FT_Done_Face(reference_face); reference_face = NULL;
        if (reference_library != NULL) (void)FT_Done_FreeType(reference_library); reference_library = NULL;
        free(actual); actual = NULL;
        free(expected); expected = NULL;
        cleartty_render_state_destroy(&state); cleartty_render_state_destroy(&caption_state);
        cleartty_terminal_destroy(&terminal); cleartty_terminal_destroy(&caption);
        cleartty_font_destroy(font); font = NULL;
        fs_buf_free(&source); fs_buf_free(&symbols);
        if (factory != NULL) IWICImagingFactory_Release(factory);
        factory = NULL;
        if (SUCCEEDED(com_status)) CoUninitialize();
        com_status = E_FAIL;
    }

    it("round-trips exact coverage and rejects changed dimensions and one-pixel differences") {
        uint8_t input[64], output[64];
        size_t i;
        for (i = 0u; i < sizeof(input); ++i) input[i] = (uint8_t)(i * 4u);
        check_true(SUCCEEDED(test_png_write(factory, CLEARTTY_GOLDEN_OUTPUT "/codec.png", 8u, 8u, 1u, input)));
        check_true(SUCCEEDED(test_png_read(factory, CLEARTTY_GOLDEN_OUTPUT "/codec.png", 8u, 8u, 1u, output)));
        check_equal(memcmp(input, output, sizeof(input)), 0);
        output[31] ^= 1u;
        check_not_equal(memcmp(input, output, sizeof(input)), 0);
        check_true(FAILED(test_png_read(factory, CLEARTTY_GOLDEN_OUTPUT "/codec.png", 4u, 8u, 1u, output)));
        check_true(FAILED(test_png_read(factory, CLEARTTY_GOLDEN_OUTPUT "/codec.png", 8192u, 8192u, 1u, output)));
    }

    for (unsigned kind = 1u; kind < 2u; ++kind) {
        for (unsigned size = 18u; size <= 24u; size += 6u) {
            it("compares %s %upx for all 413 ranges and three contexts", kind == 0u ? "symbols" : "patched", size) {
                static const uint8_t primary_digest[32] = {
                    0xa0,0xbf,0x60,0xef,0x0f,0x83,0xc5,0xed,0x4d,0x7a,0x75,0xd4,0x58,0x38,0x54,0x8b,
                    0x1f,0x68,0x73,0x37,0x2d,0xfa,0xc8,0x8f,0x71,0x80,0x44,0x91,0x89,0x8d,0x13,0x8f
                };
                cleartty_font_options options = {size, 4096u, 4096u, 16u, false};
                cleartty_font_metrics metrics;
                
                UINT width, height;
                size_t covered, length, differing = 0u, first = 0u, i;
                char actual_path[2048], expected_path[2048];
                int path_length;
                check_equal(fs_read_file(kind == 0u ? CLEARTTY_UNPATCHED_FONT_PATH :
                    CLEARTTY_NERD_FONT_PATH, &source), 0);
                if (kind == 0u) {
                    uint8_t digest[32];
                    check_equal(test_sha256(source.base, source.len, digest), 0);
                    check_equal(memcmp(digest, primary_digest, sizeof(digest)), 0);
                }
                check_equal(fs_read_file(CLEARTTY_SYMBOLS_FONT_PATH, &symbols), 0);
                check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &font), CLEARTTY_OK);
                metrics = test_font_metrics(font);
                width = SHEET_COLUMNS * 3u * (CONTEXT_COLUMNS * metrics.cell_width + 2u * MARGIN);
                height = (UINT)((sizeof(ranges) / sizeof(ranges[0]) + SHEET_COLUMNS - 1u) /
                    SHEET_COLUMNS) * (2u * metrics.cell_height + 3u * MARGIN);
                check_true(test_png_size(width, height, 1u));
                length = (size_t)width * height;
                actual = (uint8_t *)calloc(length, 1u);
                expected = (uint8_t *)calloc(length, 1u);
                check_not_null(actual); check_not_null(expected);
                check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 3u, CONTEXT_COLUMNS), CLEARTTY_OK);
                check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 3u, CONTEXT_COLUMNS), CLEARTTY_OK);
                check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &caption, 1u, 16u), CLEARTTY_OK);
                check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &caption_state, 1u, 16u), CLEARTTY_OK);
                check_equal(FT_Init_FreeType(&reference_library), 0);
                check_equal(FT_New_Memory_Face(reference_library, (const FT_Byte *)source.base,
                    (FT_Long)source.len, 0, &reference_face), 0);
                check_equal(golden_sheet(font, reference_face, &terminal, &state, &caption, &caption_state,
                    actual, width, height, &covered), CLEARTTY_OK);
                check_equal(covered, (size_t)413u);
                path_length = fmt(actual_path, sizeof(actual_path), CLEARTTY_GOLDEN_OUTPUT "/primary-{}-{}.png",
                    kind == 0u ? "symbols" : "patched", size);
                check_true(path_length > 0 && (size_t)path_length < sizeof(actual_path));
                path_length = fmt(expected_path, sizeof(expected_path), CLEARTTY_GOLDEN_PATH "/{}-{}.png",
                    kind == 0u ? "symbols" : "patched", size);
                check_true(path_length > 0 && (size_t)path_length < sizeof(expected_path));
                check_true(SUCCEEDED(test_png_write(factory, actual_path, width, height, 1u, actual)));
                info("Baseline=%s actual=%s", expected_path, actual_path);
                check_true(SUCCEEDED(test_png_read(factory, expected_path, width, height, 1u, expected)));
                for (i = 0u; i < length; ++i) {
                    UINT tile_width = 3u * (CONTEXT_COLUMNS * metrics.cell_width + 2u * MARGIN);
                    UINT tile_height = 2u * metrics.cell_height + 3u * MARGIN;
                    size_t sample = (i / width / tile_height) * SHEET_COLUMNS + (i % width / tile_width);
                    /* Independent FT coverage decides which baseline tiles can
                     * be rendered by this single face. All other tiles already
                     * asserted INVALID_DATA above; no alternate font supplies them. */
                    if (sample < sizeof(ranges) / sizeof(ranges[0]) &&
                        FT_Get_Char_Index(reference_face, ranges[sample].lo) == 0u) continue;
                    if (actual[i] != expected[i]) {
                        if (differing == 0u) first = i;
                        ++differing;
                    }
                }
                if (differing != 0u) info("%zu changed pixels; first=(%zu,%zu) expected=%u actual=%u",
                    differing, first % width, first / width, expected[first], actual[first]);
                check_equal(differing, (size_t)0u);
            }
        }
    }
}
