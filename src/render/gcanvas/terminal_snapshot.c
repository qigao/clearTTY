#include "terminal_snapshot.h"

#include <cleartty/render_state.h>

const char *canvas_visit_snapshot(const cleartty_render_state *snapshot,
    canvas_cell_pass pass, canvas_cell_fn cell, void *context, canvas_cursor *cursor) {
    *cursor = (canvas_cursor){snapshot->cursor_row, snapshot->cursor_col, snapshot->cursor_visible};
    if (pass != CANVAS_TEXT) {
        for (uint32_t row = 0; row < snapshot->rows; ++row) {
            for (uint32_t col = 0; col < snapshot->cols; ++col) {
                const cleartty_cell *value = cleartty_render_state_cell(snapshot, row, col);
                const bool inverse = (value->attrs & CLEARTTY_ATTR_INVERSE) != 0u;
                const bool explicit = inverse || (value->attrs & CLEARTTY_ATTR_BACKGROUND_SET) != 0u;
                if ((pass == CANVAS_DEFAULT_BACKGROUNDS && explicit) ||
                    (pass == CANVAS_EXPLICIT_BACKGROUNDS && !explicit)) continue;
                cell(context, row, col, inverse ? value->background : value->foreground,
                    inverse ? value->foreground : value->background, NULL, 0);
            }
        }
        return NULL;
    }
    for (uint32_t row = 0; row < snapshot->rows; ++row) {
        for (uint32_t col = 0; col < snapshot->cols; ++col) {
            const cleartty_cell *value = cleartty_render_state_cell(snapshot, row, col);
            if (cleartty_cell_is_continuation(value) || value->codepoint == CLEARTTY_IMAGE_PLACEHOLDER) continue;
            cleartty_grapheme_view text = {0};
            const cleartty_status status = cleartty_grapheme_decode(snapshot->graphemes, &value->codepoint, &text);
            if (status != CLEARTTY_OK) return cleartty_status_string(status);
            const bool inverse = (value->attrs & CLEARTTY_ATTR_INVERSE) != 0u;
            cell(context, row, col, inverse ? value->background : value->foreground,
                inverse ? value->foreground : value->background, text.scalars, text.length);
        }
    }
    return NULL;
}
