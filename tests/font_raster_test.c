#include "font_queries_fixture.h"
#include <cleartty/font.h>
#include <cleartty/terminal.h>
#include <cleartty/hyperlink.h>
#include <cleartty/nerd_font.h>
#include <tinytest.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include "font_fixture.h"
#include <ft2build.h>
#include FT_FREETYPE_H

static const cleartty_font_axes no_axes = {0};

typedef struct font_clone_probe {
    cleartty_font *font;
    const cleartty_render_state *state;
    HANDLE start;
    cleartty_cell_text expected[80];
    size_t count;
    cleartty_status status;
    unsigned completed;
} font_clone_probe;
static DWORD WINAPI font_clone_shape(void *context) {
    font_clone_probe *probe = context;
    if (WaitForSingleObject(probe->start, INFINITE) != WAIT_OBJECT_0) {
        probe->status = CLEARTTY_DEPENDENCY_ERROR; return 1u;
    }
    for (unsigned i = 0u; i < 300u; ++i) {
        cleartty_font *copy = NULL; cleartty_cell_text cells[80]; size_t count;
        probe->status = cleartty_font_clone(cleartty_heap_allocator(), probe->font, &copy);
        if (probe->status != CLEARTTY_OK) return 1u;
        probe->status = cleartty_font_build_row(copy, probe->state, 0u, cells, 80u, &count);
        cleartty_font_destroy(copy);
        if (probe->status != CLEARTTY_OK) return 1u;
        if (count != probe->count || memcmp(cells, probe->expected, count*sizeof(*cells)) != 0) {
            probe->status = CLEARTTY_INVALID_DATA; return 1u;
        }
        ++probe->completed;
    }
    return 0u;
}

static cleartty_status create_configured_test_font(vstr bytes, const cleartty_font_options *options,
    float ratio, cleartty_font **out) {
    const cleartty_font_source source = {bytes, 0u};
    return cleartty_font_create_configured(cleartty_heap_allocator(), source, options, ratio, &no_axes, 0u, out);
}

suite("FreeType atlas and HarfBuzz shaping") {
    static cleartty_font *font;
    static fs_buf_t source;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static cleartty_font *nerd_font;
    static cleartty_font *reference_font;
    static fs_buf_t cjk_source;
    static fs_buf_t symbols_source;
    static FT_Library reference_library;
    static FT_Face reference_face;
    static HANDLE clone_start, clone_threads[2];
    static font_clone_probe clone_probes[2];

    before_each() {
        cleartty_font_options options = {18u, 2048u, 2048u, 80u, true};
        check_equal(test_read_font(&source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len),
                                     &options, &font), CLEARTTY_OK);
        fs_buf_free(&source);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 80u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 80u), CLEARTTY_OK);
    }

    after_each() {
        if (clone_start != NULL) check_true(SetEvent(clone_start) != 0);
        for (size_t i = 0u; i < 2u; ++i) if (clone_threads[i] != NULL) {
            check_equal(WaitForSingleObject(clone_threads[i], INFINITE), WAIT_OBJECT_0);
            check_true(CloseHandle(clone_threads[i]) != 0); clone_threads[i] = NULL;
        }
        if (clone_start != NULL) { check_true(CloseHandle(clone_start) != 0); clone_start = NULL; }
        if (reference_face != NULL) (void)FT_Done_Face(reference_face); reference_face = NULL;
        if (reference_library != NULL) (void)FT_Done_FreeType(reference_library); reference_library = NULL;
        cleartty_render_state_destroy(&state);
        cleartty_terminal_destroy(&terminal);
        cleartty_font_destroy(font);
        cleartty_font_destroy(nerd_font);
        cleartty_font_destroy(reference_font); reference_font = NULL;
        nerd_font = NULL;
        font = NULL;
        fs_buf_free(&source);
        fs_buf_free(&cjk_source);
        fs_buf_free(&symbols_source);
    }



    it("shares immutable atlas data while concurrent clones shape after original destruction") {
        static const char text[] = "office x\xcc\x81\xcc\xa7 Y";
        size_t copied, count; cleartty_cell_text expected[80];
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, sizeof(text)-1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, expected, 80u, &count), CLEARTTY_OK);
        check_equal(cleartty_font_clone(cleartty_heap_allocator(), font, &nerd_font), CLEARTTY_OK);
        check_equal(cleartty_font_clone(cleartty_heap_allocator(), nerd_font, &reference_font), CLEARTTY_OK);
        check_not_equal((void *)font, (void *)nerd_font);
        cleartty_font_atlas a = test_font_atlas(font), b = test_font_atlas(nerd_font), c = test_font_atlas(reference_font);
        check_equal((const void *)a.pixels, (const void *)b.pixels);
        check_equal((const void *)a.pixels, (const void *)c.pixels);
        cleartty_font_destroy(font); font = NULL;
        clone_start = CreateEventW(NULL, TRUE, FALSE, NULL); check_not_null(clone_start);
        for (size_t i = 0u; i < 2u; ++i) {
            clone_probes[i] = (font_clone_probe){.font = i == 0u ? nerd_font : reference_font,
                .state = &state, .start = clone_start, .count = count};
            memcpy(clone_probes[i].expected, expected, count*sizeof(*expected));
            clone_threads[i] = CreateThread(NULL, 0u, font_clone_shape, &clone_probes[i], 0u, NULL);
            check_not_null(clone_threads[i]);
        }
        check_true(SetEvent(clone_start) != 0);
        check_equal(WaitForMultipleObjects(2u, clone_threads, TRUE, 10000u), WAIT_OBJECT_0);
        for (size_t i = 0u; i < 2u; ++i) {
            check_equal(clone_probes[i].status, CLEARTTY_OK); check_equal(clone_probes[i].completed, 300u);
        }
        check_equal((const void *)test_font_atlas(nerd_font).pixels, (const void *)a.pixels);
    }

    it("reports invalid font queries without publishing empty metrics or missing coverage") {
        cleartty_font_metrics metrics = {11u, 12u, 13}, before_metrics = metrics;
        cleartty_font_atlas atlas = {.pixels = NULL, .length = 17u, .width = 19u, .height = 23u}, before_atlas = atlas;
        bool present = true;
        check_equal(cleartty_font_get_metrics(NULL, &metrics), CLEARTTY_INVALID_ARGUMENT);
        check_equal(memcmp(&metrics, &before_metrics, sizeof(metrics)), 0);
        check_equal(cleartty_font_get_metrics(font, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_get_atlas(NULL, &atlas), CLEARTTY_INVALID_ARGUMENT);
        check_equal(memcmp(&atlas, &before_atlas, sizeof(atlas)), 0);
        check_equal(cleartty_font_get_atlas(font, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_has_codepoint(NULL, 'A', &present), CLEARTTY_INVALID_ARGUMENT);
        check_true(present);
        check_equal(cleartty_font_has_codepoint(font, 'A', NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_has_codepoint(font, 0x110000u, &present), CLEARTTY_INVALID_ARGUMENT);
        check_true(present);
        check_equal(cleartty_font_has_codepoint(font, 0xd800u, &present), CLEARTTY_INVALID_ARGUMENT);
        check_true(present);
        check_equal(cleartty_font_has_codepoint(font, 0xdfffu, &present), CLEARTTY_INVALID_ARGUMENT);
        check_true(present);
        check_equal(cleartty_font_has_codepoint(font, 0x10ffffu, &present), CLEARTTY_OK);
        check_false(present);
        check_equal(cleartty_font_has_codepoint(font, 'A', &present), CLEARTTY_OK);
        check_true(present);
    }

    it("validates icon ratios before construction and accepts an explicitly primary-only chain") {
        const float invalid[] = {0.0f, -1.0f, 0.249f, 2.001f, NAN, INFINITY};
        cleartty_font_options options = {18u, 4096u, 4096u, 80u, true};
        size_t index;
        check_equal(test_read_font(&source), 0);
        for (index = 0u; index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
            check_equal(create_configured_test_font(vstr_from_buf(source.base, source.len), &options, invalid[index], &nerd_font), CLEARTTY_INVALID_ARGUMENT);
            check_null(nerd_font);
        }
        check_equal(create_configured_test_font(vstr_from_buf(source.base, source.len), &options, 2.0f, &nerd_font), CLEARTTY_OK);
        check_not_null(test_font_atlas(nerd_font).pixels);
        check_equal(test_font_metrics(nerd_font).cell_height, test_font_metrics(font).cell_height);
    }

    it("keeps uncovered scalars without ink or substitution while preserving adjacent grid positions") {
        const uint32_t scalars[] = {0x7248u, 0x10ffffu, 0x10fffeu};
        for (size_t i = 0u; i < sizeof(scalars) / sizeof(*scalars); ++i) {
            cleartty_cell_text records[80], before[80]; size_t copied, count;
            check_false(test_font_has_codepoint(font, scalars[i]));
            cleartty_screen_reset(&terminal.screen);
            check_equal(cleartty_screen_put(&terminal.screen, 'f'), CLEARTTY_OK);
            check_equal(cleartty_screen_put(&terminal.screen, scalars[i]), CLEARTTY_OK);
            uint32_t following = terminal.screen.cursor_col;
            check_equal(cleartty_screen_put(&terminal.screen, 'i'), CLEARTTY_OK);
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
            cleartty_cell original = *cleartty_render_state_cell(&state, 0u, 1u);
            check_equal(cleartty_font_build_row(font, &state, 0u, records, 80u, &count), CLEARTTY_OK);
            check_equal(count, (size_t)2u);
            check_equal(records[0].grid_x, (uint16_t)0u);
            check_equal(records[1].grid_x, (uint16_t)following);
            check_equal(memcmp(&original, cleartty_render_state_cell(&state, 0u, 1u), sizeof(original)), 0);
            check_false(test_font_has_codepoint(font, scalars[i]));
            check_equal(cleartty_font_build_row(font, &state, 0u, records, 1u, &count), CLEARTTY_CAPACITY_EXCEEDED);
            check_equal(count, (size_t)2u);
            cleartty_screen_reset(&terminal.screen);
            check_equal(cleartty_screen_put(&terminal.screen, scalars[i]), CLEARTTY_OK);
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
            memset(records, 0x5a, sizeof(records)); memcpy(before, records, sizeof(records));
            check_equal(cleartty_font_build_row(font, &state, 0u, records, 80u, &count), CLEARTTY_OK);
            check_equal(count, (size_t)0u); check_equal(memcmp(records, before, sizeof(records)), 0);
            check_equal(cleartty_font_build_row(font, &state, 0u, NULL, 0u, &count), CLEARTTY_OK);
            check_equal(count, (size_t)0u);
        }
    }
    it("omits a complete uncovered combining cluster and preserves its original copyable text") {
        const char text[] = "f\xe1\xaa\xb0i"; /* f + U+1AB0, then i. */
        cleartty_cell_text records[80]; char copied_text[64]; size_t copied, count, bytes;
        check_true(test_font_has_codepoint(font, 'f'));
        check_false(test_font_has_codepoint(font, 0x1ab0u));
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, sizeof(text)-1u), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
        check_equal(cleartty_screen_copy_text(&terminal.screen, copied_text, sizeof(copied_text), &bytes), CLEARTTY_OK);
        check_equal(copied_text, text);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, records, 80u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)1u); check_equal(records[0].grid_x, (uint16_t)1u);
        cleartty_grapheme_view cluster;
        check_equal(cleartty_grapheme_decode(state.graphemes, &cleartty_render_state_cell(&state, 0u, 0u)->codepoint, &cluster), CLEARTTY_OK);
        check_equal(cluster.length, (size_t)2u); check_equal(cluster.scalars[0], (uint32_t)'f');
        check_equal(cluster.scalars[1], UINT32_C(0x1ab0));
    }

    it("still rejects corrupt grapheme handles before emitting row records") {
        cleartty_cell_text records[80], before[80]; size_t copied, count = 99u;
        check_equal(cleartty_screen_put(&terminal.screen, 'A'), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        state.cells[79].codepoint = CLEARTTY_GRAPHEME_HANDLE_BASE + CLEARTTY_GRAPHEME_MAX_ENTRIES;
        memset(records, 0x5a, sizeof(records)); memcpy(before, records, sizeof(records));
        check_equal(cleartty_font_build_row(font, &state, 0u, records, 80u, &count), CLEARTTY_INVALID_DATA);
        check_equal(count, (size_t)0u); check_equal(memcmp(records, before, sizeof(records)), 0);
    }

    for (unsigned patched = 1u; patched < 2u; ++patched) {
    it("rasterizes every covered symbol for patched=%u in blank occupied and end contexts", patched) {
        
        cleartty_font_options options = {18u, 4096u, 4096u, 80u, true};
        cleartty_cell_text cells[80], latin[80];
        cleartty_font_atlas atlas;
        size_t count, copied, latin_count, symbols = 0u;
        uint32_t cp;
        check_equal(patched != 0u ? fs_read_file(CLEARTTY_NERD_FONT_PATH, &source) :
            test_read_font(&source), 0);
        cleartty_font_destroy(font); font = NULL;
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &font), CLEARTTY_OK);
        check_equal(fs_read_file(CLEARTTY_SYMBOLS_FONT_PATH, &symbols_source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &nerd_font), CLEARTTY_OK);
        fs_buf_free(&symbols_source);
        check_true(test_font_has_codepoint(nerd_font, 0xe0b0u));
        check_true(test_font_has_codepoint(nerd_font, 0xf0001u));
        atlas = test_font_atlas(nerd_font);
        cleartty_screen_put(&terminal.screen, 'A');
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, latin, 80u, &latin_count), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(nerd_font, &state, 0u, cells, 80u, &count), CLEARTTY_OK);
        check_equal(count, latin_count);
        check_equal(memcmp(latin, cells, count * sizeof(*cells)), 0);
        for (cp = 0u; cp <= 0x10ffffu; ++cp) {
            size_t i;
            uint32_t end_column;
            const cleartty_cell_text *blank = NULL, *occupied = NULL, *end = NULL;
            if (!cleartty_nf_is_symbol(cp) || !test_font_has_codepoint(nerd_font, cp)) continue;
            ++symbols;
            cleartty_screen_reset(&terminal.screen);
            cleartty_screen_put(&terminal.screen, cp);
            cleartty_screen_put(&terminal.screen, ' ');
            end_column = cleartty_screen_cell(&terminal.screen, 0u, 0u)->width == 2u ? 78u : 79u;
            cleartty_screen_set_cursor(&terminal.screen, 0u, 4u);
            cleartty_screen_put(&terminal.screen, cp);
            cleartty_screen_put(&terminal.screen, 'A');
            cleartty_screen_set_cursor(&terminal.screen, 0u, end_column);
            cleartty_screen_put(&terminal.screen, cp);
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
            check_equal(cleartty_font_build_row(nerd_font, &state, 0u, cells, 80u, &count), CLEARTTY_OK);
            for (i = 0u; i < count; ++i) {
                check_equal(cells[i].atlas, (uint8_t)0u);
                check_equal(cells[i].flags & CLEARTTY_CELL_SCALED, 0);
                check_true(cells[i].glyph_x + cells[i].glyph_w < atlas.width);
                check_true(cells[i].glyph_y + cells[i].glyph_h < atlas.height);
                if (cells[i].grid_x == 0u) blank = &cells[i];
                if (cells[i].grid_x == 4u) occupied = &cells[i];
                if (cells[i].grid_x == end_column) end = &cells[i];
            }
            /* Upstream cod-blank deliberately has an empty outline. Coverage
             * must consume its cell without substituting .notdef ink. */
            if (cp == 0xec03u) {
                check_null(blank); check_null(occupied); check_null(end);
                check_equal(count, (size_t)1u);
                continue;
            }
            if (blank == NULL || occupied == NULL || end == NULL)
                info("Missing context raster for U+%X (count=%zu width=%u)", cp, count,
                    cleartty_render_state_cell(&state, 0u, 0u)->width);
            check_not_null(blank); check_not_null(occupied); check_not_null(end);
            check_equal(occupied->glyph_x, end->glyph_x);
            check_equal(occupied->glyph_y, end->glyph_y);
            if (cp == 0xf0001u) {
                cleartty_font_metrics metrics = test_font_metrics(nerd_font);
                check_true(occupied->glyph_w <= metrics.cell_width + 1u);
                check_true(blank->glyph_w <= 2u * metrics.cell_width + 1u);
                check_true(occupied->glyph_x != blank->glyph_x ||
                           occupied->glyph_y != blank->glyph_y);
            }
        }
        check_equal(FT_Init_FreeType(&reference_library), 0);
        check_equal(FT_New_Memory_Face(reference_library, (const FT_Byte *)source.base,
            (FT_Long)source.len, 0, &reference_face), 0);
        size_t expected_symbols = 0u; FT_UInt glyph = 0u;
        for (FT_ULong scalar = FT_Get_First_Char(reference_face, &glyph); glyph != 0u;
             scalar = FT_Get_Next_Char(reference_face, scalar, &glyph))
            if (cleartty_nf_is_symbol((uint32_t)scalar)) ++expected_symbols;
        check_true(expected_symbols > 0u);
        check_equal(symbols, expected_symbols);
    }
    }

    it("uses identical normalized patched glyphs across constructors without bitmap scaling") {
        
        cleartty_font_options options = {18u, 4096u, 4096u, 80u, true};
        cleartty_cell_text expected[80], actual[80];
        size_t copied, count, expected_count;
        cleartty_font_destroy(font); font = NULL;
        check_equal(fs_read_file(CLEARTTY_NERD_FONT_PATH, &source), 0);
        check_equal(fs_read_file(CLEARTTY_SYMBOLS_FONT_PATH, &symbols_source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &font), CLEARTTY_OK);
        check_equal(create_configured_test_font(vstr_from_buf(source.base, source.len), &options, 1.0f, &nerd_font), CLEARTTY_OK);
        cleartty_screen_put(&terminal.screen, 0xf0001u);
        cleartty_screen_put(&terminal.screen, ' ');
        cleartty_screen_put(&terminal.screen, 0xe0b0u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, expected, 80u, &expected_count), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(nerd_font, &state, 0u, actual, 80u, &count), CLEARTTY_OK);
        check_equal(count, expected_count);
        check_equal(memcmp(expected, actual, count * sizeof(*actual)), 0);
        check_equal(expected[0].flags & CLEARTTY_CELL_SCALED, 0);
        check_equal(expected[1].flags & CLEARTTY_CELL_SCALED, 0);
    }

    

    

    

    

    

    it("keeps contrast exemptions local to box and block shaping runs") {
        cleartty_cell_text cells[80];
        size_t count, copied;
        cleartty_screen_put(&terminal.screen, 'A');
        cleartty_screen_put(&terminal.screen, UINT32_C(0x2500));
        cleartty_screen_put(&terminal.screen, 'B');
        cleartty_screen_put(&terminal.screen, UINT32_C(0x2588));
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 80u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)4u);
        check_equal(cells[0].flags & CLEARTTY_CELL_NO_MIN_CONTRAST, 0);
        check_not_equal(cells[1].flags & CLEARTTY_CELL_NO_MIN_CONTRAST, 0);
        check_equal(cells[2].flags & CLEARTTY_CELL_NO_MIN_CONTRAST, 0);
        check_not_equal(cells[3].flags & CLEARTTY_CELL_NO_MIN_CONTRAST, 0);
        check_equal(cells[0].grid_x, (uint16_t)0u);
        check_equal(cells[2].grid_x, (uint16_t)2u);
    }

    it("owns the font data and emits rasterized atlas coordinates for text") {
        static const uint8_t text[] = {'A', 'B'};
        cleartty_cell_text cells[80];
        size_t count = 0u, copied = 0u, index;
        bool nonzero = false;
        cleartty_font_metrics metrics = test_font_metrics(font);
        cleartty_font_atlas atlas = test_font_atlas(font);
        check_true(metrics.cell_width > 0u);
        check_true(metrics.cell_height >= 18u);
        check_true(metrics.baseline > 0);
        for (index = 0u; index < atlas.length; ++index)
            if (atlas.pixels[index] != 0u) { nonzero = true; break; }
        check_true(nonzero);
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text)), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 80u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)2u);
        check_equal(cells[0].grid_x, (uint16_t)0u);
        check_equal(cells[1].grid_x, (uint16_t)1u);
        check_true(cells[0].glyph_w > 0u && cells[0].glyph_h > 0u);
        check_true(cells[0].glyph_x + cells[0].glyph_w <= atlas.width);
        check_true(cells[0].glyph_y + cells[0].glyph_h <= atlas.height);
        check_not_equal(cells[0].glyph_x, (uint32_t)'A');
    }

    it("keeps identical glyph runs and GPU flags across hyperlink metadata boundaries") {
        cleartty_cell_text plain[80], linked[80];
        size_t copied, plain_count, linked_count;
        static const char text[] = "office==>";
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, plain, 80u, &plain_count), CLEARTTY_OK);
        cleartty_screen_reset(&terminal.screen);
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://one.test")), CLEARTTY_OK);
        cleartty_screen_put(&terminal.screen, 'o'); cleartty_screen_put(&terminal.screen, 'f');
        check_equal(cleartty_screen_set_hyperlink(&terminal.screen, vstr_from_cstr("https://two.test")), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text + 2u, sizeof(text) - 3u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, linked, 80u, &linked_count), CLEARTTY_OK);
        check_equal(linked_count, plain_count);
        check_equal(memcmp(plain, linked, plain_count * sizeof(*plain)), 0);
    }

    it("keeps style runs separate and resolves inverse foreground") {
        static const uint8_t text[] = "\x1b[31mA\x1b[7mB";
        cleartty_cell_text cells[80];
        size_t count = 0u, copied = 0u;
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 80u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)2u);
        check_equal(cells[0].color[0], (uint8_t)0xcdu);
        check_equal(cells[0].color[1], (uint8_t)0x31u);
        check_equal(cells[1].color[0], (uint8_t)0u);
        check_equal(cells[1].color[1], (uint8_t)0u);
        check_equal(cells[1].color[2], (uint8_t)0u);
    }

    it("shapes decoded DEC border cells as real Unicode box-drawing glyphs") {
        static const uint8_t text[] = "\x1b(0lqqk\x1b(B";
        cleartty_cell_text cells[80];
        size_t count, copied, index;
        check_true(test_font_has_codepoint(font, 0x250cu));
        check_true(test_font_has_codepoint(font, 0x2500u));
        check_true(test_font_has_codepoint(font, 0x2510u));
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 80u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)4u);
        for (index = 0u; index < count; ++index) {
            check_equal(cells[index].grid_x, (uint16_t)index);
            check_true(cells[index].glyph_w > 0u && cells[index].glyph_h > 0u);
        }
    }

    it("shapes decomposed accents identically to composed text without advancing extra columns") {
        const uint8_t composed[] = "\xc3\xa9X";
        const uint8_t decomposed[] = "e\xcc\x81X";
        cleartty_cell_text expected[80], actual[80]; size_t copied, count, expected_count;
        check_equal(cleartty_terminal_feed(&terminal, composed, sizeof(composed) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, expected, 80u, &expected_count), CLEARTTY_OK);
        cleartty_screen_reset(&terminal.screen);
        check_equal(cleartty_terminal_feed(&terminal, decomposed, sizeof(decomposed) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, actual, 80u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)2u); check_equal(count, expected_count);
        check_equal(memcmp(expected, actual, count * sizeof(*actual)), 0);
        check_equal(actual[1].grid_x, (uint16_t)1u);
    }

    it("keeps uncomposable marks in the base column and reports their full output capacity") {
        cleartty_cell_text cells[80]; size_t count, copied, needed;
        check_equal(cleartty_screen_put(&terminal.screen, 'x'), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 0x301u), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 0x327u), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 'Y'), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 80u, &count), CLEARTTY_OK);
        check_true(count >= 3u);
        for (size_t i = 0u; i + 1u < count; ++i) check_equal(cells[i].grid_x, (uint16_t)0u);
        check_equal(cells[count - 1u].grid_x, (uint16_t)1u);
        check_equal(cleartty_font_build_row(font, &state, 0u, NULL, 0u, &needed), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(needed, count);
    }

    

    it("reports exact shaped output capacity and rejects an undersized atlas") {
        static const uint8_t text[] = {'A', 'B'};
        cleartty_font_options options = {18u, 8u, 8u, 80u, true};
        cleartty_font *small = NULL;
        size_t count = 0u, copied = 0u;
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text)), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, NULL, 0u, &count),
                    CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(count, (size_t)2u);
        check_equal(test_read_font(&source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len),
                                     &options, &small), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(small);
    }

    it("shapes extended-color runs with the same inverse and reset semantics") {
        static const uint8_t text[] =
            "\x1b[38;2;18;52;86;48:5:214mA\x1b[7mB\x1b[27;38:5:21mC\x1b[39mD";
        cleartty_cell_text cells[80];
        size_t count = 0u, copied = 0u;
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 80u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)4u);
        check_equal(cells[0].color[0], (uint8_t)18u);
        check_equal(cells[0].color[1], (uint8_t)52u);
        check_equal(cells[0].color[2], (uint8_t)86u);
        check_equal(cells[1].color[0], (uint8_t)255u);
        check_equal(cells[1].color[1], (uint8_t)175u);
        check_equal(cells[1].color[2], (uint8_t)0u);
        check_equal(cells[2].color[0], (uint8_t)0u);
        check_equal(cells[2].color[1], (uint8_t)0u);
        check_equal(cells[2].color[2], (uint8_t)255u);
        check_equal(cells[3].color[0], (uint8_t)255u);
        check_equal(cells[3].color[1], (uint8_t)255u);
        check_equal(cells[3].color[2], (uint8_t)255u);
    }

    it("fits bundled Nerd Font glyphs in blank, occupied, and line-end contexts") {
        cleartty_font_options options = {18u, 4096u, 4096u, 80u, true};
        cleartty_cell_text cells[80];
        cleartty_font_metrics metrics;
        size_t copied = 0u, count = 0u, index;
        bool blank = false, occupied = false, line_end = false, powerline = false;
        check_equal(fs_read_file(CLEARTTY_NERD_FONT_PATH, &source), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len),
                                     &options, &nerd_font), CLEARTTY_OK);
        metrics = test_font_metrics(nerd_font);
        check_true(test_font_has_codepoint(nerd_font, UINT32_C(0xe0b0)));
        check_true(test_font_has_codepoint(nerd_font, UINT32_C(0xea60)));
        check_true(test_font_has_codepoint(nerd_font, UINT32_C(0xf0001)));
        cleartty_screen_put(&terminal.screen, UINT32_C(0xf0001));
        cleartty_screen_put(&terminal.screen, (uint32_t)' ');
        cleartty_screen_put(&terminal.screen, UINT32_C(0xf0001));
        cleartty_screen_put(&terminal.screen, (uint32_t)'A');
        cleartty_screen_set_cursor(&terminal.screen, 0u, 6u);
        cleartty_screen_put(&terminal.screen, UINT32_C(0xe0b0));
        cleartty_screen_put(&terminal.screen, (uint32_t)' ');
        cleartty_screen_set_cursor(&terminal.screen, 0u, 79u);
        cleartty_screen_put(&terminal.screen, UINT32_C(0xf0001));
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(nerd_font, &state, 0u, cells, 80u, &count), CLEARTTY_OK);
        for (index = 0u; index < count; ++index) {
            check_equal(cells[index].flags & CLEARTTY_CELL_SCALED, 0);
            if (cells[index].grid_x == 0u) {
                blank = true;
                check_true(cells[index].glyph_w <= metrics.cell_width * 2u + 1u);
            } else if (cells[index].grid_x == 2u) {
                occupied = true;
                check_true(cells[index].glyph_w <= metrics.cell_width + 1u);
            } else if (cells[index].grid_x == 79u) {
                line_end = true;
                check_true(cells[index].glyph_w <= metrics.cell_width + 1u);
            } else if (cells[index].grid_x == 6u) {
                powerline = true;
                check_not_equal(cells[index].flags & CLEARTTY_CELL_NO_MIN_CONTRAST, 0);
            }
        }
        check_true(blank && occupied && line_end);
        check_true(powerline);
    }
}
