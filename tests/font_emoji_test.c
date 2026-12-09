#include "font_queries_fixture.h"
#include "font_fixture.h"
#include <cleartty/terminal.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_COLOR_H
#include <hb-ot.h>
#include <string.h>
#include "color_layers_fixture.h"

static void emoji_be16(uint8_t *out, unsigned value) {
    out[0] = (uint8_t)(value >> 8u); out[1] = (uint8_t)value;
}

static void emoji_be32(uint8_t *out, unsigned value) {
    out[0] = (uint8_t)(value >> 24u); out[1] = (uint8_t)(value >> 16u);
    out[2] = (uint8_t)(value >> 8u); out[3] = (uint8_t)value;
}

suite("explicit primary color Emoji") {
    static fs_buf_t source;
    static FT_Library library;
    static FT_Face face;
    static cleartty_font *font, *candidate;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static hb_blob_t *blob;
    static hb_face_t *hb_face;
    static hb_font_t *hb_font;
    static hb_buffer_t *buffer;
    static hb_face_t *builder;
    static hb_blob_t *table, *derived;
    static FT_Face derived_face;
    static tstr tile_copy;
    before_each() {
        const cleartty_font_options options = {18u, 4096u, 4096u, 40u, true};
        check_equal(test_read_color_font(&source), 0);
        check_equal(FT_Init_FreeType(&library), 0);
        check_equal(FT_New_Memory_Face(library, (const FT_Byte *)source.base, (FT_Long)source.len, 0, &face), 0);
        check_true(FT_HAS_COLOR(face));
        check_equal(FT_Set_Pixel_Sizes(face, 0u, 18u), 0);
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &font), CLEARTTY_OK);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 40u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 40u), CLEARTTY_OK);
    }
    after_each() {
        tstr_free(tile_copy); tile_copy = NULL;
        if (derived_face != NULL) (void)FT_Done_Face(derived_face); derived_face = NULL;
        if (derived != NULL) hb_blob_destroy(derived); derived = NULL;
        if (table != NULL) hb_blob_destroy(table); table = NULL;
        if (builder != NULL) hb_face_destroy(builder); builder = NULL;
        if (buffer != NULL) hb_buffer_destroy(buffer); buffer = NULL;
        if (hb_font != NULL) hb_font_destroy(hb_font); hb_font = NULL;
        if (hb_face != NULL) hb_face_destroy(hb_face); hb_face = NULL;
        if (blob != NULL) hb_blob_destroy(blob); blob = NULL;
        cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
        cleartty_font_destroy(candidate); cleartty_font_destroy(font); candidate = font = NULL;
        if (face != NULL) (void)FT_Done_Face(face); face = NULL;
        if (library != NULL) (void)FT_Done_FreeType(library); library = NULL;
        fs_buf_free(&source);
    }
    it("preserves FreeType premultiplied color pixels in the single primary atlas") {
        const uint32_t cp = 0x1f600u;
        cleartty_cell_text cells[40]; size_t copied, count;
        cleartty_font_atlas atlas = test_font_atlas(font);
        check_equal(atlas.format, CLEARTTY_ATLAS_RGBA8);
        check_equal(atlas.length, (size_t)atlas.width * atlas.height * 4u);
        check_equal(cleartty_screen_put(&terminal.screen, cp), CLEARTTY_OK);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->width, (uint8_t)2u);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 40u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)1u);
        check_equal(cells[0].atlas, (uint8_t)0u);
        check_true((cells[0].flags & CLEARTTY_CELL_COLOR_GLYPH) != 0u);
        check_equal(FT_Load_Char(face, cp, FT_LOAD_COLOR), 0);
        check_equal(FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL), 0);
        const FT_Bitmap *bitmap = &face->glyph->bitmap;
        check_equal(bitmap->pixel_mode, (unsigned char)FT_PIXEL_MODE_BGRA);
        check_equal(cells[0].glyph_w, bitmap->width); check_equal(cells[0].glyph_h, bitmap->rows);
        size_t colored = 0u;
        for (unsigned y = 0u; y < bitmap->rows; ++y) for (unsigned x = 0u; x < bitmap->width; ++x) {
            const uint8_t *expected = bitmap->buffer + (size_t)y * (size_t)bitmap->pitch + x * 4u;
            const uint8_t *actual = atlas.pixels + ((size_t)(cells[0].glyph_y + y) * atlas.width + cells[0].glyph_x + x) * 4u;
            check_equal(actual[0], expected[2]); check_equal(actual[1], expected[1]);
            check_equal(actual[2], expected[0]); check_equal(actual[3], expected[3]);
            if (actual[0] != actual[1] || actual[1] != actual[2]) ++colored;
        }
        check_true(colored > 20u);
    }
    it("keeps ASCII coverage and original Emoji cluster text in the same font owner") {
        static const char text[] = "A\xf0\x9f\x98\x80";
        char copied_text[32]; size_t copied, count, bytes;
        cleartty_cell_text cells[40];
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, sizeof(text) - 1u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_text(&terminal.screen, copied_text, sizeof(copied_text), &bytes), CLEARTTY_OK);
        check_equal(copied_text, text);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 40u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)2u);
        check_equal(cells[0].flags & CLEARTTY_CELL_COLOR_GLYPH, 0u);
        check_true((cells[1].flags & CLEARTTY_CELL_COLOR_GLYPH) != 0u);
        check_equal(cells[1].grid_x, (uint16_t)1u);
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    it("shapes the complete Unicode Emoji sequence kind=%u using the primary face", kind) {
        const uint32_t sequences[][7] = {
            {0x1f44du, 0x1f3fdu},
            {0x1f468u, 0x200du, 0x1f469u, 0x200du, 0x1f467u, 0x200du, 0x1f466u},
            {0x1f1fau, 0x1f1f8u}
        };
        const size_t lengths[] = {2u, 7u, 2u};
        cleartty_cell_text cells[40]; size_t copied, count;
        for (size_t i = 0u; i < lengths[kind]; ++i)
            check_equal(cleartty_screen_put(&terminal.screen, sequences[kind][i]), CLEARTTY_OK);
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, cells, 40u, &count), CLEARTTY_OK);
        blob = hb_blob_create(source.base, (unsigned)source.len, HB_MEMORY_MODE_READONLY, NULL, NULL);
        hb_face = hb_face_create(blob, 0u); hb_font = hb_font_create(hb_face); hb_ot_font_set_funcs(hb_font);
        hb_font_set_scale(hb_font, 18 * 64, 18 * 64); buffer = hb_buffer_create();
        hb_buffer_add_utf32(buffer, sequences[kind], (int)lengths[kind], 0u, (int)lengths[kind]);
        hb_buffer_guess_segment_properties(buffer); hb_shape(hb_font, buffer, NULL, 0u);
        unsigned expected_count;
        hb_glyph_info_t *infos = hb_buffer_get_glyph_infos(buffer, &expected_count);
        check_true(expected_count > 0u);
        size_t visible = 0u;
        cleartty_font_atlas atlas = test_font_atlas(font);
        for (unsigned i = 0u; i < expected_count; ++i) {
            check_true(infos[i].codepoint != 0u);
            check_equal(FT_Load_Glyph(face, infos[i].codepoint, FT_LOAD_COLOR), 0);
            check_equal(FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL), 0);
            if (face->glyph->bitmap.width == 0u || face->glyph->bitmap.rows == 0u) continue;
            check_true(visible < count);
            const cleartty_cell_text *record = &cells[visible++]; const FT_Bitmap *bitmap = &face->glyph->bitmap;
            check_equal(record->grid_x, (uint16_t)0u);
            check_equal(record->glyph_w, bitmap->width); check_equal(record->glyph_h, bitmap->rows);
            if (bitmap->pixel_mode == FT_PIXEL_MODE_BGRA) {
                check_true((record->flags & CLEARTTY_CELL_COLOR_GLYPH) != 0u);
                for (unsigned y = 0u; y < bitmap->rows; ++y) for (unsigned x = 0u; x < bitmap->width; ++x) {
                    const uint8_t *expected = bitmap->buffer + (size_t)y * (size_t)bitmap->pitch + x * 4u;
                    const uint8_t *actual = atlas.pixels + ((size_t)(record->glyph_y + y) * atlas.width + record->glyph_x + x) * 4u;
                    check_equal(actual[0], expected[2]); check_equal(actual[1], expected[1]);
                    check_equal(actual[2], expected[0]); check_equal(actual[3], expected[3]);
                }
            }
        }
        check_equal(visible, count);
    }
    }
    it("rejects an undersized color atlas without publishing another font or format") {
        const cleartty_font_options options = {18u, 64u, 64u, 40u, true};
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(source.base, source.len), &options, &candidate), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(candidate);
        check_equal(test_font_atlas(font).format, CLEARTTY_ATLAS_RGBA8);
    }
    for (unsigned kind = 0u; kind < 3u; kind += 2u) {
    it("rejects invalid color semantics kind=%u without monochrome substitution", kind) {
        const cleartty_font_options options = {18u, 4096u, 4096u, 40u, true};
        uint8_t colr[55] = {0}; hb_tag_t tags[64]; unsigned tag_count = 64u;
        unsigned smile = FT_Get_Char_Index(face, 0x1f600u);
        unsigned outline = FT_Get_Char_Index(face, 'A');
        check_true(smile != 0u && outline != 0u);
        if (kind == 0u) {
            /* COLRv1 PaintGlyph -> PaintSolid with out-of-range alpha. */
            emoji_be16(colr, 1u); emoji_be32(colr + 14u, 34u);
            emoji_be32(colr + 34u, 1u); emoji_be16(colr + 38u, smile);
            emoji_be32(colr + 40u, 10u);
            colr[44] = 10u; colr[47] = 6u; emoji_be16(colr + 48u, outline);
            colr[50] = 2u; emoji_be16(colr + 53u, 0x7fffu);
        } else {
            /* Invalid palette entry in a COLRv0 layer. */
            emoji_be16(colr + 2u, 1u); emoji_be32(colr + 4u, 14u);
            emoji_be32(colr + 8u, 20u); emoji_be16(colr + 12u, 1u);
            emoji_be16(colr + 14u, smile); emoji_be16(colr + 18u, 1u);
            emoji_be16(colr + 20u, outline); emoji_be16(colr + 22u, 0xfffeu);
        }
        blob = hb_blob_create(source.base, (unsigned)source.len, HB_MEMORY_MODE_READONLY, NULL, NULL);
        hb_face = hb_face_create(blob, 0u); builder = hb_face_builder_create();
        check_true(hb_face_get_table_tags(hb_face, 0u, &tag_count, tags) <= 64u);
        for (unsigned i = 0u; i < tag_count; ++i) {
            table = tags[i] == HB_TAG('C','O','L','R') ?
                hb_blob_create((const char *)colr, kind == 0u ? 55u : 24u, HB_MEMORY_MODE_DUPLICATE, NULL, NULL) :
                hb_face_reference_table(hb_face, tags[i]);
            check_true(hb_face_builder_add_table(builder, tags[i], table));
            hb_blob_destroy(table); table = NULL;
        }
        derived = hb_face_reference_blob(builder); unsigned length;
        const char *bytes = hb_blob_get_data(derived, &length); check_true(length > 0u);
        check_equal(FT_New_Memory_Face(library, (const FT_Byte *)bytes, (FT_Long)length, 0, &derived_face), 0);
        FT_LayerIterator layers = {0}; FT_OpaquePaint paint = {0}; FT_UInt glyph, color;
        if (kind == 0u) {
            check_true(FT_Get_Color_Glyph_Paint(derived_face, smile, FT_COLOR_NO_ROOT_TRANSFORM, &paint) != 0);
            check_equal(FT_Get_Color_Glyph_Layer(derived_face, smile, &glyph, &color, &layers), (FT_Bool)0u);
        } else {
            check_equal(hb_ot_color_glyph_get_layers(builder, smile, 0u, NULL, NULL), 1u);
            check_equal(FT_Get_Color_Glyph_Layer(derived_face, smile, &glyph, &color, &layers), (FT_Bool)0u);
            /* FreeType ignores the invalid layer and renders a gray outline;
             * ClearTTY compares declared layers and rejects it before raster. */
            check_equal(FT_Set_Pixel_Sizes(derived_face, 0u, 18u), 0);
            check_equal(FT_Load_Glyph(derived_face, smile, FT_LOAD_COLOR), 0);
            check_equal(FT_Render_Glyph(derived_face->glyph, FT_RENDER_MODE_NORMAL), 0);
            check_equal(derived_face->glyph->bitmap.pixel_mode, (unsigned char)FT_PIXEL_MODE_GRAY);
        }
        check_equal(cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes, length), &options, &candidate), CLEARTTY_INVALID_DATA);
        check_null(candidate);
        check_equal(test_font_atlas(font).format, CLEARTTY_ATLAS_RGBA8);
    }
    }
    for (unsigned kind = 0u; kind < 6u; ++kind) {
    it("stores immutable foreground mask tiles with exact outlines and bounded layers kind=%u", kind) {
        uint32_t codepoints[17]; uint16_t colors[17];
        unsigned layers = kind == 0u || kind == 4u ? 1u : kind == 1u || kind == 5u ? 3u : kind == 2u ? 16u : 17u;
        uint16_t mask = 0u;
        for (unsigned i = 0u; i < layers; ++i) {
            codepoints[i] = kind == 4u ? ' ' : i % 2u == 0u ? 'A' : 'B';
            colors[i] = i % 2u == 0u ? 0u : 1u;
            if (i + 1u == layers || (kind == 1u && i == 1u)) {
                colors[i] = 0xffffu;
                if (i < 16u) mask |= (uint16_t)(1u << i);
            }
        }
        if (kind == 5u) colors[0] = 2u;
        derived = test_color_layers_font(vstr_from_buf(source.base, source.len), codepoints, colors, layers);
        check_not_null(derived);
        unsigned bytes; const char *data = hb_blob_get_data(derived, &bytes);
        const cleartty_font_options options = {18u, 4096u, 4096u, 40u, true};
        cleartty_status created = cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(data, bytes), &options, &candidate);
        if (kind == 3u) { check_equal(created, CLEARTTY_CAPACITY_EXCEEDED); check_null(candidate); }
        else {
            check_equal(created, CLEARTTY_OK);
            check_equal(FT_New_Memory_Face(library, (const FT_Byte *)data, (FT_Long)bytes, 0, &derived_face), 0);
            check_equal(FT_Set_Pixel_Sizes(derived_face, 0u, 18u), 0);
            FT_Color *palette = NULL; check_equal(FT_Palette_Select(derived_face, 0u, &palette), 0); check_not_null(palette);
            cleartty_cell_text cells[40]; size_t copied, count;
            static const char text[] = "\x1b[38;2;17;99;201m\x1b[48;2;220;44;66m\xf0\x9f\x98\x80";
            check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, sizeof(text) - 1u), CLEARTTY_OK);
            check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
            check_equal(cleartty_font_build_row(candidate, &state, 0u, cells, 40u, &count), CLEARTTY_OK);
            check_equal(count, kind == 4u ? (size_t)0u : (size_t)1u);
            if (kind != 4u) {
                const cleartty_cell_text record = cells[0];
                check_true((record.flags & CLEARTTY_CELL_LAYERED_COLOR) != 0u);
                check_true((record.flags & CLEARTTY_CELL_COLOR_GLYPH) != 0u);
                check_equal((unsigned)(record.flags & CLEARTTY_CELL_LAYER_COUNT_MASK) + 1u, layers);
                check_equal((unsigned)record.padding[0] | ((unsigned)record.padding[1] << 8u), (unsigned)mask);
                check_equal(record.color[0], (uint8_t)17u); check_equal(record.color[1], (uint8_t)99u);
                cleartty_font_atlas atlas = test_font_atlas(candidate);
                size_t tile_bytes = (size_t)record.glyph_w * 4u;
                size_t tile_rows = (size_t)record.glyph_h * layers;
                tile_copy = tstr_new_len(NULL, tile_bytes * tile_rows); check_not_null(tile_copy);
                for (size_t y = 0u; y < tile_rows; ++y)
                    memcpy(tile_copy + y * tile_bytes,
                        atlas.pixels + ((size_t)(record.glyph_y + y) * atlas.width + record.glyph_x) * 4u, tile_bytes);
                cleartty_font_metrics metrics = test_font_metrics(candidate);
                int left = record.bearing_x, top = metrics.baseline - record.bearing_y;
                for (unsigned layer = 0u; layer < layers; ++layer) {
                    check_equal(FT_Load_Char(derived_face, codepoints[layer], FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP), 0);
                    check_equal(FT_Render_Glyph(derived_face->glyph, FT_RENDER_MODE_NORMAL), 0);
                    const FT_Bitmap *bitmap = &derived_face->glyph->bitmap;
                    int dx = derived_face->glyph->bitmap_left - left, dy = top - derived_face->glyph->bitmap_top;
                    for (uint32_t y = 0u; y < record.glyph_h; ++y) for (uint32_t x = 0u; x < record.glyph_w; ++x) {
                        unsigned coverage = (int)x >= dx && (int)y >= dy && (int)x - dx < (int)bitmap->width &&
                            (int)y - dy < (int)bitmap->rows ? bitmap->buffer[(size_t)((int)y - dy) * (size_t)bitmap->pitch + (size_t)((int)x - dx)] : 0u;
                        const uint8_t *pixel = atlas.pixels + ((size_t)(record.glyph_y + layer * record.glyph_h + y) *
                            atlas.width + record.glyph_x + x) * 4u;
                        if (colors[layer] == 0xffffu) {
                            for (unsigned c = 0u; c < 4u; ++c) check_equal(pixel[c], (uint8_t)coverage);
                        } else {
                            FT_Color color = palette[colors[layer]];
                            unsigned alpha = coverage * color.alpha / 255u;
                            check_equal(pixel[3], (uint8_t)alpha);
                            check_equal(pixel[0], (uint8_t)(color.red * alpha / 255u));
                            check_equal(pixel[1], (uint8_t)(color.green * alpha / 255u));
                            check_equal(pixel[2], (uint8_t)(color.blue * alpha / 255u));
                        }
                    }
                }
                {
                    FT_Color foreground = {201u, 99u, 17u, 255u};
                    check_equal(FT_Palette_Set_Foreground_Color(derived_face, foreground), 0);
                    check_equal(FT_Load_Char(derived_face, 0x1f600u, FT_LOAD_COLOR), 0);
                    check_equal(FT_Render_Glyph(derived_face->glyph, FT_RENDER_MODE_NORMAL), 0);
                    const FT_Bitmap *blended = &derived_face->glyph->bitmap;
                    check_equal(blended->pixel_mode, (unsigned char)FT_PIXEL_MODE_BGRA);
                    check_equal(blended->width, record.glyph_w); check_equal(blended->rows, record.glyph_h);
                    for (uint32_t y = 0u; y < record.glyph_h; ++y) for (uint32_t x = 0u; x < record.glyph_w; ++x) {
                        unsigned composite[4] = {0};
                        for (unsigned layer = 0u; layer < layers; ++layer) {
                            const uint8_t *tile = atlas.pixels + ((size_t)(record.glyph_y + layer * record.glyph_h + y) *
                                atlas.width + record.glyph_x + x) * 4u;
                            unsigned alpha = tile[3];
                            for (unsigned c = 0u; c < 3u; ++c)
                                composite[c] = (colors[layer] == 0xffffu ? record.color[c] * alpha / 255u : tile[c]) +
                                    composite[c] * (255u - alpha) / 255u;
                            composite[3] = alpha + composite[3] * (255u - alpha) / 255u;
                        }
                        const uint8_t *reference = blended->buffer + (size_t)y * (size_t)blended->pitch + x * 4u;
                        /* Independent FreeType composite, including its per-layer
                         * integer quantization, must match each encoded byte. */
                        for (unsigned c = 0u; c < 3u; ++c)
                            check_equal(composite[c], (unsigned)reference[2u - c]);
                        check_equal(composite[3], (unsigned)reference[3]);
                    }
                }
                static const char inverse[] = "\x1b[H\x1b[7m\xf0\x9f\x98\x80";
                check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)inverse, sizeof(inverse) - 1u), CLEARTTY_OK);
                check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
                check_equal(cleartty_font_build_row(candidate, &state, 0u, cells, 40u, &count), CLEARTTY_OK);
                check_equal(count, (size_t)1u); check_equal(cells[0].color[0], (uint8_t)220u);
                check_equal(cells[0].glyph_x, record.glyph_x); check_equal(cells[0].glyph_y, record.glyph_y);
                check_true(test_font_atlas(candidate).pixels == atlas.pixels);
                for (size_t y = 0u; y < tile_rows; ++y) {
                    const uint8_t *actual = atlas.pixels + ((size_t)(record.glyph_y + y) * atlas.width + record.glyph_x) * 4u;
                    check_equal(actual, tile_copy + y * tile_bytes, tile_bytes);
                }
                check_equal(cleartty_font_build_row(candidate, &state, 0u, NULL, 0u, &count), CLEARTTY_CAPACITY_EXCEEDED);
                check_equal(count, (size_t)1u);
                if (kind == 2u) {
                    static const char clear[] = "\x1b[H\x1b[2J";
                    check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)clear, sizeof(clear) - 1u), CLEARTTY_OK);
                    for (unsigned i = 0u; i < 20u; ++i) check_equal(cleartty_screen_put(&terminal.screen, 0x1f600u), CLEARTTY_OK);
                    check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
                    check_equal(cleartty_font_build_row(candidate, &state, 0u, cells, 40u, &count), CLEARTTY_OK);
                    check_equal(count, (size_t)20u);
                }
            }
        }
    }
    }
}
