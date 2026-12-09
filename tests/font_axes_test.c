#include "font_queries_fixture.h"
#include <cleartty/font.h>
#include <cleartty/terminal.h>
#include <cleartty/config.h>
#include <tinytest.h>
#include <file/fs.h>
#include <windows.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include <hb-ot.h>
#include <limits.h>
#include <math.h>
#include <string.h>

static int axes_read_font(const char *name, fs_buf_t *bytes) {
    char directory[MAX_PATH], path[MAX_PATH];
    UINT length = GetWindowsDirectoryA(directory, MAX_PATH);
    if (length == 0u || length >= MAX_PATH || fs_path_join(path, sizeof(path), directory, name) != 0) return -1;
    return fs_read_file(path, bytes);
}

static const cleartty_font_axes no_axes = {0};

suite("bounded font coordinate values") {
    it("parses signed decimal coordinates and replaces the whole value without retaining input") {
        char input[] = " wght:650.25, wdth:85, slnt:-12.5, opsz:+16 ";
        cleartty_font_axes axes;
        check_equal(cleartty_font_axes_parse(vstr_from_cstr(input), &axes), CLEARTTY_OK);
        memset(input, 'x', sizeof(input) - 1u);
        check_equal(axes.count, UINT32_C(4));
        check_equal(axes.values[0].tag, UINT32_C(0x77676874));
        check_equal(axes.values[0].value, 650.25f); check_equal(axes.values[2].value, -12.5f);
        check_equal(cleartty_font_axes_validate(&axes), CLEARTTY_OK);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("wdth:75"), &axes), CLEARTTY_OK);
        check_equal(axes.count, UINT32_C(1));
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("none"), &axes), CLEARTTY_OK);
        check_equal(axes.count, UINT32_C(0));
    }
    it("rejects malformed and duplicate axes transactionally") {
        const char *cases[] = {"", "wght", "wght=650", "wgh:2", "abcde:2", "wght:.",
            "wght:+", "wght:1.2.3", "wght:NaN", "wght:inf", "wght:1e2", "wght:400,",
            ",wght:400", "wght:400,,wdth:85", "wght:400,wght:650", "wgh!:1", "wght:6 50"};
        cleartty_font_axes axes, before;
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("opsz:16"), &axes), CLEARTTY_OK); before = axes;
        for (size_t i = 0u; i < sizeof(cases) / sizeof(*cases); ++i) {
            check_equal(cleartty_font_axes_parse(vstr_from_cstr(cases[i]), &axes), CLEARTTY_INVALID_DATA);
            check_equal(memcmp(&axes, &before, sizeof(axes)), 0);
        }
    }
    it("bounds count and numeric conversion before publishing a coordinate set") {
        cleartty_font_axes axes = {0}, before = {0};
        const char many[] = "aaaa:1,aaab:1,aaac:1,aaad:1,aaae:1,aaaf:1,aaag:1,aaah:1,"
            "aaai:1,aaaj:1,aaak:1,aaal:1,aaam:1,aaan:1,aaao:1,aaap:1,aaaq:1";
        check_equal(cleartty_font_axes_parse(vstr_from_cstr(many), &axes), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("wght:32768"), &axes), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("slnt:-32769"), &axes), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("wght:9999999999999999999999999999999"), &axes), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memcmp(&axes, &before, sizeof(axes)), 0);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("slnt:-32768"), &axes), CLEARTTY_OK);
        axes.values[0].value = NAN; check_equal(cleartty_font_axes_validate(&axes), CLEARTTY_INVALID_ARGUMENT);
        axes.values[0].value = INFINITY; check_equal(cleartty_font_axes_validate(&axes), CLEARTTY_INVALID_ARGUMENT);
        axes.count = CLEARTTY_FONT_MAX_AXES + 1u; check_equal(cleartty_font_axes_validate(&axes), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("none"), NULL), CLEARTTY_INVALID_ARGUMENT);
    }
    
}

suite("immutable FreeType HarfBuzz variable fonts") {
    static fs_buf_t source, fixed;
    static cleartty_font *font, *other;
    static FT_Library library;
    static FT_Face face;
    static FT_MM_Var *axes;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static hb_blob_t *blob;
    static hb_face_t *hb_face;
    static hb_font_t *hb_font;
    static hb_buffer_t *buffer;
    before_each() {
        check_equal(axes_read_font("Fonts/bahnschrift.ttf", &source), 0);
        check_equal(axes_read_font("Fonts/consola.ttf", &fixed), 0);
        check_equal(FT_Init_FreeType(&library), 0);
        check_equal(FT_New_Memory_Face(library, (const FT_Byte *)source.base, (FT_Long)source.len, 0, &face), 0);
        check_equal(FT_Get_MM_Var(face, &axes), 0);
        check_true(axes->num_axis > 0u && axes->num_axis <= CLEARTTY_FONT_MAX_AXES);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 40u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 2u, 40u), CLEARTTY_OK);
    }
    it("rejects unavailable static and variable weights instead of choosing or clamping") {
        const cleartty_font_options options = {18u, 2048u, 2048u, 40u, true};
        const cleartty_font_source static_source = {vstr_from_buf(fixed.base, fixed.len), 0u};
        const cleartty_font_source variable_source = {vstr_from_buf(source.base, source.len), 0u};
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), static_source, &options, 1.0f, &no_axes, 650u, &font), CLEARTTY_INVALID_DATA);
        check_null(font);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), variable_source, &options, 1.0f, &no_axes, 1000u, &font), CLEARTTY_INVALID_DATA);
        check_null(font);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), variable_source, &options, 1.0f, &no_axes, 650u, &font), CLEARTTY_OK);
    }
    after_each() {
        if (buffer != NULL) hb_buffer_destroy(buffer); buffer = NULL;
        if (hb_font != NULL) hb_font_destroy(hb_font); hb_font = NULL;
        if (hb_face != NULL) hb_face_destroy(hb_face); hb_face = NULL;
        if (blob != NULL) hb_blob_destroy(blob); blob = NULL;
        cleartty_font_destroy(font); cleartty_font_destroy(other); font = other = NULL;
        cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
        if (axes != NULL) (void)FT_Done_MM_Var(library, axes); axes = NULL;
        if (face != NULL) (void)FT_Done_Face(face); face = NULL;
        if (library != NULL) (void)FT_Done_FreeType(library); library = NULL;
        fs_buf_free(&fixed); fs_buf_free(&source);
    }
    it("keeps legacy default coordinates and an empty explicit request byte identical") {
        const cleartty_font_options options = {18u, 4096u, 4096u, 40u, true};
        const cleartty_font_source input = {vstr_from_buf(source.base, source.len), 0u};
        const cleartty_font_axes variations = {0};
        cleartty_font_atlas a, b; cleartty_font_metrics am, bm;
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), input, &options, 1.0f, &no_axes, 0u, &font), CLEARTTY_OK);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), input, &options, 1.0f, &variations, 0u, &other), CLEARTTY_OK);
        a = test_font_atlas(font); b = test_font_atlas(other);
        am = test_font_metrics(font); bm = test_font_metrics(other);
        check_equal(a.length, b.length); check_equal(memcmp(a.pixels, b.pixels, a.length), 0);
        check_equal(memcmp(&am, &bm, sizeof(am)), 0);
    }
    it("clones exact variable coordinates with retained atlas storage after original destruction") {
        const cleartty_font_options options = {24u, 4096u, 4096u, 40u, false};
        const cleartty_font_source input = {vstr_from_buf(source.base, source.len), 0u};
        cleartty_font_axes variations;
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("wght:650.25,wdth:85.5"), &variations), CLEARTTY_OK);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), input, &options, 1.2f, &variations, 0u, &font), CLEARTTY_OK);
        check_equal(cleartty_font_clone(cleartty_heap_allocator(), font, &other), CLEARTTY_OK);
        cleartty_font_atlas a = test_font_atlas(font), b = test_font_atlas(other);
        cleartty_font_metrics am = test_font_metrics(font), bm = test_font_metrics(other);
        check_true(a.pixels == b.pixels); check_equal(a.length, b.length);
        check_equal(memcmp(a.pixels, b.pixels, a.length), 0);
        check_equal(memcmp(&am, &bm, sizeof(am)), 0);
        cleartty_font_destroy(font); font = NULL;
        check_equal(cleartty_screen_put(&terminal.screen, 'x'), CLEARTTY_OK);
        size_t copied, count; cleartty_cell_text records[40];
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(other, &state, 0u, records, 40u, &count), CLEARTTY_OK);
        check_true(count > 0u);
    }
    it("applies weight and width to atlas pixels, metrics and complete shaped clusters") {
        const cleartty_font_options options = {24u, 4096u, 4096u, 40u, false};
        const cleartty_font_source input = {vstr_from_buf(source.base, source.len), 0u};
        cleartty_font_axes variations = {0};
        FT_Fixed coordinates[CLEARTTY_FONT_MAX_AXES]; float design[CLEARTTY_FONT_MAX_AXES];
        cleartty_cell_text records[40]; size_t copied, count;
        cleartty_font_metrics metrics; cleartty_font_atlas atlas;
        unsigned hb_count, visible = 0u; int64_t advance = 0;
        hb_glyph_info_t *info; hb_glyph_position_t *positions;
        check_equal(cleartty_font_axes_parse(vstr_from_cstr("wght:650.25,wdth:85.5"), &variations), CLEARTTY_OK);
        check_equal(cleartty_font_create_configured(cleartty_heap_allocator(), input, &options, 1.0f, &variations, 0u, &font), CLEARTTY_OK);
        for (unsigned i = 0u; i < axes->num_axis; ++i) {
            coordinates[i] = axes->axis[i].def;
            if (axes->axis[i].tag == FT_MAKE_TAG('w','g','h','t')) coordinates[i] = 650 * 65536 + 16384;
            if (axes->axis[i].tag == FT_MAKE_TAG('w','d','t','h')) coordinates[i] = 85 * 65536 + 32768;
            design[i] = (float)((double)coordinates[i] / 65536.0);
        }
        check_equal(FT_Set_Var_Design_Coordinates(face, axes->num_axis, coordinates), 0);
        check_equal(FT_Set_Pixel_Sizes(face, 0u, 24u), 0);
        check_equal(FT_Load_Char(face, 'M', FT_LOAD_DEFAULT), 0);
        metrics = test_font_metrics(font); atlas = test_font_atlas(font);
        check_equal(metrics.cell_width, (uint32_t)((face->glyph->advance.x + 63) / 64));
        check_equal(cleartty_screen_put(&terminal.screen, 'x'), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 0x301u), CLEARTTY_OK);
        check_equal(cleartty_screen_put(&terminal.screen, 0x327u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_font_build_row(font, &state, 0u, records, 40u, &count), CLEARTTY_OK);
        blob = hb_blob_create((const char *)source.base, (unsigned)source.len, HB_MEMORY_MODE_READONLY, NULL, NULL);
        hb_face = hb_face_create(blob, 0u); hb_font = hb_font_create(hb_face);
        hb_ot_font_set_funcs(hb_font); hb_font_set_scale(hb_font, 24 * 64, 24 * 64);
        hb_font_set_ppem(hb_font, 24u, 24u); hb_font_set_var_coords_design(hb_font, design, axes->num_axis);
        buffer = hb_buffer_create(); hb_buffer_set_content_type(buffer, HB_BUFFER_CONTENT_TYPE_UNICODE);
        hb_buffer_add(buffer, 'x', 0u); hb_buffer_add(buffer, 0x301u, 0u); hb_buffer_add(buffer, 0x327u, 0u);
        hb_buffer_guess_segment_properties(buffer); hb_shape(hb_font, buffer, NULL, 0u);
        info = hb_buffer_get_glyph_infos(buffer, &hb_count); positions = hb_buffer_get_glyph_positions(buffer, NULL);
        for (unsigned i = 0u; i < hb_count; ++i) {
            FT_Bitmap *bitmap; const cleartty_cell_text *record;
            check_equal(FT_Load_Glyph(face, info[i].codepoint, FT_LOAD_DEFAULT | FT_LOAD_NO_BITMAP), 0);
            check_equal(FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL), 0);
            bitmap = &face->glyph->bitmap;
            if (bitmap->width != 0u && bitmap->rows != 0u) {
                check_true(visible < count); record = &records[visible++];
                check_equal(record->grid_x, (uint16_t)0u);
                check_equal(record->bearing_x, (int16_t)((advance + positions[i].x_offset) / 64 + face->glyph->bitmap_left));
                check_equal(record->bearing_y, (int16_t)(metrics.baseline - face->glyph->bitmap_top - positions[i].y_offset / 64));
                check_equal(record->glyph_w, bitmap->width); check_equal(record->glyph_h, bitmap->rows);
                for (unsigned y = 0u; y < bitmap->rows; ++y)
                    check_equal(memcmp(atlas.pixels + (record->glyph_y + y) * atlas.width + record->glyph_x,
                        bitmap->buffer + (size_t)y * (size_t)bitmap->pitch, bitmap->width), 0);
            }
            advance += positions[i].x_advance;
        }
        check_equal((size_t)visible, count); check_true(count >= 2u);
    }
    
    
    
}
