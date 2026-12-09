#include "screen_internal.h"

cleartty_status cleartty_screen_find(const cleartty_screen *screen, const uint32_t *query, size_t length,
                           cleartty_search_origin origin, bool backwards,
                           cleartty_search_match *out_match) {
    size_t prefix[CLEARTTY_SEARCH_MAX_CODEPOINTS], index, matched;
    uint32_t positions[CLEARTTY_SEARCH_MAX_CODEPOINTS], row, total;
    cleartty_search_match preferred = {0}, wrapped = {0};
    size_t seen = 0u;
    bool previous_soft = false;
    if (screen == NULL || screen->cells == NULL || screen->rows == 0u || screen->cols == 0u ||
        query == NULL || length == 0u || out_match == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (length > CLEARTTY_SEARCH_MAX_CODEPOINTS) return CLEARTTY_CAPACITY_EXCEEDED;
    if (screen->history_count > screen->history_capacity || screen->history_capacity > CLEARTTY_HISTORY_MAX_ROWS ||
        screen->rows > CLEARTTY_MAX_SCREEN_ROWS || screen->cols > CLEARTTY_MAX_SCREEN_COLS ||
        (screen->history_count != 0u && screen->history_cells == NULL)) return CLEARTTY_INVALID_STATE;
    total = screen->rows + (screen->alternate_active ? 0u : screen->history_count);
    if (origin.row >= total || origin.col >= screen->cols) return CLEARTTY_INVALID_ARGUMENT;
    for (index = 0u; index < length; ++index)
        if (query[index] < 0x20u || (query[index] >= 0x7fu && query[index] <= 0x9fu) ||
            query[index] > 0x10ffffu || (query[index] >= 0xd800u && query[index] <= 0xdfffu))
            return CLEARTTY_INVALID_DATA;
    /* KMP avoids rescanning a long repeated prefix at every cell. A bounded
     * ring of owner columns recovers the starting column across wide cells. */
    prefix[0] = 0u;
    for (index = 1u, matched = 0u; index < length; ++index) {
        while (matched != 0u && query[index] != query[matched]) matched = prefix[matched - 1u];
        if (query[index] == query[matched]) ++matched;
        prefix[index] = matched;
    }
    matched = 0u;
    for (row = 0u; row < total; ++row) {
        const cleartty_cell *cells; cleartty_row_state state;
        cleartty_status status = screen_text_row(screen, row, &cells, &state);
        if (status != CLEARTTY_OK) return status;
        uint32_t col;
        if (!previous_soft) { matched = 0u; seen = 0u; }
        previous_soft = state.wrap_at != 0u;
        uint32_t end = previous_soft ? state.wrap_at : state.used;
        for (col = 0u; col < end; ++col) {
            cleartty_grapheme_view text;
            size_t scalar_index;
            if (cleartty_cell_is_continuation(&cells[col])) continue;
            if (cleartty_grapheme_decode(screen->graphemes, &cells[col].codepoint, &text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
            for (scalar_index = 0u; scalar_index < text.length; ++scalar_index) {
                uint32_t scalar = text.scalars[scalar_index] == 0u ? ' ' : text.scalars[scalar_index];
                cleartty_search_match candidate;
                bool after, same, primary;
                positions[seen++ % length] = row * screen->cols + col;
                while (matched != 0u && scalar != query[matched]) matched = prefix[matched - 1u];
                if (scalar == query[matched]) ++matched;
                if (matched != length) continue;
                uint32_t start = positions[(seen - length) % length];
                candidate = (cleartty_search_match){start / screen->cols, start % screen->cols,
                    col + (cells[col].width == 2u && col + 1u < screen->cols ? 1u : 0u), true, false, row};
                after = candidate.row > origin.row || (candidate.row == origin.row && candidate.first_col > origin.col);
                same = candidate.row == origin.row && candidate.first_col == origin.col;
                primary = backwards ? (!after && (!same || !origin.exclusive)) :
                    (after || (same && !origin.exclusive));
                if (primary) {
                    preferred = candidate;
                    if (!backwards) { *out_match = preferred; return CLEARTTY_OK; }
                } else if (backwards || !wrapped.found) {
                    wrapped = candidate;
                    wrapped.wrapped = true;
                }
                matched = prefix[matched - 1u]; /* Include overlapping occurrences. */
            }
        }
    }
    *out_match = preferred.found ? preferred : wrapped;
    return CLEARTTY_OK;
}
