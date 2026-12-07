#include "selection_owner_internal.h"

uint32_t gty_selection_view_top(const gty_screen *screen) {
    return screen->alternate_active ? 0u : screen->history_count - screen->view_offset;
}

void gty_selection_owner_forget(gty_selection_owner *owner) {
    owner->selection = (gty_selection){0};
    owner->selection_dragging = owner->selection_moved = owner->selection_browsing = false;
    owner->selection_row_count = 0u;
}

gty_selection gty_selection_owner_projection(const gty_selection_owner *owner, const gty_screen *screen) {
    gty_selection result = owner->selection;
    uint32_t top = gty_selection_view_top(screen), end = top + screen->rows;
    if (!result.active || result.last_row < top || result.first_row >= end) return (gty_selection){0};
    if (result.first_row < top) {
        result.first_row = top;
        if (!result.rectangular) result.first_col = 0u;
    }
    if (result.last_row >= end) {
        result.last_row = end - 1u;
        if (!result.rectangular) result.last_col = screen->cols - 1u;
    }
    result.first_row -= top; result.last_row -= top;
    return result;
}

gty_status gty_selection_owner_remember(gty_selection_owner *owner, const gty_screen *screen) {
    uint32_t index;
    owner->selection_row_count = 0u;
    if (!owner->selection.active) return GTY_OK;
    owner->selection_alternate = screen->alternate_active;
    for (index = owner->selection.first_row; index <= owner->selection.last_row; ++index) {
        uint64_t token = gty_screen_logical_row_token(screen, index);
        if (token == 0u) return GTY_CAPACITY_EXCEEDED;
        owner->selection_row_tokens[owner->selection_row_count++] = token;
    }
    return GTY_OK;
}

/* Called once per changed parser batch by the terminal owner. A completed range
 * follows unchanged contiguous logical rows, including offscreen history.
 * Drags retain the original cancel-on-output rule. */
void gty_selection_owner_revalidate(gty_selection_owner *owner, gty_screen *screen) {
    uint32_t row, index;
    uint32_t total = screen->rows + (screen->alternate_active ? 0u : screen->history_count);
    if (!owner->selection_dragging && owner->selection.active &&
        owner->selection_row_count != 0u &&
        owner->selection_alternate == screen->alternate_active) {
        for (row = 0u; row < total; ++row)
            if (gty_screen_logical_row_token(screen, row) == owner->selection_row_tokens[0]) break;
        if (owner->selection_row_count <= total - row) {
            for (index = 1u; index < owner->selection_row_count; ++index)
                if (gty_screen_logical_row_token(screen, row + index) != owner->selection_row_tokens[index]) break;
            if (index == owner->selection_row_count) {
                if (row != owner->selection.first_row) {
                    if (owner->selection_browsing)
                        owner->selection_anchor_row = row+(owner->selection_anchor_row-owner->selection.first_row);
                    owner->selection.first_row = row;
                    owner->selection.last_row = row + owner->selection_row_count - 1u;
                    gty_screen_mark_all_dirty(screen);
                }
                return;
            }
        }
    }
    gty_selection_owner_forget(owner);
    gty_screen_mark_all_dirty(screen);
}

gty_status gty_selection_owner_begin(gty_selection_owner *owner, gty_screen *screen,
    uint32_t row, uint32_t col, gty_selection_unit unit, bool *out_repaint) {
    if (row >= screen->rows) return GTY_INVALID_ARGUMENT;
    gty_selection candidate;
    const uint32_t anchor = gty_selection_view_top(screen) + row;
    gty_status status = gty_selection_set_logical_unit(&candidate, screen, anchor, col, anchor, col, unit);
    if (status != GTY_OK) return status;
    const bool immediate = unit == GTY_SELECT_WORD || unit == GTY_SELECT_LINE;
    if (!immediate) candidate = (gty_selection){0};
    const bool repaint = owner->selection.active || candidate.active;
    owner->selection = candidate;
    owner->selection_anchor_row = anchor;
    owner->selection_anchor_col = col;
    owner->selection_dragging = true;
    owner->selection_browsing = false;
    owner->selection_moved = immediate;
    owner->selection_unit = unit;
    owner->selection_row_count = 0u;
    if (repaint) gty_screen_mark_all_dirty(screen);
    *out_repaint = repaint;
    return GTY_OK;
}

gty_status gty_selection_owner_extend(gty_selection_owner *owner, gty_screen *screen,
    int64_t scroll_rows, uint32_t row, uint32_t col, bool finish, bool strict,
    bool *out_dragging, bool *out_repaint) {
    if (row >= screen->rows || col >= screen->cols) return GTY_INVALID_ARGUMENT;
    if (!owner->selection_dragging) {
        if (strict) return GTY_INVALID_STATE;
        *out_dragging = false;
        *out_repaint = false;
        return GTY_OK;
    }
    bool repaint = gty_screen_scroll_view(screen, scroll_rows);
    const uint32_t logical_row = gty_selection_view_top(screen) + row;
    gty_selection candidate;
    gty_status status = gty_selection_set_logical_unit(&candidate, screen,
        owner->selection_anchor_row, owner->selection_anchor_col, logical_row, col, owner->selection_unit);
    if (status != GTY_OK) return status;
    const bool moved = owner->selection_moved || logical_row != owner->selection_anchor_row ||
        col != owner->selection_anchor_col;
    if (moved) {
        const gty_selection *old = &owner->selection;
        repaint = repaint || !old->active || old->first_row != candidate.first_row ||
            old->first_col != candidate.first_col || old->last_row != candidate.last_row ||
            old->last_col != candidate.last_col;
        owner->selection = candidate;
    }
    owner->selection_moved = moved;
    if (finish) {
        owner->selection_dragging = false;
        status = gty_selection_owner_remember(owner, screen);
    }
    if (repaint) gty_screen_mark_all_dirty(screen);
    if (status != GTY_OK) return status;
    *out_repaint = repaint;
    *out_dragging = !finish;
    return GTY_OK;
}

gty_status gty_selection_owner_end(gty_selection_owner *owner, const gty_screen *screen) {
    owner->selection_dragging = false;
    return gty_selection_owner_remember(owner, screen);
}

bool gty_selection_owner_clear(gty_selection_owner *owner, gty_screen *screen, bool *out_cleared) {
    const bool repaint = owner->selection.active;
    *out_cleared = repaint || owner->selection_dragging;
    gty_selection_owner_forget(owner);
    if (repaint) gty_screen_mark_all_dirty(screen);
    return repaint;
}

gty_status gty_selection_owner_copy(const gty_selection_owner *owner, const gty_screen *screen,
    bool selection_only, char *destination, size_t capacity, size_t *out_length) {
    if (selection_only && !owner->selection.active) {
        if (out_length == NULL || (capacity != 0u && destination == NULL)) return GTY_INVALID_ARGUMENT;
        *out_length = 0;
        if (capacity == 0u) return GTY_CAPACITY_EXCEEDED;
        destination[0] = '\0';
        return GTY_OK;
    }
    return gty_screen_copy_logical_lines(screen,
        owner->selection.active ? &owner->selection : NULL, destination, capacity, out_length);
}

void gty_selection_owner_overlay(const gty_selection_owner *owner, const gty_screen *screen,
    gty_render_state *render_state) {
    if (!owner->selection.active) return;
    const gty_selection visible = gty_selection_owner_projection(owner, screen);
    /* Idempotent: selection transitions dirty the source, so old overlays
     * vanish on the next snapshot. Never change the original Screen styles. */
    for (uint32_t row = visible.first_row; visible.active && row <= visible.last_row; ++row) {
        uint32_t first = visible.rectangular || row == visible.first_row ? visible.first_col : 0u;
        uint32_t last = visible.rectangular || row == visible.last_row ? visible.last_col : render_state->cols - 1u;
        const gty_cell *cells = gty_screen_view_cell(screen, row, 0u);
        if (first != 0u && gty_cell_is_continuation(&cells[first])) --first;
        if (last + 1u < render_state->cols && cells[last].width == 2u) ++last;
        for (uint32_t col = first; col <= last; ++col) {
            gty_cell *cell = &render_state->cells[(size_t)row * render_state->cols + col];
            cell->foreground = screen->colors.selection_foreground;
            cell->background = screen->colors.selection_background;
            cell->attrs = (uint16_t)((cell->attrs & (uint16_t)~GTY_ATTR_INVERSE) | GTY_ATTR_BACKGROUND_SET);
        }
    }
}
