#include "selection_owner_internal.h"

uint32_t selection_view_top(const cleartty_screen *screen) {
    return screen->alternate_active ? 0u : screen->history_count - screen->view_offset;
}

void selection_owner_forget(selection_owner *owner) {
    owner->selection = (cleartty_selection){0};
    owner->selection_dragging = owner->selection_moved = owner->selection_browsing = false;
    owner->selection_row_count = 0u;
}

cleartty_selection selection_owner_projection(const selection_owner *owner, const cleartty_screen *screen) {
    cleartty_selection result = owner->selection;
    uint32_t top = selection_view_top(screen), end = top + screen->rows;
    if (!result.active || result.last_row < top || result.first_row >= end) return (cleartty_selection){0};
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

cleartty_status selection_owner_remember(selection_owner *owner, const cleartty_screen *screen) {
    uint32_t index;
    owner->selection_row_count = 0u;
    if (!owner->selection.active) return CLEARTTY_OK;
    owner->selection_alternate = screen->alternate_active;
    for (index = owner->selection.first_row; index <= owner->selection.last_row; ++index) {
        uint64_t token = cleartty_screen_logical_row_token(screen, index);
        if (token == 0u) return CLEARTTY_CAPACITY_EXCEEDED;
        owner->selection_row_tokens[owner->selection_row_count++] = token;
    }
    return CLEARTTY_OK;
}

/* Follow unchanged logical rows across output and history scrolling. */
void selection_owner_revalidate(selection_owner *owner, cleartty_screen *screen) {
    uint32_t row, index;
    uint32_t total = screen->rows + (screen->alternate_active ? 0u : screen->history_count);
    if (owner->selection_dragging && !owner->selection.active &&
        owner->selection_alternate == screen->alternate_active) {
        for (row = 0u; row < total; ++row) {
            if (cleartty_screen_logical_row_token(screen, row) != owner->selection_anchor_token) continue;
            owner->selection_anchor_row = row;
            return;
        }
    }
    if (owner->selection.active && owner->selection_row_count != 0u &&
        owner->selection_alternate == screen->alternate_active) {
        for (row = 0u; row < total; ++row)
            if (cleartty_screen_logical_row_token(screen, row) == owner->selection_row_tokens[0]) break;
        if (owner->selection_row_count <= total - row) {
            for (index = 1u; index < owner->selection_row_count; ++index)
                if (cleartty_screen_logical_row_token(screen, row + index) != owner->selection_row_tokens[index]) break;
            if (index == owner->selection_row_count) {
                if (row != owner->selection.first_row) {
                    if (owner->selection_browsing || owner->selection_dragging)
                        owner->selection_anchor_row = row+(owner->selection_anchor_row-owner->selection.first_row);
                    owner->selection.first_row = row;
                    owner->selection.last_row = row + owner->selection_row_count - 1u;
                    cleartty_screen_mark_all_dirty(screen);
                }
                return;
            }
        }
    }
    selection_owner_forget(owner);
    cleartty_screen_mark_all_dirty(screen);
}

cleartty_status selection_owner_begin(selection_owner *owner, cleartty_screen *screen,
    uint32_t row, uint32_t col, cleartty_selection_unit unit, bool *out_repaint) {
    if (row >= screen->rows) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_selection candidate;
    const uint32_t anchor = selection_view_top(screen) + row;
    cleartty_status status = cleartty_selection_set_logical_unit(&candidate, screen, anchor, col, anchor, col, unit);
    if (status != CLEARTTY_OK) return status;
    const bool immediate = unit == CLEARTTY_SELECT_WORD || unit == CLEARTTY_SELECT_LINE;
    const uint64_t anchor_token = cleartty_screen_logical_row_token(screen, anchor);
    if (!anchor_token) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!immediate) candidate = (cleartty_selection){0};
    const bool repaint = owner->selection.active || candidate.active;
    owner->selection = candidate;
    owner->selection_anchor_row = anchor;
    owner->selection_anchor_col = col;
    owner->selection_anchor_token = anchor_token;
    owner->selection_alternate = screen->alternate_active;
    owner->selection_dragging = true;
    owner->selection_browsing = false;
    owner->selection_moved = immediate;
    owner->selection_unit = unit;
    owner->selection_row_count = 0u;
    if (repaint) cleartty_screen_mark_all_dirty(screen);
    *out_repaint = repaint;
    return selection_owner_remember(owner, screen);
}

cleartty_status selection_owner_extend(selection_owner *owner, cleartty_screen *screen,
    int64_t scroll_rows, uint32_t row, uint32_t col, bool finish, bool strict,
    bool *out_dragging, bool *out_repaint) {
    if (row >= screen->rows || col >= screen->cols) return CLEARTTY_INVALID_ARGUMENT;
    if (!owner->selection_dragging) {
        if (strict) return CLEARTTY_INVALID_STATE;
        *out_dragging = false;
        *out_repaint = false;
        return CLEARTTY_OK;
    }
    bool repaint = cleartty_screen_scroll_view(screen, scroll_rows);
    const uint32_t logical_row = selection_view_top(screen) + row;
    cleartty_selection candidate;
    cleartty_status status = cleartty_selection_set_logical_unit(&candidate, screen,
        owner->selection_anchor_row, owner->selection_anchor_col, logical_row, col, owner->selection_unit);
    if (status != CLEARTTY_OK) return status;
    const bool moved = owner->selection_moved || logical_row != owner->selection_anchor_row ||
        col != owner->selection_anchor_col;
    if (moved) {
        const cleartty_selection *old = &owner->selection;
        const bool rows_changed = !old->active || old->first_row != candidate.first_row ||
            old->last_row != candidate.last_row;
        repaint = repaint || rows_changed || old->first_col != candidate.first_col || old->last_col != candidate.last_col;
        owner->selection = candidate;
        if (rows_changed) status = selection_owner_remember(owner, screen);
    }
    owner->selection_moved = moved;
    if (finish) owner->selection_dragging = false;
    if (repaint) cleartty_screen_mark_all_dirty(screen);
    if (status != CLEARTTY_OK) return status;
    *out_repaint = repaint;
    *out_dragging = !finish;
    return CLEARTTY_OK;
}

cleartty_status selection_owner_end(selection_owner *owner, const cleartty_screen *screen) {
    owner->selection_dragging = false;
    return selection_owner_remember(owner, screen);
}

bool selection_owner_clear(selection_owner *owner, cleartty_screen *screen, bool *out_cleared) {
    const bool repaint = owner->selection.active;
    *out_cleared = repaint || owner->selection_dragging;
    selection_owner_forget(owner);
    if (repaint) cleartty_screen_mark_all_dirty(screen);
    return repaint;
}

cleartty_status selection_owner_copy(const selection_owner *owner, const cleartty_screen *screen,
    bool selection_only, char *destination, size_t capacity, size_t *out_length) {
    if (selection_only && !owner->selection.active) {
        if (out_length == NULL || (capacity != 0u && destination == NULL)) return CLEARTTY_INVALID_ARGUMENT;
        *out_length = 0;
        if (capacity == 0u) return CLEARTTY_CAPACITY_EXCEEDED;
        destination[0] = '\0';
        return CLEARTTY_OK;
    }
    return cleartty_screen_copy_logical_lines(screen,
        owner->selection.active ? &owner->selection : NULL, destination, capacity, out_length);
}

void selection_owner_overlay(const selection_owner *owner, const cleartty_screen *screen,
    cleartty_render_state *render_state) {
    if (!owner->selection.active) return;
    const cleartty_selection visible = selection_owner_projection(owner, screen);
    /* Idempotent: selection transitions dirty the source, so old overlays
     * vanish on the next snapshot. Never change the original Screen styles. */
    for (uint32_t row = visible.first_row; visible.active && row <= visible.last_row; ++row) {
        uint32_t first = visible.rectangular || row == visible.first_row ? visible.first_col : 0u;
        uint32_t last = visible.rectangular || row == visible.last_row ? visible.last_col : render_state->cols - 1u;
        const cleartty_cell *cells = cleartty_screen_view_cell(screen, row, 0u);
        if (first != 0u && cleartty_cell_is_continuation(&cells[first])) --first;
        if (last + 1u < render_state->cols && cells[last].width == 2u) ++last;
        for (uint32_t col = first; col <= last; ++col) {
            cleartty_cell *cell = &render_state->cells[(size_t)row * render_state->cols + col];
            cell->foreground = screen->colors.selection_foreground;
            cell->background = screen->colors.selection_background;
            cell->attrs = (uint16_t)((cell->attrs & (uint16_t)~CLEARTTY_ATTR_INVERSE) | CLEARTTY_ATTR_BACKGROUND_SET);
        }
    }
}
