#include <cleartty/render_state.h>
#include <cleartty/text_navigation.h>
#include "../common/checked.h"
#include "../common/allocation_internal.h"
#include "../vt/image_internal.h"
#include "../vt/grapheme_internal.h"

#include <stdlib.h>
#include <string.h>

cleartty_status cleartty_render_state_init(stl_allocator allocator, cleartty_render_state *state, uint32_t rows, uint32_t cols) {
    size_t cell_count;
    if (state == NULL || !allocator_valid(allocator) || rows == 0u || cols == 0u ||
        !size_mul((size_t)rows, (size_t)cols, &cell_count)) return CLEARTTY_INVALID_ARGUMENT;
    *state = (cleartty_render_state){0};
    state->_allocator = allocator;
    state->frame_delay_ms = UINT32_MAX;
    state->dirty_word_count = ((size_t)rows + 63u) / 64u;
    void *cells = NULL, *dirty = NULL;
    cleartty_status status = array_allocate(allocator, cell_count, sizeof(cleartty_cell), &cells, &state->_cells_bytes);
    state->cells = cells;
    if (status == CLEARTTY_OK) status = array_allocate(allocator, state->dirty_word_count, sizeof(uint64_t), &dirty, &state->_dirty_bytes);
    state->dirty_words = dirty;
    if (status == CLEARTTY_OK) status = cleartty_grapheme_store_create(allocator, &state->graphemes);
    if (status != CLEARTTY_OK) {
        cleartty_render_state_destroy(state);
        return status;
    }
    state->rows = rows;
    state->cols = cols;
    state->cursor_style = CLEARTTY_CURSOR_STEADY_UNDERLINE;
    return CLEARTTY_OK;
}

void cleartty_render_state_destroy(cleartty_render_state *state) {
    if (state == NULL) return;
    cleartty_image_draw_clear(&state->images);
    if (state->dirty_words != NULL) state->_allocator.deallocate(state->_allocator.context, state->dirty_words, state->_dirty_bytes);
    if (state->cells != NULL) state->_allocator.deallocate(state->_allocator.context, state->cells, state->_cells_bytes);
    cleartty_grapheme_store_destroy(state->graphemes);
    *state = (cleartty_render_state){0};
}

/* A new window has no previous published body. Its defined initial state is
 * the configured blank grid, never the writer's partially updated screen. */
static void render_state_initial(cleartty_render_state *state, const cleartty_screen *screen) {
    const cleartty_cell blank = {' ',screen->colors.foreground,screen->colors.background,0u,1u,0u};
    for (size_t i = 0u; i < (size_t)state->rows*state->cols; ++i) state->cells[i] = blank;
    for (uint32_t row = 0u; row < state->rows; ++row)
        state->dirty_words[row/64u] |= UINT64_C(1) << (row%64u);
    state->cursor_row = state->cursor_col = 0u; state->cursor_visible = false;
    state->cursor_style = screen->initial_cursor_style;
    state->background_color = screen->colors.background; state->cursor_color = screen->colors.cursor;
    state->background_override = state->cursor_override = false;
    state->dirty = CLEARTTY_DIRTY_FULL; state->has_snapshot = true;
}

cleartty_status cleartty_render_state_sync(cleartty_render_state *state, cleartty_screen *screen,
                                 size_t *out_rows_copied) {
    uint32_t row;
    size_t copied = 0u;
    size_t dirty_rows = 0u;
    if (state == NULL || screen == NULL || out_rows_copied == NULL ||
        state->rows != screen->rows || state->cols != screen->cols) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_browse_cursor browse;
    cleartty_status status = cleartty_screen_browse_get(screen,&browse);
    if (status != CLEARTTY_OK) return status;
    uint32_t delay;
    status = cleartty_screen_advance_time(screen,screen->clock_ms,&delay);
    if (status != CLEARTTY_OK) return status;
    if (cleartty_screen_synchronized_output(screen)) {
        bool fresh = !state->has_snapshot;
        if (fresh) render_state_initial(state,screen);
        /* Image animation may advance in the model; the retained body stays
         * immutable until release and needs only the synchronization deadline. */
        state->frame_delay_ms = (uint32_t)(screen->_sync_until_ms-screen->clock_ms);
        *out_rows_copied = fresh ? state->rows : 0u;
        return CLEARTTY_OK;
    }
    for (row = 0u; row < screen->rows; ++row) {
        if (state->has_snapshot && !cleartty_screen_row_dirty(screen, row) &&
            !(state->has_preedit && row >= state->preedit_first_row && row <= state->preedit_last_row)) continue;
        const cleartty_cell *cells = cleartty_screen_view_cell(screen, row, 0u);
        for (uint32_t col = 0u; col < screen->cols; ++col)
            if (!cleartty_cell_valid_color_refs(&cells[col])) return CLEARTTY_INVALID_DATA;
    }
    {
        state->frame_delay_ms = delay;
        status = images_snapshot(screen, &state->images);
        if (status != CLEARTTY_OK) return status;
    }
    if (cleartty_grapheme_store_copy(state->graphemes, screen->graphemes) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
    {
        status = grapheme_resolve_colors(state->graphemes, &screen->dynamic_colors);
        if (status != CLEARTTY_OK) return status;
    }
    for (row = 0u; row < screen->rows; ++row) {
        if (state->has_snapshot && !cleartty_screen_row_dirty(screen, row) &&
            !(state->has_preedit && row >= state->preedit_first_row && row <= state->preedit_last_row)) continue;
        memcpy(&state->cells[(size_t)row * state->cols],
               cleartty_screen_view_cell(screen, row, 0u),
               (size_t)state->cols * sizeof(cleartty_cell));
        for (uint32_t col = 0u; col < state->cols; ++col) {
            cleartty_cell *cell = &state->cells[(size_t)row * state->cols + col];
            cell->foreground = cleartty_cell_foreground(&screen->dynamic_colors, cell);
            cell->background = cleartty_cell_background(&screen->dynamic_colors, cell);
            cell->flags &= CLEARTTY_CELL_CONTINUATION;
        }
        state->dirty_words[row / 64u] |= UINT64_C(1) << (row % 64u);
        cleartty_screen_clear_row_dirty(screen, row);
        ++copied;
    }
    state->has_preedit = false;
    state->cursor_row = screen->cursor_row;
    state->cursor_col = screen->cursor_col;
    state->cursor_visible = screen->cursor_visible && screen->view_offset == 0u;
    state->cursor_style = screen->cursor_style;
    if (browse.active) {
        uint32_t top = screen->alternate_active ? 0u : screen->history_count-screen->view_offset;
        bool visible = browse.point.row >= top && browse.point.row-top < screen->rows;
        state->cursor_row = visible ? browse.point.row-top : 0u;
        state->cursor_col = browse.point.col;
        state->cursor_visible = visible;
        state->cursor_style = CLEARTTY_CURSOR_STEADY_BLOCK;
    }
    state->background_color = screen->dynamic_colors.background;
    state->cursor_color = screen->dynamic_colors.cursor;
    state->background_override = screen->dynamic_colors.background_override;
    state->cursor_override = screen->dynamic_colors.cursor_override;
    state->source_generation = screen->generation;
    state->has_snapshot = true;
    for (row = 0u; row < state->rows; ++row)
        if (cleartty_render_state_row_dirty(state, row)) ++dirty_rows;
    state->dirty = dirty_rows == 0u ? CLEARTTY_DIRTY_NONE :
        (dirty_rows == state->rows ? CLEARTTY_DIRTY_FULL : CLEARTTY_DIRTY_PARTIAL);
    *out_rows_copied = copied;
    return CLEARTTY_OK;
}

bool cleartty_render_state_row_dirty(const cleartty_render_state *state, uint32_t row) {
    if (state == NULL || row >= state->rows) return false;
    return (state->dirty_words[row / 64u] & (UINT64_C(1) << (row % 64u))) != 0u;
}

void cleartty_render_state_mark_row_clean(cleartty_render_state *state, uint32_t row) {
    size_t word;
    if (state == NULL || row >= state->rows) return;
    state->dirty_words[row / 64u] &= ~(UINT64_C(1) << (row % 64u));
    state->dirty = CLEARTTY_DIRTY_NONE;
    for (word = 0u; word < state->dirty_word_count; ++word) {
        if (state->dirty_words[word] != 0u) { state->dirty = CLEARTTY_DIRTY_PARTIAL; break; }
    }
}

void cleartty_render_state_mark_clean(cleartty_render_state *state) {
    if (state == NULL) return;
    memset(state->dirty_words, 0, state->dirty_word_count * sizeof(uint64_t));
    state->dirty = CLEARTTY_DIRTY_NONE;
}

const cleartty_cell *cleartty_render_state_cell(const cleartty_render_state *state, uint32_t row, uint32_t col) {
    if (state == NULL || row >= state->rows || col >= state->cols) return NULL;
    return &state->cells[(size_t)row * state->cols + col];
}
