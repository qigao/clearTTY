#include "preedit_owner_internal.h"
#include "../common/allocation_internal.h"

static const uint32_t preedit_foreground = UINT32_C(0xffffffff);
static const uint32_t preedit_background = UINT32_C(0x202020ff);
static const uint32_t preedit_target = UINT32_C(0x264f78ff);
static const uint32_t preedit_error = UINT32_C(0xff5555ff);

struct cleartty_preedit { stl_allocator allocator; cleartty_screen work[2]; unsigned active; uint32_t count, caret; };
typedef struct preedit_place { uint32_t first, last, caret_row, caret_col; } preedit_place;

cleartty_status cleartty_preedit_create(stl_allocator allocator, cleartty_preedit **out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = NULL;
    if (!allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    void *storage = NULL; size_t bytes;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(cleartty_preedit), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    cleartty_preedit *p = storage; p->allocator = allocator;
    for (unsigned i = 0u; i < 2u; ++i) {
        status = cleartty_screen_init_with_history(allocator, &p->work[i], 1u, CLEARTTY_PREEDIT_MAX_CELLS, 0u);
        if (status != CLEARTTY_OK) { cleartty_preedit_destroy(p); return status; }
    }
    *out = p; return CLEARTTY_OK;
}
void cleartty_preedit_destroy(cleartty_preedit *p) {
    if (p == NULL) return;
    for (unsigned i = 0u; i < 2u; ++i) cleartty_screen_destroy(&p->work[i]);
    stl_allocator allocator = p->allocator;
    allocator.deallocate(allocator.context, p, sizeof(*p));
}

cleartty_status cleartty_preedit_update(cleartty_preedit *p, vstr text, const uint8_t *attributes,
    size_t units, size_t caret) {
    if (p == NULL || !vstr_is_valid(text) || (units != 0u && attributes == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (units > CLEARTTY_PREEDIT_MAX_UNITS || text.len > CLEARTTY_PREEDIT_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (caret > units || !vstr_utf8_valid(text)) return CLEARTTY_INVALID_DATA;
    unsigned next = p->active ^ 1u;
    cleartty_screen *s = &p->work[next];
    cleartty_screen_reset(s);
    size_t seen = 0u;
    vstr input = text;
    while (input.len != 0u) {
        uint32_t scalar;
        if (!vstr_utf8_next(&input, &scalar)) return CLEARTTY_INVALID_DATA;
        if (scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu)) return CLEARTTY_INVALID_DATA;
        size_t width = scalar > 0xffffu ? 2u : 1u;
        if (width > units - seen) return CLEARTTY_INVALID_DATA;
        if (width == 2u && (caret == seen + 1u || attributes[seen] != attributes[seen + 1u])) return CLEARTTY_INVALID_DATA;
        for (size_t i = seen; i < seen + width; ++i) if (attributes[i] > 5u) return CLEARTTY_INVALID_DATA;
        cleartty_status status = cleartty_screen_put(s, scalar);
        if (status != CLEARTTY_OK) return status;
        seen += width;
    }
    if (seen != units) return CLEARTTY_INVALID_DATA;
    uint32_t count = s->row_states[0].used, projected = count;
    seen = 0u;
    for (uint32_t col = 0u; col < count;) {
        cleartty_cell *cell = &s->cells[col];
        cleartty_grapheme_view cluster;
        cleartty_status status = cleartty_grapheme_decode(s->graphemes, &cell->codepoint, &cluster);
        if (status != CLEARTTY_OK) return status;
        size_t end = seen;
        for (size_t i = 0u; i < cluster.length; ++i) end += cluster.scalars[i] > 0xffffu ? 2u : 1u;
        if (end > units) return CLEARTTY_INVALID_DATA;
        bool target = false, error = false;
        for (size_t i = seen; i < end; ++i) {
            target |= attributes[i] == 1u || attributes[i] == 3u;
            error |= attributes[i] == 4u;
        }
        if (caret >= seen && caret < end) projected = col;
        for (uint32_t i = 0u; i < cell->width; ++i) {
            s->cells[col + i].foreground = !target && error ? preedit_error : preedit_foreground;
            s->cells[col + i].background = target ? preedit_target : preedit_background;
            s->cells[col + i].flags &= CLEARTTY_CELL_CONTINUATION;
            s->cells[col + i].attrs = CLEARTTY_ATTR_UNDERLINE;
        }
        seen = end; col += cell->width;
    }
    if (seen != units) return CLEARTTY_INVALID_DATA;
    p->active = next; p->count = count; p->caret = projected;
    return CLEARTTY_OK;
}

static cleartty_status preedit_layout(const cleartty_preedit *p, uint32_t rows, uint32_t cols,
    uint32_t anchor_row, uint32_t anchor_col, preedit_place *out) {
    if (p == NULL || rows == 0u || cols == 0u || anchor_row >= rows || anchor_col >= cols) return CLEARTTY_INVALID_ARGUMENT;
    preedit_place result = {anchor_row, anchor_row, anchor_row, anchor_col};
    if (p->count == 0u) { *out = result; return CLEARTTY_OK; }
    const cleartty_cell *cells = p->work[p->active].cells;
    uint32_t row = 0u, col = anchor_col, last_row = 0u, last_col = col;
    uint32_t caret_row = 0u, caret_col = col;
    for (uint32_t i = 0u; i < p->count; i += cells[i].width) {
        uint32_t width = cells[i].width;
        if (width > cols) return CLEARTTY_CAPACITY_EXCEEDED;
        if (width > cols - col) { ++row; col = 0u; }
        if (i == p->caret) { caret_row = row; caret_col = col; }
        last_row = row; last_col = col; col += width;
    }
    uint32_t lines = row + 1u;
    if (lines > rows) return CLEARTTY_CAPACITY_EXCEEDED;
    result.first = anchor_row < rows - lines ? anchor_row : rows - lines;
    result.last = result.first + row;
    if (p->caret == p->count) {
        caret_row = row; caret_col = col;
        if (col == cols) {
            if (result.first + row + 1u < rows) { ++caret_row; caret_col = 0u; }
            else { caret_row = last_row; caret_col = last_col; }
        }
    }
    result.caret_row = result.first + caret_row; result.caret_col = caret_col;
    *out = result; return CLEARTTY_OK;
}

cleartty_status cleartty_preedit_cursor(const cleartty_preedit *p, uint32_t rows, uint32_t cols,
    uint32_t anchor_row, uint32_t anchor_col, uint32_t *out_row, uint32_t *out_col) {
    if (out_row == NULL || out_col == NULL) return CLEARTTY_INVALID_ARGUMENT;
    preedit_place place;
    cleartty_status status = preedit_layout(p, rows, cols, anchor_row, anchor_col, &place);
    if (status == CLEARTTY_OK) { *out_row = place.caret_row; *out_col = place.caret_col; }
    return status;
}

static void preedit_blank(cleartty_render_state *state, uint32_t row, uint32_t col) {
    state->cells[(size_t)row * state->cols + col] =
        (cleartty_cell){' ', preedit_foreground, preedit_background, 0u, 1u, 0u};
}

cleartty_status cleartty_preedit_apply(const cleartty_preedit *p, cleartty_render_state *state, size_t *out_rows) {
    if (p == NULL || state == NULL || out_rows == NULL || state->cells == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!state->has_snapshot || state->has_preedit) return CLEARTTY_INVALID_STATE;
    if (state->rows == 0u || state->cols == 0u || state->cursor_row >= state->rows ||
        state->cursor_col > state->cols) return CLEARTTY_INVALID_DATA;
    if (p->count == 0u) { *out_rows = 0u; return CLEARTTY_OK; }
    uint32_t col = state->cursor_col < state->cols ? state->cursor_col : state->cols - 1u;
    if (cleartty_cell_is_continuation(&state->cells[(size_t)state->cursor_row * state->cols + col])) {
        if (col == 0u) return CLEARTTY_INVALID_DATA;
        --col;
    }
    preedit_place place;
    cleartty_status status = preedit_layout(p, state->rows, state->cols, state->cursor_row, col, &place);
    if (status != CLEARTTY_OK) return status;
    const cleartty_screen *source = &p->work[p->active];
    uint32_t row = place.first;
    for (uint32_t i = 0u; i < p->count; i += source->cells[i].width) {
        cleartty_cell cell = source->cells[i];
        if (cell.width > state->cols - col) {
            while (col < state->cols) preedit_blank(state, row, col++);
            ++row; col = 0u;
        }
        for (uint32_t offset = 0u; offset < cell.width; ++offset) {
            const cleartty_cell *old = &state->cells[(size_t)row * state->cols + col + offset];
            if (old->width == 2u && !cleartty_cell_is_continuation(old) && offset + 1u == cell.width && col + offset + 1u < state->cols)
                preedit_blank(state, row, col + offset + 1u);
        }
        status = cleartty_grapheme_store_import(state->graphemes, state->cells, (size_t)state->rows * state->cols,
            source->graphemes, cell.codepoint, &cell.codepoint);
        if (status != CLEARTTY_OK) return status;
        state->cells[(size_t)row * state->cols + col] = cell;
        if (cell.width == 2u) state->cells[(size_t)row * state->cols + col + 1u] = source->cells[i + 1u];
        col += cell.width;
    }
    for (row = place.first; row <= place.last; ++row)
        state->dirty_words[row / 64u] |= UINT64_C(1) << (row % 64u);
    if (state->dirty != CLEARTTY_DIRTY_FULL) state->dirty = CLEARTTY_DIRTY_PARTIAL;
    state->has_preedit = true; state->preedit_first_row = place.first; state->preedit_last_row = place.last;
    state->cursor_row = place.caret_row; state->cursor_col = place.caret_col;
    state->cursor_visible = true; state->cursor_style = CLEARTTY_CURSOR_STEADY_BAR;
    *out_rows = (size_t)(place.last - place.first) + 1u;
    return CLEARTTY_OK;
}

cleartty_status preedit_owner_cursor(const cleartty_preedit *preedit, const cleartty_screen *screen,
    uint32_t *out_row, uint32_t *out_col) {
    uint32_t row = screen->cursor_row;
    uint32_t col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
    if (screen->view_offset != 0u) {
        *out_row = row;
        *out_col = col;
        return CLEARTTY_OK;
    }
    const cleartty_cell *cell = cleartty_screen_view_cell(screen, row, col);
    if (cleartty_cell_is_continuation(cell) && col != 0u) --col;
    return cleartty_preedit_cursor(preedit, screen->rows, screen->cols, row, col, out_row, out_col);
}

cleartty_status preedit_owner_overlay(const cleartty_preedit *preedit, const cleartty_screen *screen,
    cleartty_render_state *state, size_t *out_rows) {
    if (cleartty_screen_synchronized_output(screen) || screen->view_offset != 0u || screen->_browse.active)
        return CLEARTTY_OK;
    size_t touched;
    const cleartty_status status = cleartty_preedit_apply(preedit, state, &touched);
    if (status == CLEARTTY_OK && *out_rows == 0u) *out_rows = touched;
    return status;
}
