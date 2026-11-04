#include "screen_internal.h"
#include <string.h>

static bool state_valid(gty_shell_state state) {
    return state.phase >= GTY_SHELL_NONE && state.phase <= GTY_SHELL_OUTPUT &&
        (state.exit_known || state.exit_status == 0);
}

bool gty_screen_semantic_valid(const gty_screen *screen) {
    if (screen == NULL || screen->cells == NULL || screen->rows == 0u ||
        screen->rows > GTY_MAX_SCREEN_ROWS || screen->cols == 0u || screen->cols > GTY_MAX_SCREEN_COLS ||
        screen->semantic_marks == NULL || screen->other_semantic_marks == NULL ||
        screen->history_count > screen->history_capacity || screen->history_capacity > GTY_HISTORY_MAX_ROWS ||
        screen->view_offset > (screen->alternate_active ? 0u : screen->history_count) ||
        (screen->history_capacity != 0u && (screen->history_semantic_marks == NULL ||
            screen->history_start >= screen->history_capacity)) ||
        !state_valid(screen->shell_state[0]) || !state_valid(screen->shell_state[1])) return false;
    const size_t live = (size_t)screen->rows*(screen->cols+1u);
    for (size_t i = 0u; i < live; ++i)
        if (((screen->semantic_marks[i]|screen->other_semantic_marks[i]) & ~GTY_SEMANTIC_MASK) != 0u) return false;
    for (uint32_t row = 0u; row < screen->history_count; ++row) {
        const uint8_t *marks = screen->history_semantic_marks+
            (size_t)((screen->history_start+row)%screen->history_capacity)*(screen->cols+1u);
        for (uint32_t col = 0u; col <= screen->cols; ++col)
            if ((marks[col] & ~GTY_SEMANTIC_MASK) != 0u) return false;
    }
    return true;
}

const uint8_t *gty_screen_semantic_row(const gty_screen *screen, uint32_t logical_row) {
    if (!screen->alternate_active && logical_row < screen->history_count)
        return screen->history_semantic_marks+
            (size_t)((screen->history_start+logical_row)%screen->history_capacity)*(screen->cols+1u);
    return screen->semantic_marks+(size_t)(logical_row-(screen->alternate_active ? 0u : screen->history_count))*(screen->cols+1u);
}

void gty_screen_semantic_erase(gty_screen *screen, size_t first, size_t count, bool all) {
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

gty_status gty_screen_semantic_osc(gty_screen *screen, vstr payload) {
    if (screen == NULL || screen->cells == NULL) return GTY_INVALID_ARGUMENT;
    if (payload.data == NULL || payload.len == 0u) return GTY_INVALID_DATA;
    uint8_t mark;
    gty_shell_phase phase;
    switch (payload.data[0]) {
    case 'A': mark = GTY_SEMANTIC_PROMPT; phase = GTY_SHELL_PROMPT; break;
    case 'B': mark = GTY_SEMANTIC_INPUT; phase = GTY_SHELL_INPUT; break;
    case 'C': mark = GTY_SEMANTIC_OUTPUT; phase = GTY_SHELL_OUTPUT; break;
    case 'D': mark = GTY_SEMANTIC_END; phase = GTY_SHELL_NONE; break;
    default: return GTY_INVALID_DATA;
    }
    int64_t exit_status = 0;
    bool known = payload.len != 1u;
    if (known) {
        if (mark != GTY_SEMANTIC_END || payload.len < 3u || payload.data[1] != ';') return GTY_INVALID_DATA;
        size_t offset = 2u;
        bool negative = payload.data[offset] == '-';
        if (negative) ++offset;
        if (offset == payload.len) return GTY_INVALID_DATA;
        uint64_t value = 0u, limit = (uint64_t)INT64_MAX+(negative ? 1u : 0u);
        for (; offset < payload.len; ++offset) {
            unsigned digit = (unsigned char)payload.data[offset]-(unsigned)'0';
            if (digit > 9u || value > (limit-digit)/10u) return GTY_INVALID_DATA;
            value = value*10u+digit;
        }
        exit_status = negative ? (value == (uint64_t)INT64_MAX+1u ? INT64_MIN : -(int64_t)value) : (int64_t)value;
    }
    if (screen->semantic_marks == NULL || screen->cursor_row >= screen->rows || screen->cursor_col > screen->cols ||
        !state_valid(screen->shell_state[screen->alternate_active ? 1u : 0u])) return GTY_INVALID_STATE;
    size_t position = (size_t)screen->cursor_row*(screen->cols+1u)+screen->cursor_col;
    if (mark == GTY_SEMANTIC_PROMPT) {
        /* A shared D/A boundary closes the preceding output before a new prompt. */
        uint8_t end = screen->semantic_marks[position] & GTY_SEMANTIC_END;
        memset(screen->semantic_marks+position,0,(size_t)screen->rows*(screen->cols+1u)-position);
        screen->semantic_marks[position] = end;
    }
    screen->semantic_marks[position] |= mark;
    gty_shell_state *state = &screen->shell_state[screen->alternate_active ? 1u : 0u];
    state->phase = phase;
    if (mark == GTY_SEMANTIC_END) { state->exit_known = known; state->exit_status = exit_status; }
    screen->grapheme_pending = false;
    return GTY_OK;
}

static gty_status query_valid(const gty_screen *screen, gty_search_origin origin, const void *out) {
    if (screen == NULL || screen->cells == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_screen_semantic_valid(screen)) return GTY_INVALID_STATE;
    if (origin.row >= screen->rows+(screen->alternate_active ? 0u : screen->history_count) ||
        origin.col > screen->cols) return GTY_INVALID_ARGUMENT;
    return GTY_OK;
}
static int position_compare(uint32_t row, uint32_t col, gty_search_origin origin) {
    if (row != origin.row) return row < origin.row ? -1 : 1;
    return col < origin.col ? -1 : col == origin.col ? 0 : 1;
}

gty_status gty_screen_prompt(const gty_screen *screen, gty_search_origin origin,
                            bool backwards, gty_semantic_position *out) {
    gty_status status = query_valid(screen,origin,out);
    if (status != GTY_OK) return status;
    gty_semantic_position found = {0};
    uint32_t total = screen->rows+(screen->alternate_active ? 0u : screen->history_count);
    for (uint32_t row = 0u; row < total; ++row) {
        const uint8_t *marks = gty_screen_semantic_row(screen,row);
        for (uint32_t col = 0u; col <= screen->cols; ++col) {
            if ((marks[col] & GTY_SEMANTIC_PROMPT) == 0u) continue;
            int comparison = position_compare(row,col,origin);
            if (backwards ? comparison < 0 : comparison > 0) {
                found = (gty_semantic_position){row,col,true};
                if (!backwards) { *out = found; return GTY_OK; }
            }
        }
    }
    *out = found; return GTY_OK;
}

static gty_status output_selection(const gty_screen *screen, gty_semantic_position start,
                                   uint32_t end_row, uint32_t end_col, gty_selection *out) {
    if (end_row < start.row || (end_row == start.row && end_col <= start.col)) return GTY_OK;
    /* A right-edge boundary has the same text start as the next logical row. */
    if (start.col == screen->cols) { ++start.row; start.col = 0u; }
    if (end_col == 0u) { --end_row; end_col = screen->cols; }
    if (end_row < start.row) return GTY_OK;
    gty_selection result = {start.row,start.col,end_row,end_col-1u,true,false};
    const gty_cell *first = gty_screen_logical_cell(screen,result.first_row,result.first_col);
    const gty_cell *last = gty_screen_logical_cell(screen,result.last_row,result.last_col);
    if (first == NULL || last == NULL) return GTY_INVALID_STATE;
    if (gty_cell_is_continuation(first)) {
        if (result.first_col == 0u) return GTY_INVALID_STATE;
        --result.first_col;
    }
    if (last->width == 2u) {
        if (result.last_col+1u >= screen->cols) return GTY_INVALID_STATE;
        ++result.last_col;
    }
    *out = result; return GTY_OK;
}

gty_status gty_screen_command_output(const gty_screen *screen, gty_search_origin origin,
                                    bool backwards, gty_selection *out) {
    gty_status status = query_valid(screen,origin,out);
    if (status != GTY_OK) return status;
    gty_selection result = {0};
    gty_semantic_position start = {0};
    bool eligible = false;
    uint32_t total = screen->rows+(screen->alternate_active ? 0u : screen->history_count);
    for (uint32_t row = 0u; row < total; ++row) {
        const uint8_t *marks = gty_screen_semantic_row(screen,row);
        for (uint32_t col = 0u; col <= screen->cols; ++col) {
            uint8_t events = marks[col];
            if (events == 0u) continue;
            if (start.found && eligible) {
                gty_selection candidate = {0};
                status = output_selection(screen,start,row,col,&candidate);
                if (status != GTY_OK) return status;
                if (candidate.active) { result = candidate; if (!backwards) { *out = result; return GTY_OK; } }
            }
            start.found = false;
            if ((events & GTY_SEMANTIC_OUTPUT) != 0u) {
                start = (gty_semantic_position){row,col,true};
                int comparison = position_compare(row,col,origin);
                eligible = backwards ? comparison < 0 || (!origin.exclusive && comparison == 0) :
                    comparison > 0 || (!origin.exclusive && comparison == 0);
            }
        }
    }
    if (start.found && eligible && screen->shell_state[screen->alternate_active ? 1u : 0u].phase == GTY_SHELL_OUTPUT) {
        gty_selection candidate = {0};
        status = output_selection(screen,start,(screen->alternate_active ? 0u : screen->history_count)+screen->cursor_row,
            screen->cursor_col,&candidate);
        if (status != GTY_OK) return status;
        if (candidate.active) result = candidate;
    }
    *out = result; return GTY_OK;
}
