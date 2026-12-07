#include "terminal_snapshot.h"

#include <cleartty/render_state.h>

const char *canvas_visit_snapshot(const gty_render_state *snapshot,
    canvas_cell_pass pass, canvas_cell_fn cell, void *context, canvas_cursor *cursor) {
    *cursor = (canvas_cursor){snapshot->cursor_row, snapshot->cursor_col, snapshot->cursor_visible};
    if (pass != GTY_CANVAS_TEXT) {
        for (uint32_t row = 0; row < snapshot->rows; ++row) {
            for (uint32_t col = 0; col < snapshot->cols; ++col) {
                const gty_cell *value = gty_render_state_cell(snapshot, row, col);
                const bool explicit = (value->attrs & (GTY_ATTR_BACKGROUND_SET | GTY_ATTR_INVERSE)) != 0u;
                if ((pass == GTY_CANVAS_DEFAULT_BACKGROUNDS && explicit) ||
                    (pass == GTY_CANVAS_EXPLICIT_BACKGROUNDS && !explicit)) continue;
                cell(context, row, col, value->foreground, value->background, NULL, 0);
            }
        }
        return NULL;
    }
    for (uint32_t row = 0; row < snapshot->rows; ++row) {
        for (uint32_t col = 0; col < snapshot->cols; ++col) {
            const gty_cell *value = gty_render_state_cell(snapshot, row, col);
            if (gty_cell_is_continuation(value) || value->codepoint == GTY_IMAGE_PLACEHOLDER) continue;
            gty_grapheme_view text = {0};
            const gty_status status = gty_grapheme_decode(snapshot->graphemes, &value->codepoint, &text);
            if (status != GTY_OK) return gty_status_string(status);
            cell(context, row, col, value->foreground, value->background, text.scalars, text.length);
        }
    }
    return NULL;
}
