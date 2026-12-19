#include "terminal_font.h"

#include <cleartty/render_state.h>
#include <tinytest.h>

typedef struct glyph_result {
    size_t count;
    uint32_t last_scalar;
} glyph_result;

static int record_glyph(void *context, const canvas_glyph *glyph) {
    glyph_result *result = context;
    ++result->count;
    result->last_scalar = glyph->mtsdf_scalar;
    return 1;
}

suite("gCanvas row shaping without a window") {
    static cleartty_screen screen;
    static cleartty_render_state snapshot;
    static struct cleartty_font *font;
    static canvas_atlas_set atlas;
    static canvas_glyph_buffer buffer;

    before_each() {
        check_null(canvas_font_open("tests/data/JetBrainsMonoNoNF-Regular.ttf", 16, 1, &font));
        check_null(canvas_font_atlases(font, &atlas));
        check_equal(cleartty_screen_init(cleartty_heap_allocator(), &screen, 1u, 201u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &snapshot, 1u, 201u), CLEARTTY_OK);
    }

    after_each() {
        canvas_glyph_buffer_destroy(&buffer);
        cleartty_render_state_destroy(&snapshot);
        cleartty_screen_destroy(&screen);
        canvas_font_close(font);
        font = NULL;
    }

    it("keeps all combining marks and reuses the expanded row for both rendering modes") {
        for (unsigned i = 0; i < 200u; ++i) {
            check_equal(cleartty_screen_put(&screen, 'x'), CLEARTTY_OK);
            check_equal(cleartty_screen_put(&screen, 0x0301u), CLEARTTY_OK);
        }
        check_equal(cleartty_screen_put(&screen, 'A'), CLEARTTY_OK);
        size_t copied = 0;
        check_equal(cleartty_render_state_sync(&snapshot, &screen, &copied), CLEARTTY_OK);

        const void *storage = NULL;
        const int modes[] = {1, 0, 1};
        for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i) {
            glyph_result result = {0};
            check_null(canvas_font_draw(font, &atlas, &snapshot, &buffer, modes[i], record_glyph, &result));
            check_equal(result.count, (size_t)401u);
            check_equal(result.last_scalar, modes[i] ? (uint32_t)'A' : 0u);
            if (storage != NULL) check_true(storage == buffer.cells);
            storage = buffer.cells;
        }
        cleartty_screen_reset(&screen);
        check_equal(cleartty_render_state_sync(&snapshot, &screen, &copied), CLEARTTY_OK);
        glyph_result blank = {0};
        check_null(canvas_font_draw(font, &atlas, &snapshot, &buffer, 1, record_glyph, &blank));
        check_equal(blank.count, (size_t)0u);
    }

    it("validates empty rows and rejects oversized grids before drawing") {
        cleartty_render_state invalid = {.rows = 1u};
        glyph_result result = {0};
        check_not_null(canvas_font_draw(font, &atlas, &invalid, &buffer, 0, record_glyph, &result));
        invalid.cols = CANVAS_MAX_COLS + 1u;
        check_not_null(canvas_font_draw(font, &atlas, &invalid, &buffer, 0, record_glyph, &result));
        check_equal(result.count, (size_t)0u);
    }
}
