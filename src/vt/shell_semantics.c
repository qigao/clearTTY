#include "screen_internal.h"
#include <string.h>

static bool state_valid(cleartty_shell_state state) {
    return state.phase >= CLEARTTY_SHELL_NONE && state.phase <= CLEARTTY_SHELL_OUTPUT &&
        (state.exit_known || state.exit_status == 0);
}

bool screen_semantic_valid(const cleartty_screen *screen) {
    if (screen == NULL || screen->cells == NULL || screen->rows == 0u ||
        screen->rows > CLEARTTY_MAX_SCREEN_ROWS || screen->cols == 0u || screen->cols > CLEARTTY_MAX_SCREEN_COLS ||
        screen->semantic_marks == NULL || screen->other_semantic_marks == NULL ||
        screen->history_count > screen->history_capacity || screen->history_capacity > CLEARTTY_HISTORY_MAX_ROWS ||
        screen->view_offset > (screen->alternate_active ? 0u : screen->history_count) ||
        (screen->history_capacity != 0u && (screen->history_semantic_marks == NULL ||
            screen->history_start >= screen->history_capacity)) ||
        !state_valid(screen->shell_state[0]) || !state_valid(screen->shell_state[1])) return false;
    const size_t live = (size_t)screen->rows*(screen->cols+1u);
    for (size_t i = 0u; i < live; ++i)
        if (((screen->semantic_marks[i]|screen->other_semantic_marks[i]) & ~CLEARTTY_SEMANTIC_MASK) != 0u) return false;
    for (uint32_t row = 0u; row < screen->history_count; ++row) {
        const uint8_t *marks = screen->history_semantic_marks+
            (size_t)((screen->history_start+row)%screen->history_capacity)*(screen->cols+1u);
        for (uint32_t col = 0u; col <= screen->cols; ++col)
            if ((marks[col] & ~CLEARTTY_SEMANTIC_MASK) != 0u) return false;
    }
    return true;
}

const uint8_t *screen_semantic_row(const cleartty_screen *screen, uint32_t logical_row) {
    if (!screen->alternate_active && logical_row < screen->history_count)
        return screen->history_semantic_marks+
            (size_t)((screen->history_start+logical_row)%screen->history_capacity)*(screen->cols+1u);
    return screen->semantic_marks+(size_t)(logical_row-(screen->alternate_active ? 0u : screen->history_count))*(screen->cols+1u);
}

void screen_semantic_erase(cleartty_screen *screen, size_t first, size_t count, bool all) {
    if (count == 0u) return;
    size_t last = first+count-1u;
    for (size_t row = first/screen->cols; row <= last/screen->cols; ++row) {
        uint32_t begin = row == first/screen->cols ? (uint32_t)(first%screen->cols) : 0u;
        uint32_t end = row == last/screen->cols ? (uint32_t)(last%screen->cols)+1u : screen->cols;
        uint8_t *marks = screen->semantic_marks+row*(screen->cols+1u);
        /* Only the first boundary precedes this erasure; later rows are inside it. */
        if (!all && row == first/screen->cols) ++begin;
        if (begin <= end) memset(marks+begin,0,end-begin+1u);
    }
}

cleartty_status screen_semantic_osc(cleartty_screen *screen, vstr payload) {
    if (screen == NULL || screen->cells == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (payload.data == NULL || payload.len == 0u) return CLEARTTY_INVALID_DATA;
    uint8_t mark;
    cleartty_shell_phase phase;
    switch (payload.data[0]) {
    case 'A': mark = CLEARTTY_SEMANTIC_PROMPT; phase = CLEARTTY_SHELL_PROMPT; break;
    case 'B': mark = CLEARTTY_SEMANTIC_INPUT; phase = CLEARTTY_SHELL_INPUT; break;
    case 'C': mark = CLEARTTY_SEMANTIC_OUTPUT; phase = CLEARTTY_SHELL_OUTPUT; break;
    case 'D': mark = CLEARTTY_SEMANTIC_END; phase = CLEARTTY_SHELL_NONE; break;
    default: return CLEARTTY_INVALID_DATA;
    }
    int64_t exit_status = 0;
    bool known = payload.len != 1u;
    if (known) {
        if (mark != CLEARTTY_SEMANTIC_END || payload.len < 3u || payload.data[1] != ';') return CLEARTTY_INVALID_DATA;
        size_t offset = 2u;
        bool negative = payload.data[offset] == '-';
        if (negative) ++offset;
        if (offset == payload.len) return CLEARTTY_INVALID_DATA;
        uint64_t value = 0u, limit = (uint64_t)INT64_MAX+(negative ? 1u : 0u);
        for (; offset < payload.len; ++offset) {
            unsigned digit = (unsigned char)payload.data[offset]-(unsigned)'0';
            if (digit > 9u || value > (limit-digit)/10u) return CLEARTTY_INVALID_DATA;
            value = value*10u+digit;
        }
        exit_status = negative ? (value == (uint64_t)INT64_MAX+1u ? INT64_MIN : -(int64_t)value) : (int64_t)value;
    }
    if (screen->semantic_marks == NULL || screen->cursor_row >= screen->rows || screen->cursor_col > screen->cols ||
        !state_valid(screen->shell_state[screen->alternate_active ? 1u : 0u])) return CLEARTTY_INVALID_STATE;
    size_t position = (size_t)screen->cursor_row*(screen->cols+1u)+screen->cursor_col;
    if (mark == CLEARTTY_SEMANTIC_PROMPT) {
        /* A shared D/A boundary closes the preceding output before a new prompt. */
        uint8_t end = screen->semantic_marks[position] & CLEARTTY_SEMANTIC_END;
        memset(screen->semantic_marks+position,0,(size_t)screen->rows*(screen->cols+1u)-position);
        screen->semantic_marks[position] = end;
    }
    screen->semantic_marks[position] |= mark;
    cleartty_shell_state *state = &screen->shell_state[screen->alternate_active ? 1u : 0u];
    state->phase = phase;
    if (mark == CLEARTTY_SEMANTIC_END) { state->exit_known = known; state->exit_status = exit_status; }
    screen->grapheme_pending = false;
    return CLEARTTY_OK;
}

static cleartty_status query_valid(const cleartty_screen *screen, cleartty_search_origin origin, const void *out) {
    if (screen == NULL || screen->cells == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!screen_semantic_valid(screen)) return CLEARTTY_INVALID_STATE;
    if (origin.row >= screen->rows+(screen->alternate_active ? 0u : screen->history_count) ||
        origin.col > screen->cols) return CLEARTTY_INVALID_ARGUMENT;
    return CLEARTTY_OK;
}
static int position_compare(uint32_t row, uint32_t col, cleartty_search_origin origin) {
    if (row != origin.row) return row < origin.row ? -1 : 1;
    return col < origin.col ? -1 : col == origin.col ? 0 : 1;
}

cleartty_status cleartty_screen_prompt(const cleartty_screen *screen, cleartty_search_origin origin,
                            bool backwards, cleartty_semantic_position *out) {
    cleartty_status status = query_valid(screen,origin,out);
    if (status != CLEARTTY_OK) return status;
    cleartty_semantic_position found = {0};
    uint32_t total = screen->rows+(screen->alternate_active ? 0u : screen->history_count);
    for (uint32_t row = 0u; row < total; ++row) {
        const uint8_t *marks = screen_semantic_row(screen,row);
        for (uint32_t col = 0u; col <= screen->cols; ++col) {
            if ((marks[col] & CLEARTTY_SEMANTIC_PROMPT) == 0u) continue;
            int comparison = position_compare(row,col,origin);
            if (backwards ? comparison < 0 : comparison > 0) {
                found = (cleartty_semantic_position){row,col,true};
                if (!backwards) { *out = found; return CLEARTTY_OK; }
            }
        }
    }
    *out = found; return CLEARTTY_OK;
}

static cleartty_status output_selection(const cleartty_screen *screen, cleartty_semantic_position start,
                                   uint32_t end_row, uint32_t end_col, cleartty_selection *out) {
    if (end_row < start.row || (end_row == start.row && end_col <= start.col)) return CLEARTTY_OK;
    /* A right-edge boundary has the same text start as the next logical row. */
    if (start.col == screen->cols) { ++start.row; start.col = 0u; }
    if (end_col == 0u) { --end_row; end_col = screen->cols; }
    if (end_row < start.row) return CLEARTTY_OK;
    cleartty_selection result = {start.row,start.col,end_row,end_col-1u,true,false};
    const cleartty_cell *first = cleartty_screen_logical_cell(screen,result.first_row,result.first_col);
    const cleartty_cell *last = cleartty_screen_logical_cell(screen,result.last_row,result.last_col);
    if (first == NULL || last == NULL) return CLEARTTY_INVALID_STATE;
    if (cleartty_cell_is_continuation(first)) {
        if (result.first_col == 0u) return CLEARTTY_INVALID_STATE;
        --result.first_col;
    }
    if (last->width == 2u) {
        if (result.last_col+1u >= screen->cols) return CLEARTTY_INVALID_STATE;
        ++result.last_col;
    }
    *out = result; return CLEARTTY_OK;
}

cleartty_status cleartty_screen_command_output(const cleartty_screen *screen, cleartty_search_origin origin,
                                    bool backwards, cleartty_selection *out) {
    cleartty_status status = query_valid(screen,origin,out);
    if (status != CLEARTTY_OK) return status;
    cleartty_selection result = {0};
    cleartty_semantic_position start = {0};
    bool eligible = false;
    uint32_t total = screen->rows+(screen->alternate_active ? 0u : screen->history_count);
    for (uint32_t row = 0u; row < total; ++row) {
        const uint8_t *marks = screen_semantic_row(screen,row);
        for (uint32_t col = 0u; col <= screen->cols; ++col) {
            uint8_t events = marks[col];
            if (events == 0u) continue;
            if (start.found && eligible) {
                cleartty_selection candidate = {0};
                status = output_selection(screen,start,row,col,&candidate);
                if (status != CLEARTTY_OK) return status;
                if (candidate.active) { result = candidate; if (!backwards) { *out = result; return CLEARTTY_OK; } }
            }
            start.found = false;
            if ((events & CLEARTTY_SEMANTIC_OUTPUT) != 0u) {
                start = (cleartty_semantic_position){row,col,true};
                int comparison = position_compare(row,col,origin);
                eligible = backwards ? comparison < 0 || (!origin.exclusive && comparison == 0) :
                    comparison > 0 || (!origin.exclusive && comparison == 0);
            }
        }
    }
    if (start.found && eligible && screen->shell_state[screen->alternate_active ? 1u : 0u].phase == CLEARTTY_SHELL_OUTPUT) {
        cleartty_selection candidate = {0};
        status = output_selection(screen,start,(screen->alternate_active ? 0u : screen->history_count)+screen->cursor_row,
            screen->cursor_col,&candidate);
        if (status != CLEARTTY_OK) return status;
        if (candidate.active) result = candidate;
    }
    *out = result; return CLEARTTY_OK;
}
