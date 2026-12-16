#include "screen_internal.h"
#include <cleartty/text_navigation.h>
#include "image_internal.h"
#include "hyperlink_internal.h"
#include "grapheme_internal.h"
#include "../common/allocation_internal.h"
#include "../common/checked.h"

#include <stdlib.h>
#include <string.h>

static cleartty_cell blank_cell(const cleartty_screen *screen) {
    cleartty_cell cell = screen->current;
    /* current carries a canonical blank, including an owned underline color. */
    cell.width = 1u;
    cell.flags &= (uint8_t)~CLEARTTY_CELL_CONTINUATION;
    cell.attrs &= CLEARTTY_ATTR_CELL_MASK;
    return cell;
}

static void set_wrap(cleartty_screen *screen, uint32_t row, uint32_t wrap_at);

cleartty_status cleartty_screen_set_synchronized_output(cleartty_screen *screen, bool enabled) {
    if (screen == NULL || screen->cells == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (enabled) {
        if (screen->_sync_until_ms != 0u) return CLEARTTY_OK;
        if (screen->clock_ms > UINT64_MAX-CLEARTTY_SYNCHRONIZED_OUTPUT_TIMEOUT_MS) return CLEARTTY_CAPACITY_EXCEEDED;
        screen->_sync_until_ms = screen->clock_ms+CLEARTTY_SYNCHRONIZED_OUTPUT_TIMEOUT_MS;
    } else if (screen->_sync_until_ms != 0u) {
        screen->_sync_until_ms = 0u;
        cleartty_screen_mark_all_dirty(screen);
    }
    return CLEARTTY_OK;
}

cleartty_status cleartty_screen_advance_time(cleartty_screen *screen, uint64_t now_ms, uint32_t *out_delay) {
    if (screen == NULL || screen->cells == NULL || out_delay == NULL || now_ms < screen->clock_ms)
        return CLEARTTY_INVALID_ARGUMENT;
    uint32_t delay;
    cleartty_status status = images_advance(screen,now_ms,&delay);
    if (status != CLEARTTY_OK) return status;
    screen->clock_ms = now_ms;
    if (screen->_sync_until_ms != 0u) {
        if (now_ms >= screen->_sync_until_ms) {
            screen->_sync_until_ms = 0u; cleartty_screen_mark_all_dirty(screen);
        } else {
            uint32_t remaining = (uint32_t)(screen->_sync_until_ms-now_ms);
            if (remaining < delay) delay = remaining;
        }
    }
    *out_delay = delay; return CLEARTTY_OK;
}

static void break_wrap(cleartty_screen *screen, uint32_t first, uint32_t last) {
    uint32_t row;
    if (first != 0u) set_wrap(screen, first - 1u, 0u);
    else if (!screen->alternate_active && screen->history_count != 0u) {
        uint32_t slot = (screen->history_start + screen->history_count - 1u) % screen->history_capacity;
        if (screen->history_row_states[slot].wrap_at != 0u) {
            screen->history_row_states[slot].wrap_at = 0u;
            screen->history_row_tokens[slot] = screen_issue_row_token(screen);
            cleartty_screen_mark_all_dirty(screen);
        }
    }
    for (row = first; row <= last; ++row) screen->row_states[row].wrap_at = 0u;
}

static void mark_row(cleartty_screen *screen, uint32_t row) {
    if (screen->view_offset != 0u) { cleartty_screen_mark_all_dirty(screen); return; }
    screen->dirty_words[row / 64u] |= UINT64_C(1) << (row % 64u);
    ++screen->generation;
}

uint64_t screen_issue_row_token(cleartty_screen *screen) {
    uint64_t token = screen->next_row_token;
    if (token != 0u)
        screen->next_row_token = token == UINT64_MAX ? 0u : token + 1u;
    return token;
}

/* Soft/hard connection changes alter logical copy/search even when cells stay
 * identical. Retained selections must observe that row-version change. */
static void set_wrap(cleartty_screen *screen, uint32_t row, uint32_t wrap_at) {
    if (screen->row_states[row].wrap_at == wrap_at) return;
    screen->row_states[row].wrap_at = wrap_at;
    screen->row_tokens[row] = screen_issue_row_token(screen);
    mark_row(screen, row);
}

static void clear_cells(cleartty_screen *screen, size_t first, size_t count) {
    const cleartty_cell blank = blank_cell(screen);
    size_t index;
    /* Replacing either half removes the whole old wide glyph. */
    if (count == 0u) return;
    if (cleartty_cell_is_continuation(&screen->cells[first]) && first % screen->cols != 0u) {
        --first; ++count;
    }
    if (screen->cells[first + count - 1u].width == 2u &&
        (first + count) % screen->cols != 0u) ++count;
    for (index = first / screen->cols; index <= (first + count - 1u) / screen->cols; ++index) {
        uint32_t begin = index == first / screen->cols ? (uint32_t)(first % screen->cols) : 0u;
        uint32_t end = index == (first + count - 1u) / screen->cols ?
            (uint32_t)((first + count - 1u) % screen->cols) + 1u : screen->cols;
        cleartty_row_state *state = &screen->row_states[index];
        if (end >= state->used && begin < state->used) state->used = begin;
        screen->row_tokens[index] = screen_issue_row_token(screen);
    }
    for (index = 0u; index < count; ++index)
        screen->cells[first + index] = blank;
}

cleartty_status cleartty_screen_init(stl_allocator allocator, cleartty_screen *screen, uint32_t rows, uint32_t cols) {
    return cleartty_screen_init_with_history(allocator, screen, rows, cols, 0u);
}

cleartty_status cleartty_screen_init_with_history(stl_allocator allocator, cleartty_screen *screen, uint32_t rows, uint32_t cols,
                                        uint32_t history_rows) {
    size_t cell_count;
    size_t history_count, history_bytes;
    if (screen == NULL || !allocator_valid(allocator) || rows == 0u || cols == 0u ||
        rows > CLEARTTY_MAX_SCREEN_ROWS || cols > CLEARTTY_MAX_SCREEN_COLS ||
        !size_mul((size_t)rows, (size_t)cols, &cell_count))
        return CLEARTTY_INVALID_ARGUMENT;
    if (history_rows > CLEARTTY_HISTORY_MAX_ROWS ||
        !size_mul((size_t)history_rows, (size_t)cols, &history_count) ||
        !size_mul(history_count, sizeof(cleartty_cell), &history_bytes) ||
        history_bytes > CLEARTTY_HISTORY_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    *screen = (cleartty_screen){0};
    screen->_allocator = allocator;
    screen->dirty_word_count = ((size_t)rows + 63u) / 64u;
    void *arrays[13] = {0};
    const size_t counts[13] = {cell_count, cell_count, screen->dirty_word_count,
        rows, rows, rows, rows, history_count, history_rows, history_rows,
        (size_t)rows*(cols+1u), (size_t)rows*(cols+1u), (size_t)history_rows*(cols+1u)};
    const size_t sizes[13] = {sizeof(cleartty_cell), sizeof(cleartty_cell), sizeof(uint64_t),
        sizeof(uint64_t), sizeof(uint64_t), sizeof(cleartty_row_state), sizeof(cleartty_row_state),
        sizeof(cleartty_cell), sizeof(uint64_t), sizeof(cleartty_row_state), 1u, 1u, 1u};
    cleartty_status status = CLEARTTY_OK;
    for (size_t i = 0u; i < 13u && status == CLEARTTY_OK; ++i)
        if (counts[i] != 0u) status = array_allocate(allocator, counts[i], sizes[i], &arrays[i], &screen->_array_bytes[i]);
    screen->cells = arrays[0]; screen->other_cells = arrays[1]; screen->dirty_words = arrays[2];
    screen->row_tokens = arrays[3]; screen->other_row_tokens = arrays[4];
    screen->row_states = arrays[5]; screen->other_row_states = arrays[6];
    screen->history_cells = arrays[7]; screen->history_row_tokens = arrays[8]; screen->history_row_states = arrays[9];
    screen->semantic_marks = arrays[10]; screen->other_semantic_marks = arrays[11];
    screen->history_semantic_marks = arrays[12];
    if (status == CLEARTTY_OK) status = cleartty_grapheme_store_create(allocator, &screen->graphemes);
    if (status != CLEARTTY_OK) {
        cleartty_screen_destroy(screen); return status;
    }
    screen->rows = rows;
    screen->cols = cols;
    screen->history_capacity = history_rows;
    screen->next_row_token = 1u;
    screen->initial_cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE;
    screen->colors = cleartty_terminal_colors_defaults();
    cleartty_screen_reset(screen);
    return CLEARTTY_OK;
}

void cleartty_screen_destroy(cleartty_screen *screen) {
    if (screen == NULL) return;
    images_destroy(screen->images);
    hyperlinks_destroy(screen->hyperlinks);
    cleartty_grapheme_store_destroy(screen->graphemes);
    void *arrays[13] = {screen->cells, screen->other_cells, screen->dirty_words,
        screen->row_tokens, screen->other_row_tokens, screen->row_states, screen->other_row_states,
        screen->history_cells, screen->history_row_tokens, screen->history_row_states,
        screen->semantic_marks, screen->other_semantic_marks, screen->history_semantic_marks};
    for (size_t i = 0u; i < 13u; ++i) if (arrays[i] != NULL)
        screen->_allocator.deallocate(screen->_allocator.context, arrays[i], screen->_array_bytes[i]);
    *screen = (cleartty_screen){0};
}

void cleartty_screen_soft_reset(cleartty_screen *screen) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL || screen->cells == NULL) return;
    (void)cleartty_screen_set_synchronized_output(screen,false);
    screen->active_hyperlink = 0u;
    screen->origin_mode = screen->insert_mode = false;
    screen->auto_wrap = true;
    screen->input_modes.application_cursor = false;
    screen->input_modes.application_keypad = false;
    screen->charsets = (cleartty_charset_state){{0}, 0u, CLEARTTY_CHARSET_NO_SINGLE_SHIFT};
    screen->scroll_top = 0u;
    screen->scroll_bottom = screen->rows - 1u;
    screen->cursor_visible = true;
    screen->cursor_style = screen->initial_cursor_style;
    if (screen->cursor_col == screen->cols) --screen->cursor_col;
    screen->current = (cleartty_cell){
        (uint32_t)' ', 0u, 0u, 0u, 1u, CLEARTTY_CELL_FG_DEFAULT|CLEARTTY_CELL_BG_DEFAULT
    };
    screen->color_metadata = (cleartty_grapheme_metadata){CLEARTTY_COLOR_DEFAULT, 0u, CLEARTTY_COLOR_DIRECT, 0u};
    screen->saved_cursor[screen->alternate_active ? 1u : 0u] =
        (cleartty_saved_cursor){0u, 0u, screen->current, false, true, screen->charsets, screen->color_metadata};
}

void screen_archive_row(const cleartty_screen *screen, const cleartty_cell *cells,
                        uint32_t count, bool continued) {
    cleartty_history_sink sink = screen->history_sink;
    if (!sink.append) return;
    char buffer[1024];
    size_t size = 0;
    for (uint32_t col = 0; col < count; ++col) {
        const cleartty_cell *cell = &cells[col];
        if (cleartty_cell_is_continuation(cell)) continue;
        cleartty_grapheme_view text;
        if (cleartty_grapheme_decode(screen->graphemes, &cell->codepoint, &text) != CLEARTTY_OK) continue;
        for (size_t i = 0; i < text.length; ++i) {
            uint32_t scalar = text.scalars[i];
            if (scalar < 32u || (scalar >= 127u && scalar <= 159u)) scalar = ' ';
            if (size + 4u >= sizeof(buffer)) {
                sink.append(sink.context, buffer, size);
                size = 0;
            }
            size += grapheme_utf8(scalar, buffer + size);
        }
    }
    if (!continued) buffer[size++] = '\n';
    if (size) sink.append(sink.context, buffer, size);
}

static void archive_history(const cleartty_screen *screen) {
    if (!screen->history_sink.append) return;
    for (uint32_t i = 0; i < screen->history_count; ++i) {
        uint32_t slot = (screen->history_start + i) % screen->history_capacity;
        const cleartty_row_state state = screen->history_row_states[slot];
        screen_archive_row(screen, screen->history_cells + (size_t)slot * screen->cols,
            state.wrap_at ? state.wrap_at : state.used, state.wrap_at != 0u);
    }
}

void cleartty_screen_archive_tail(const cleartty_screen *screen) {
    if (!screen->history_sink.append) return;
    archive_history(screen);
    const cleartty_row_state *states = screen->alternate_active ? screen->other_row_states : screen->row_states;
    const cleartty_cell *cells = screen->alternate_active ? screen->other_cells : screen->cells;
    uint32_t end = screen->rows;
    while (end && !states[end-1].used && !states[end-1].wrap_at) --end;
    for (uint32_t i = 0; i < end; ++i)
        screen_archive_row(screen, cells + (size_t)i * screen->cols,
            states[i].wrap_at ? states[i].wrap_at : states[i].used, states[i].wrap_at && i+1u < end);
}

void cleartty_screen_reset(cleartty_screen *screen) {
    size_t count, index;
    if (screen == NULL || screen->cells == NULL) return;
    cleartty_screen_archive_tail(screen);
    screen->shell_directory = (cleartty_shell_directory){0};
    screen->progress = (cleartty_progress){0};
    screen->dynamic_colors = cleartty_dynamic_colors_initial(&screen->colors);
    images_clear(screen, true);
    screen->grapheme_pending = false;
    cleartty_grapheme_store_clear(screen->graphemes);
    hyperlinks_destroy(screen->hyperlinks);
    screen->hyperlinks = NULL; screen->hyperlink_rejections = 0u;
    if (screen->alternate_active) {
        cleartty_cell *swap = screen->cells;
        uint64_t *tokens = screen->row_tokens;
        cleartty_row_state *states = screen->row_states;
        screen->cells = screen->other_cells;
        screen->other_cells = swap;
        screen->row_tokens = screen->other_row_tokens;
        screen->other_row_tokens = tokens;
        screen->row_states = screen->other_row_states;
        screen->other_row_states = states;
        uint8_t *marks = screen->semantic_marks;
        screen->semantic_marks = screen->other_semantic_marks;
        screen->other_semantic_marks = marks;
    }
    screen->alternate_active = false;
    screen->input_modes = (cleartty_vt_input_modes){0};
    memset(screen->_keyboard,0,sizeof(screen->_keyboard));
    memset(screen->shell_state,0,sizeof(screen->shell_state));
    memset(screen->semantic_marks,0,(size_t)screen->rows*(screen->cols+1u));
    memset(screen->other_semantic_marks,0,(size_t)screen->rows*(screen->cols+1u));
    if (screen->history_capacity != 0u)
        memset(screen->history_semantic_marks,0,(size_t)screen->history_capacity*(screen->cols+1u));
    cleartty_screen_soft_reset(screen);
    screen->cursor_row = 0u;
    screen->cursor_col = 0u;
    screen->history_count = screen->history_start = screen->view_offset = 0u;
    screen->_browse.point = (cleartty_text_point){0}; screen->_browse.preferred_col = 0u;
    memset(screen->tab_stops, 0, sizeof(screen->tab_stops));
    for (index = 8u; index < CLEARTTY_MAX_SCREEN_COLS; index += 8u)
        screen->tab_stops[index / 64u] |= UINT64_C(1) << (index % 64u);
    count = (size_t)screen->rows * (size_t)screen->cols;
    memset(screen->row_states, 0, (size_t)screen->rows * sizeof(cleartty_row_state));
    memset(screen->other_row_states, 0, (size_t)screen->rows * sizeof(cleartty_row_state));
    clear_cells(screen, 0u, count);
    for (index = 0u; index < count; ++index) screen->other_cells[index] = blank_cell(screen);
    for (index = 0u; index < screen->rows; ++index)
        screen->other_row_tokens[index] = screen_issue_row_token(screen);
    screen->saved_cursor[0] = screen->saved_cursor[1] =
        (cleartty_saved_cursor){0u, 0u, screen->current, false, true, screen->charsets, screen->color_metadata};
    cleartty_screen_mark_all_dirty(screen);
}

const cleartty_cell *cleartty_screen_cell(const cleartty_screen *screen, uint32_t row, uint32_t col) {
    if (screen == NULL || row >= screen->rows || col >= screen->cols) return NULL;
    return &screen->cells[(size_t)row * screen->cols + col];
}

const cleartty_cell *cleartty_screen_logical_cell(const cleartty_screen *screen, uint32_t row, uint32_t col) {
    if (screen == NULL || screen->cells == NULL || col >= screen->cols ||
        row >= screen->rows + (screen->alternate_active ? 0u : screen->history_count)) return NULL;
    if (screen->alternate_active) return cleartty_screen_cell(screen, row, col);
    if (row < screen->history_count) {
        uint32_t slot = (screen->history_start + row) % screen->history_capacity;
        return &screen->history_cells[(size_t)slot * screen->cols + col];
    }
    return cleartty_screen_cell(screen, row - screen->history_count, col);
}

const cleartty_cell *cleartty_screen_view_cell(const cleartty_screen *screen, uint32_t row, uint32_t col) {
    if (screen == NULL || row >= screen->rows) return NULL;
    return cleartty_screen_logical_cell(screen,
        row + (screen->alternate_active ? 0u : screen->history_count - screen->view_offset), col);
}

cleartty_status screen_text_row(const cleartty_screen *screen, uint32_t row,
    const cleartty_cell **out_cells, cleartty_row_state *out_state) {
    const cleartty_row_state *state;
    if (screen == NULL || screen->cells == NULL || out_cells == NULL || out_state == NULL ||
        screen->rows == 0u || screen->cols == 0u ||
        row >= screen->rows + (screen->alternate_active ? 0u : screen->history_count)) return CLEARTTY_INVALID_ARGUMENT;
    if (screen->history_count > screen->history_capacity || screen->history_capacity > CLEARTTY_HISTORY_MAX_ROWS ||
        screen->rows > CLEARTTY_MAX_SCREEN_ROWS || screen->cols > CLEARTTY_MAX_SCREEN_COLS || screen->row_states == NULL)
        return CLEARTTY_INVALID_STATE;
    if (!screen->alternate_active && row < screen->history_count) {
        if (screen->history_cells == NULL || screen->history_row_states == NULL) return CLEARTTY_INVALID_STATE;
        state = &screen->history_row_states[(screen->history_start + row) % screen->history_capacity];
    } else state = &screen->row_states[row - (screen->alternate_active ? 0u : screen->history_count)];
    if (state->used > screen->cols || state->wrap_at > screen->cols ||
        (state->wrap_at != 0u && state->wrap_at < state->used)) return CLEARTTY_INVALID_DATA;
    *out_cells = cleartty_screen_logical_cell(screen, row, 0u);
    *out_state = *state;
    return CLEARTTY_OK;
}

uint64_t cleartty_screen_logical_row_token(const cleartty_screen *screen, uint32_t row) {
    if (screen == NULL || screen->cells == NULL || screen->row_tokens == NULL ||
        row >= screen->rows + (screen->alternate_active ? 0u : screen->history_count)) return 0u;
    if (screen->alternate_active) return screen->row_tokens[row];
    if (row < screen->history_count)
        return screen->history_row_tokens[(screen->history_start + row) % screen->history_capacity];
    return screen->row_tokens[row - screen->history_count];
}

uint64_t cleartty_screen_view_row_token(const cleartty_screen *screen, uint32_t row) {
    if (screen == NULL || row >= screen->rows) return 0u;
    return cleartty_screen_logical_row_token(screen,
        row + (screen->alternate_active ? 0u : screen->history_count - screen->view_offset));
}

bool cleartty_screen_scroll_view(cleartty_screen *screen, int64_t rows) {
    uint32_t offset;
    if (screen == NULL || screen->cells == NULL || screen->alternate_active) return false;
    offset = screen->view_offset;
    if (rows > 0) {
        uint64_t amount = (uint64_t)rows;
        uint32_t remaining = screen->history_count - offset;
        offset = amount >= remaining ? screen->history_count : offset + (uint32_t)amount;
    } else if (rows < 0) {
        uint64_t amount = (uint64_t)(-(rows + 1)) + 1u;
        offset = amount >= offset ? 0u : offset - (uint32_t)amount;
    }
    if (offset == screen->view_offset) return false;
    screen->view_offset = offset;
    cleartty_screen_mark_all_dirty(screen);
    return true;
}

void cleartty_screen_clear_history(cleartty_screen *screen) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL || screen->cells == NULL || screen->alternate_active) return;
    archive_history(screen);
    if (screen->_browse.active) {
        uint32_t row = screen->_browse.point.row;
        screen->_browse.point.row = row < screen->history_count ? 0u : row-screen->history_count;
    }
    screen->history_count = screen->history_start = screen->view_offset = 0u;
    cleartty_screen_mark_all_dirty(screen);
}

static void history_append(cleartty_screen *screen, const cleartty_cell *row, uint64_t token,
                               cleartty_row_state state, const uint8_t *marks) {
    uint32_t slot;
    if (screen->history_capacity == 0u) return;
    if (screen->history_count < screen->history_capacity) {
        slot = (screen->history_start + screen->history_count) % screen->history_capacity;
        ++screen->history_count;
    } else {
        slot = screen->history_start;
        const cleartty_row_state old = screen->history_row_states[slot];
        screen_archive_row(screen, screen->history_cells + (size_t)slot * screen->cols,
            old.wrap_at ? old.wrap_at : old.used, old.wrap_at != 0u);
        screen->history_start = (screen->history_start + 1u) % screen->history_capacity;
    }
    memcpy(screen->history_cells + (size_t)slot * screen->cols, row,
           (size_t)screen->cols * sizeof(cleartty_cell));
    screen->history_row_tokens[slot] = token;
    screen->history_row_states[slot] = state;
    memcpy(screen->history_semantic_marks+(size_t)slot*(screen->cols+1u),marks,screen->cols+1u);
    /* Pin surviving rows while browsing. At capacity the oldest row can still
     * be evicted; clamp to the new oldest instead of retaining extra storage. */
    if ((screen->view_offset != 0u || screen->_browse.active) && screen->view_offset < screen->history_count)
        ++screen->view_offset;
}

static void scroll_region(cleartty_screen *screen, uint32_t top, uint32_t bottom,
                               uint32_t rows, bool down, bool retain, bool soft) {
    uint32_t row, height = bottom - top + 1u;
    size_t row_bytes = (size_t)screen->cols * sizeof(cleartty_cell);
    cleartty_cell *first = screen->cells + (size_t)top * screen->cols;
    size_t blank_start;
    if (rows == 0u) return;
    if (rows > height) rows = height;
    uint32_t old_history = screen->alternate_active ? 0u : screen->history_count;
    bool full_retain = retain && !down && !screen->alternate_active && top == 0u && bottom+1u == screen->rows;
    images_scroll(screen, top, bottom, rows, down, retain);
    if (top != 0u) set_wrap(screen, top - 1u, 0u);
    if (!soft) set_wrap(screen, bottom, 0u);
    if (full_retain)
        for (row = 0u; row < rows; ++row)
            history_append(screen, first + (size_t)row * screen->cols, screen->row_tokens[top + row],
                screen->row_states[top + row],screen->semantic_marks+(size_t)(top+row)*(screen->cols+1u));
    if (screen->_browse.active) {
        uint32_t point = screen->_browse.point.row;
        if (full_retain) {
            uint32_t evicted = old_history+rows-screen->history_count;
            screen->_browse.point.row = point < evicted ? 0u : point-evicted;
        } else if (point >= old_history+top && point <= old_history+bottom) {
            uint32_t live = point-old_history;
            if (down) live = rows > bottom-live ? bottom : live+rows;
            else live = rows > live-top ? top : live-rows;
            screen->_browse.point.row = old_history+live;
        }
    }
    uint8_t *marks = screen->semantic_marks+(size_t)top*(screen->cols+1u);
    size_t mark_step = (size_t)rows*(screen->cols+1u), mark_bytes = (size_t)(height-rows)*(screen->cols+1u);
    if (down) memmove(marks+mark_step,marks,mark_bytes);
    else memmove(marks,marks+mark_step,mark_bytes);
    memset(marks+(down ? 0u : mark_bytes),0,mark_step);
    if (down) memmove(first + (size_t)rows * screen->cols, first, (size_t)(height - rows) * row_bytes);
    else memmove(first, first + (size_t)rows * screen->cols, (size_t)(height - rows) * row_bytes);
    if (down) memmove(screen->row_tokens + top + rows, screen->row_tokens + top,
        (size_t)(height - rows) * sizeof(uint64_t));
    else memmove(screen->row_tokens + top, screen->row_tokens + top + rows,
        (size_t)(height - rows) * sizeof(uint64_t));
    if (down) memmove(screen->row_states + top + rows, screen->row_states + top,
        (size_t)(height - rows) * sizeof(cleartty_row_state));
    else memmove(screen->row_states + top, screen->row_states + top + rows,
        (size_t)(height - rows) * sizeof(cleartty_row_state));
    blank_start = (size_t)(down ? top : bottom + 1u - rows) * screen->cols;
    clear_cells(screen, blank_start, (size_t)rows * screen->cols);
    for (row = (uint32_t)(blank_start / screen->cols); row < blank_start / screen->cols + rows; ++row)
        screen->row_states[row].wrap_at = 0u;
    if (down) set_wrap(screen, bottom, 0u);
    cleartty_screen_mark_all_dirty(screen);
}

void cleartty_screen_scroll_up(cleartty_screen *screen, uint32_t rows) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL || screen->cells == NULL || rows == 0u) return;
    scroll_region(screen, screen->scroll_top, screen->scroll_bottom, rows, false, true, false);
}

void cleartty_screen_scroll_down(cleartty_screen *screen, uint32_t rows) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL || screen->cells == NULL || rows == 0u) return;
    scroll_region(screen, screen->scroll_top, screen->scroll_bottom, rows, true, false, false);
}

void cleartty_screen_save_cursor(cleartty_screen *screen) {
    if (screen == NULL || screen->cells == NULL) return;
    screen->saved_cursor[screen->alternate_active ? 1u : 0u] = (cleartty_saved_cursor){
        screen->cursor_row, screen->cursor_col, screen->current, screen->origin_mode,
        screen->auto_wrap, screen->charsets, screen->color_metadata};
}

void cleartty_screen_restore_cursor(cleartty_screen *screen) {
    if (screen != NULL) screen->grapheme_pending = false;
    cleartty_saved_cursor saved;
    if (screen == NULL || screen->cells == NULL) return;
    saved = screen->saved_cursor[screen->alternate_active ? 1u : 0u];
    screen->current = saved.rendition;
    screen->origin_mode = saved.origin_mode;
    screen->auto_wrap = saved.auto_wrap;
    screen->charsets = saved.charsets;
    screen->color_metadata = saved.color_metadata;
    screen->cursor_row = saved.row < screen->rows ? saved.row : screen->rows - 1u;
    screen->cursor_col = saved.col <= screen->cols ? saved.col : screen->cols - 1u;
    if (screen->origin_mode) {
        if (screen->cursor_row < screen->scroll_top) screen->cursor_row = screen->scroll_top;
        if (screen->cursor_row > screen->scroll_bottom) screen->cursor_row = screen->scroll_bottom;
    }
}

void cleartty_screen_buffer_mode(cleartty_screen *screen, unsigned mode, bool enabled) {
    if (screen != NULL) screen->grapheme_pending = false;
    cleartty_cell *swap;
    uint64_t *tokens;
    cleartty_row_state *states;
    if (screen == NULL || screen->cells == NULL) return;
    if (mode == 1048u) {
        if (enabled) cleartty_screen_save_cursor(screen);
        else cleartty_screen_restore_cursor(screen);
        return;
    }
    if (mode != 47u && mode != 1047u && mode != 1049u) return;
    if (enabled == screen->alternate_active) return;
    if (mode == 1049u && enabled) cleartty_screen_save_cursor(screen);
    if (!enabled && mode == 1047u) {
        memset(screen->semantic_marks,0,(size_t)screen->rows*(screen->cols+1u));
        screen->shell_state[1] = (cleartty_shell_state){0};
        clear_cells(screen, 0u, (size_t)screen->rows * screen->cols);
        break_wrap(screen, 0u, screen->rows - 1u);
    }
    swap = screen->cells;
    screen->cells = screen->other_cells;
    screen->other_cells = swap;
    tokens = screen->row_tokens;
    screen->row_tokens = screen->other_row_tokens;
    screen->other_row_tokens = tokens;
    states = screen->row_states;
    screen->row_states = screen->other_row_states;
    screen->other_row_states = states;
    uint8_t *marks = screen->semantic_marks;
    screen->semantic_marks = screen->other_semantic_marks;
    screen->other_semantic_marks = marks;
    screen->alternate_active = enabled;
    const cleartty_keyboard_stack *keyboard = &screen->_keyboard[enabled ? 1u : 0u];
    screen->input_modes.keyboard_flags = keyboard->count == 0u ? 0u : keyboard->entries[keyboard->count-1u];
    images_cancel(screen->images);
    if (enabled && mode == 1049u) images_clear(screen, false);
    screen->view_offset = 0u;
    if (mode == 1049u) {
        if (enabled) {
            clear_cells(screen, 0u, (size_t)screen->rows * screen->cols);
            memset(screen->semantic_marks,0,(size_t)screen->rows*(screen->cols+1u));
            screen->shell_state[1] = (cleartty_shell_state){0};
        }
        else cleartty_screen_restore_cursor(screen);
    }
    if (enabled && mode == 1049u)
        for (uint32_t row = 0u; row < screen->rows; ++row) screen->row_states[row].wrap_at = 0u;
    if (screen->_browse.active) {
        uint32_t col = screen->cursor_col == screen->cols ? screen->cols-1u : screen->cursor_col;
        screen->_browse.point = (cleartty_text_point){(enabled ? 0u : screen->history_count)+screen->cursor_row,col};
        screen->_browse.preferred_col = col;
    }
    cleartty_screen_mark_all_dirty(screen);
}

void cleartty_screen_set_margins(cleartty_screen *screen, uint32_t top, uint32_t bottom) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL || bottom >= screen->rows || top > bottom ||
        (top == bottom && screen->rows != 1u)) return;
    screen->scroll_top = top;
    screen->scroll_bottom = bottom;
    screen->cursor_row = screen->origin_mode ? top : 0u;
    screen->cursor_col = 0u;
}

void cleartty_screen_set_origin(cleartty_screen *screen, bool enabled) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL) return;
    screen->origin_mode = enabled;
    screen->cursor_row = enabled ? screen->scroll_top : 0u;
    screen->cursor_col = 0u;
}

void cleartty_screen_insert_lines(cleartty_screen *screen, uint32_t count) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL || screen->cells == NULL || screen->cursor_row < screen->scroll_top ||
        screen->cursor_row > screen->scroll_bottom) return;
    scroll_region(screen, screen->cursor_row, screen->scroll_bottom, count, true, false, false);
    screen->cursor_col = 0u;
}

void cleartty_screen_delete_lines(cleartty_screen *screen, uint32_t count) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL || screen->cells == NULL || screen->cursor_row < screen->scroll_top ||
        screen->cursor_row > screen->scroll_bottom) return;
    scroll_region(screen, screen->cursor_row, screen->scroll_bottom, count, false, false, false);
    screen->cursor_col = 0u;
}

static void copy_clipped_row(cleartty_cell *destination, const cleartty_cell *source, uint32_t cols) {
    memcpy(destination, source, (size_t)cols * sizeof(cleartty_cell));
    if (destination[cols - 1u].width == 2u) {
        destination[cols - 1u].codepoint = ' ';
        destination[cols - 1u].width = 1u;
        destination[cols - 1u].flags &= (uint8_t)~CLEARTTY_CELL_CONTINUATION;
        destination[cols - 1u].attrs &= CLEARTTY_ATTR_CELL_MASK;
    }
}

cleartty_status cleartty_screen_copy_resized(const cleartty_screen *source, cleartty_screen *destination) {
    uint32_t rows, cols, row, history, first, bank;
    struct cleartty_hyperlinks *links = NULL;
    struct cleartty_image_store *images = NULL;
    cleartty_status status;
    if (source == NULL || destination == NULL || source == destination ||
        source->cells == NULL || destination->cells == NULL) return CLEARTTY_INVALID_ARGUMENT;
    bool same_size = source->rows == destination->rows && source->cols == destination->cols;
    if (!cleartty_shell_directory_valid(&source->shell_directory)) return CLEARTTY_INVALID_STATE;
    if (!cleartty_progress_valid(&source->progress)) return CLEARTTY_INVALID_STATE;
    if (!screen_semantic_valid(source)) return CLEARTTY_INVALID_STATE;
    cleartty_browse_cursor browse;
    status = cleartty_screen_browse_get(source,&browse);
    if (status != CLEARTTY_OK) return status;
    uint8_t keyboard_flags[2];
    for (size_t i = 0u; i < 2u; ++i) {
        status = cleartty_keyboard_current(&source->_keyboard[i],&keyboard_flags[i]);
        if (status != CLEARTTY_OK) return status;
    }
    if (source->input_modes.keyboard_flags != keyboard_flags[source->alternate_active ? 1u : 0u])
        return CLEARTTY_INVALID_STATE;
    status = hyperlinks_clone(destination->_allocator, source->hyperlinks, &links);
    if (status != CLEARTTY_OK) return status;
    status = images_clone(destination->_allocator, source->images, &images);
    if (status != CLEARTTY_OK) { hyperlinks_destroy(links); return status; }
    rows = source->rows < destination->rows ? source->rows : destination->rows;
    cols = source->cols < destination->cols ? source->cols : destination->cols;
    destination->colors = source->colors;
    destination->initial_cursor_style = source->initial_cursor_style;
    cleartty_screen_reset(destination);
    destination->dynamic_colors = source->dynamic_colors;
    destination->shell_directory = source->shell_directory;
    destination->progress = source->progress;
    (void)cleartty_grapheme_store_copy(destination->graphemes, source->graphemes);
    destination->hyperlinks = links;
    destination->active_hyperlink = source->active_hyperlink;
    destination->hyperlink_rejections = source->hyperlink_rejections;
    if (source->alternate_active) cleartty_screen_buffer_mode(destination, 47u, true);
    destination->current = source->current;
    destination->color_metadata = source->color_metadata;
    destination->origin_mode = source->origin_mode;
    destination->auto_wrap = source->auto_wrap;
    destination->insert_mode = source->insert_mode;
    destination->input_modes = source->input_modes;
    memcpy(destination->_keyboard,source->_keyboard,sizeof(destination->_keyboard));
    memcpy(destination->shell_state,source->shell_state,sizeof(destination->shell_state));
    destination->charsets = source->charsets;
    memcpy(destination->tab_stops, source->tab_stops, sizeof(destination->tab_stops));
    destination->cursor_row = source->cursor_row < destination->rows ?
        source->cursor_row : destination->rows - 1u;
    /* At identical dimensions, col == cols is a pending wrap, not overflow. */
    destination->cursor_col = source->cursor_col < destination->cols ||
        (same_size && source->cursor_col == destination->cols) ?
        source->cursor_col : destination->cols - 1u;
    destination->cursor_visible = source->cursor_visible;
    destination->cursor_style = source->cursor_style;
    for (row = 0u; row < rows; ++row) {
        memcpy(destination->semantic_marks+(size_t)row*(destination->cols+1u),
            source->semantic_marks+(size_t)row*(source->cols+1u),cols+1u);
        memcpy(destination->other_semantic_marks+(size_t)row*(destination->cols+1u),
            source->other_semantic_marks+(size_t)row*(source->cols+1u),cols+1u);
        copy_clipped_row(destination->cells + (size_t)row * destination->cols,
                             source->cells + (size_t)row * source->cols, cols);
        copy_clipped_row(destination->other_cells + (size_t)row * destination->cols,
                             source->other_cells + (size_t)row * source->cols, cols);
        destination->row_states[row] = source->row_states[row];
        destination->other_row_states[row] = source->other_row_states[row];
        if (destination->row_states[row].used > cols) destination->row_states[row].used = cols;
        if (destination->other_row_states[row].used > cols) destination->other_row_states[row].used = cols;
        if (source->cols != destination->cols) {
            destination->row_states[row].wrap_at = 0u;
            destination->other_row_states[row].wrap_at = 0u;
        }
    }
    if (rows < source->rows) {
        destination->row_states[rows - 1u].wrap_at = 0u;
        destination->other_row_states[rows - 1u].wrap_at = 0u;
    }
    for (bank = 0u; bank < 2u; ++bank) {
        destination->saved_cursor[bank] = source->saved_cursor[bank];
        if (destination->saved_cursor[bank].row >= destination->rows)
            destination->saved_cursor[bank].row = destination->rows - 1u;
        if (destination->saved_cursor[bank].col > destination->cols ||
            (!same_size && destination->saved_cursor[bank].col == destination->cols))
            destination->saved_cursor[bank].col = destination->cols - 1u;
    }
    history = source->history_count < destination->history_capacity ?
        source->history_count : destination->history_capacity;
    first = source->history_count - history;
    for (row = 0u; row < history; ++row) {
        uint32_t slot = (source->history_start + first + row) % source->history_capacity;
        cleartty_cell *target = destination->history_cells + (size_t)row * destination->cols;
        cleartty_cell blank = blank_cell(destination);
        uint32_t col;
        for (col = 0u; col < destination->cols; ++col) target[col] = blank;
        copy_clipped_row(target, source->history_cells + (size_t)slot * source->cols, cols);
        destination->history_row_tokens[row] = screen_issue_row_token(destination);
        destination->history_row_states[row] = source->history_row_states[slot];
        memcpy(destination->history_semantic_marks+(size_t)row*(destination->cols+1u),
            source->history_semantic_marks+(size_t)slot*(source->cols+1u),cols+1u);
        if (destination->history_row_states[row].used > cols) destination->history_row_states[row].used = cols;
        if (source->cols != destination->cols) destination->history_row_states[row].wrap_at = 0u;
    }
    images_destroy(destination->images); destination->images = images;
    destination->cell_width = source->cell_width; destination->cell_height = source->cell_height;
    destination->clock_ms = source->clock_ms;
    destination->history_count = history;
    destination->_browse = browse;
    if (browse.active) {
        uint32_t browse_row = browse.point.row;
        if (source->alternate_active) browse_row = browse_row < destination->rows ? browse_row : destination->rows-1u;
        else if (browse_row < source->history_count) browse_row = browse_row < first ? 0u : browse_row-first;
        else {
            browse_row -= source->history_count;
            browse_row = history+(browse_row < destination->rows ? browse_row : destination->rows-1u);
        }
        destination->_browse.point = (cleartty_text_point){browse_row,
            browse.point.col < destination->cols ? browse.point.col : destination->cols-1u};
        destination->_browse.preferred_col = browse.preferred_col < destination->cols ?
            browse.preferred_col : destination->cols-1u;
        screen_browse_reveal(destination);
    }
    destination->generation = source->generation;
    cleartty_screen_mark_all_dirty(destination);
    screen_restore_grapheme_anchor(source, destination);
    return CLEARTTY_OK;
}

bool cleartty_screen_row_dirty(const cleartty_screen *screen, uint32_t row) {
    if (screen == NULL || row >= screen->rows) return false;
    return (screen->dirty_words[row / 64u] & (UINT64_C(1) << (row % 64u))) != 0u;
}

static const cleartty_cell *selection_cell(const cleartty_screen *screen, uint32_t row, uint32_t col, bool logical) {
    return logical ? cleartty_screen_logical_cell(screen, row, col) : cleartty_screen_view_cell(screen, row, col);
}

static uint32_t text_row_end(const cleartty_screen *screen, uint32_t row, bool logical) {
    uint32_t end = screen->cols;
    while (end != 0u) {
        const cleartty_cell *cell = selection_cell(screen, row, end - 1u, logical);
        if (!cleartty_cell_is_continuation(cell) && !grapheme_is_plain_space(screen->graphemes, &cell->codepoint)) break;
        --end;
    }
    return end;
}

static size_t text_scalar(uint32_t value, char *bytes) {
    return grapheme_utf8(value == 0u ? ' ' : value, bytes);
}

static cleartty_status selection_set_range(cleartty_selection *selection, const cleartty_screen *screen,
                              uint32_t anchor_row, uint32_t anchor_col,
                              uint32_t extent_row, uint32_t extent_col, bool logical) {
    cleartty_selection candidate;
    if (selection == NULL || screen == NULL || screen->cells == NULL ||
        anchor_row >= screen->rows + (logical && !screen->alternate_active ? screen->history_count : 0u) ||
        extent_row >= screen->rows + (logical && !screen->alternate_active ? screen->history_count : 0u) ||
        anchor_col >= screen->cols || extent_col >= screen->cols) return CLEARTTY_INVALID_ARGUMENT;
    if (anchor_row > extent_row || (anchor_row == extent_row && anchor_col > extent_col))
        candidate = (cleartty_selection){extent_row, extent_col, anchor_row, anchor_col, true, false};
    else candidate = (cleartty_selection){anchor_row, anchor_col, extent_row, extent_col, true, false};
    if (cleartty_cell_is_continuation(selection_cell(screen, candidate.first_row, candidate.first_col, logical)) &&
        candidate.first_col != 0u) --candidate.first_col;
    if (selection_cell(screen, candidate.last_row, candidate.last_col, logical)->width == 2u &&
        candidate.last_col + 1u < screen->cols) ++candidate.last_col;
    *selection = candidate;
    return CLEARTTY_OK;
}

cleartty_status cleartty_selection_set(cleartty_selection *selection, const cleartty_screen *screen,
    uint32_t anchor_row, uint32_t anchor_col, uint32_t extent_row, uint32_t extent_col) {
    return selection_set_range(selection, screen, anchor_row, anchor_col, extent_row, extent_col, false);
}

unsigned screen_word_class(uint32_t c) {
    /* A fixed terminal separator policy, deliberately independent of locale.
     * This is not Unicode dictionary or grapheme segmentation. */
    if (c == ' ' || (c >= 9u && c <= 13u) || c == 0x85u || c == 0xa0u || c == 0x1680u ||
        (c >= 0x2000u && c <= 0x200au) || c == 0x2028u || c == 0x2029u || c == 0x202fu ||
        c == 0x205fu || c == 0x3000u) return 0u;
    if (c < 0x80u) return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_') ? 1u : 2u;
    switch (c) {
    case 0x3001u: case 0x3002u: case 0x300cu: case 0x300du: case 0x300eu: case 0x300fu:
    case 0xff0cu: case 0xff0eu: case 0xff1au: case 0xff1bu: case 0xff01u: case 0xff1fu:
    case 0xff08u: case 0xff09u: return 2u;
    default: return 1u;
    }
}

static cleartty_status selection_word_span(const cleartty_grapheme_store *store, const cleartty_cell *cells, uint32_t cols, uint32_t col,
                                    uint32_t *first, uint32_t *last) {
    unsigned kind;
    cleartty_grapheme_view text;
    if (cleartty_cell_is_continuation(&cells[col]) && col != 0u) --col;
    *first = col;
    *last = col + (cells[col].width == 2u && col + 1u < cols ? 1u : 0u);
    if (cleartty_grapheme_decode(store, &cells[col].codepoint, &text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
    kind = screen_word_class(text.scalars[0]);
    if (kind == 2u) return CLEARTTY_OK;
    while (*first != 0u) {
        uint32_t previous = *first - 1u;
        if (cleartty_cell_is_continuation(&cells[previous]) && previous != 0u) --previous;
        if (cleartty_grapheme_decode(store, &cells[previous].codepoint, &text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
        if (screen_word_class(text.scalars[0]) != kind) break;
        *first = previous;
    }
    while (*last + 1u < cols) {
        uint32_t next = *last + 1u;
        if (cleartty_grapheme_decode(store, &cells[next].codepoint, &text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
        if (screen_word_class(text.scalars[0]) != kind) break;
        *last = next + (cells[next].width == 2u && next + 1u < cols ? 1u : 0u);
    }
    return CLEARTTY_OK;
}

static cleartty_status selection_set_domain(cleartty_selection *selection, const cleartty_screen *screen,
                                  uint32_t anchor_row, uint32_t anchor_col,
                                  uint32_t extent_row, uint32_t extent_col,
                                  cleartty_selection_unit unit, bool logical) {
    cleartty_selection candidate;
    cleartty_status status;
    uint32_t unused;
    if (selection == NULL || (unit != CLEARTTY_SELECT_CHARACTER && unit != CLEARTTY_SELECT_WORD &&
        unit != CLEARTTY_SELECT_LINE && unit != CLEARTTY_SELECT_RECTANGLE))
        return CLEARTTY_INVALID_ARGUMENT;
    status = selection_set_range(&candidate, screen, anchor_row, anchor_col, extent_row, extent_col, logical);
    if (status != CLEARTTY_OK) return status;
    if (unit == CLEARTTY_SELECT_RECTANGLE) {
        candidate.first_col = anchor_col < extent_col ? anchor_col : extent_col;
        candidate.last_col = anchor_col > extent_col ? anchor_col : extent_col;
        candidate.rectangular = true;
    } else if (unit == CLEARTTY_SELECT_LINE) {
        candidate.first_col = 0u; candidate.last_col = screen->cols - 1u;
    } else if (unit == CLEARTTY_SELECT_WORD) {
        status = selection_word_span(screen->graphemes, selection_cell(screen, candidate.first_row, 0u, logical), screen->cols,
            candidate.first_col, &candidate.first_col, &unused);
        if (status != CLEARTTY_OK) return status;
        status = selection_word_span(screen->graphemes, selection_cell(screen, candidate.last_row, 0u, logical), screen->cols,
            candidate.last_col, &unused, &candidate.last_col);
        if (status != CLEARTTY_OK) return status;
    }
    *selection = candidate;
    return CLEARTTY_OK;
}

cleartty_status cleartty_selection_set_unit(cleartty_selection *selection, const cleartty_screen *screen,
    uint32_t anchor_row, uint32_t anchor_col, uint32_t extent_row, uint32_t extent_col,
    cleartty_selection_unit unit) {
    return selection_set_domain(selection, screen, anchor_row, anchor_col, extent_row, extent_col, unit, false);
}

cleartty_status cleartty_selection_set_logical_unit(cleartty_selection *selection, const cleartty_screen *screen,
    uint32_t anchor_row, uint32_t anchor_col, uint32_t extent_row, uint32_t extent_col,
    cleartty_selection_unit unit) {
    return selection_set_domain(selection, screen, anchor_row, anchor_col, extent_row, extent_col, unit, true);
}

bool cleartty_selection_contains(const cleartty_selection *selection, uint32_t row, uint32_t col) {
    return selection != NULL && selection->active && row >= selection->first_row &&
        row <= selection->last_row &&
        (selection->rectangular ? col >= selection->first_col && col <= selection->last_col :
            (row != selection->first_row || col >= selection->first_col) &&
            (row != selection->last_row || col <= selection->last_col));
}

static cleartty_status selection_export_columns(const cleartty_screen *screen, const cleartty_selection *range,
    uint32_t row, bool logical, bool join_wraps, uint32_t *first, uint32_t *end, bool *soft) {
    *first = range->rectangular || row == range->first_row ? range->first_col : 0u;
    *end = text_row_end(screen, row, logical);
    *soft = false;
    if (join_wraps && !range->rectangular) {
        const cleartty_cell *cells; cleartty_row_state state;
        uint32_t logical_row = row + (logical || screen->alternate_active ? 0u : screen->history_count - screen->view_offset);
        cleartty_status status = screen_text_row(screen, logical_row, &cells, &state);
        if (status != CLEARTTY_OK) return status;
        if (state.wrap_at != 0u) { *end = state.wrap_at; *soft = true; }
    }
    if ((range->rectangular || row == range->last_row) && *end > range->last_col + 1u) *end = range->last_col + 1u;
    if (cleartty_cell_is_continuation(selection_cell(screen, row, *first, logical)) && *first != 0u) --*first;
    if (*end != 0u && *end < screen->cols && selection_cell(screen, row, *end - 1u, logical)->width == 2u) ++*end;
    return CLEARTTY_OK;
}

static cleartty_status screen_export_range(const cleartty_screen *screen,
                                          const cleartty_selection *range, char *destination,
                                          size_t capacity, size_t *out_length, bool logical, bool join_wraps) {
    uint32_t row, col;
    size_t length = 0u, offset = 0u;
    bool previous_soft = false;
    /* Two passes under the caller's lock keep capacity failure transactional. */
    for (row = range->first_row; row <= range->last_row; ++row) {
        uint32_t first, end;
        bool soft;
        cleartty_status status = selection_export_columns(screen, range, row, logical, join_wraps, &first, &end, &soft);
        if (status != CLEARTTY_OK) return status;
        if (row != range->first_row && !previous_soft && !size_add(length, 2u, &length)) return CLEARTTY_CAPACITY_EXCEEDED;
        previous_soft = soft;
        for (col = first; col < end; ++col) {
            const cleartty_cell *cell = selection_cell(screen, row, col, logical);
            cleartty_grapheme_view text;
            size_t scalar;
            if (cleartty_cell_is_continuation(cell)) continue;
            if (cleartty_grapheme_decode(screen->graphemes, &cell->codepoint, &text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
            for (scalar = 0u; scalar < text.length; ++scalar)
                if (!size_add(length, text_scalar(text.scalars[scalar], NULL), &length)) return CLEARTTY_CAPACITY_EXCEEDED;
        }
    }
    *out_length = length;
    if (length >= capacity) return CLEARTTY_CAPACITY_EXCEEDED;
    previous_soft = false;
    for (row = range->first_row; row <= range->last_row; ++row) {
        uint32_t first, end;
        bool soft;
        cleartty_status status = selection_export_columns(screen, range, row, logical, join_wraps, &first, &end, &soft);
        if (status != CLEARTTY_OK) return status;
        if (row != range->first_row && !previous_soft) { destination[offset++] = '\r'; destination[offset++] = '\n'; }
        previous_soft = soft;
        for (col = first; col < end; ++col) {
            const cleartty_cell *cell = selection_cell(screen, row, col, logical);
            cleartty_grapheme_view text;
            size_t scalar;
            if (cleartty_cell_is_continuation(cell)) continue;
            if (cleartty_grapheme_decode(screen->graphemes, &cell->codepoint, &text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
            for (scalar = 0u; scalar < text.length; ++scalar)
                offset += text_scalar(text.scalars[scalar], destination + offset);
        }
    }
    destination[offset] = '\0';
    return CLEARTTY_OK;
}

cleartty_status cleartty_screen_copy_text(const cleartty_screen *screen, char *destination,
                                size_t capacity, size_t *out_length) {
    uint32_t rows;
    cleartty_selection range;
    if (screen == NULL || screen->cells == NULL || out_length == NULL ||
        (capacity != 0u && destination == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    rows = screen->rows;
    while (rows != 0u && text_row_end(screen, rows - 1u, false) == 0u) --rows;
    if (rows == 0u) {
        *out_length = 0u;
        if (capacity == 0u) return CLEARTTY_CAPACITY_EXCEEDED;
        destination[0] = '\0'; return CLEARTTY_OK;
    }
    range = (cleartty_selection){0u, 0u, rows - 1u, screen->cols - 1u, true, false};
    return screen_export_range(screen, &range, destination, capacity, out_length, false, false);
}

static cleartty_status transcript_bank(const cleartty_screen *screen, char *destination,
    size_t *offset) {
    uint32_t history = screen->alternate_active ? 0u : screen->history_count;
    uint32_t live = screen->rows;
    while (live != 0u) {
        const cleartty_cell *cells; cleartty_row_state state;
        cleartty_status status = screen_text_row(screen, history + live - 1u, &cells, &state);
        if (status != CLEARTTY_OK) return status;
        if (state.used != 0u || state.wrap_at != 0u) break;
        --live;
    }
    uint32_t rows = history + live;
    for (uint32_t row = 0u; row < rows; ++row) {
        const cleartty_cell *cells; cleartty_row_state state;
        cleartty_status status = screen_text_row(screen, row, &cells, &state);
        if (status != CLEARTTY_OK) return status;
        uint32_t end = state.wrap_at != 0u ? state.wrap_at : state.used;
        for (uint32_t col = 0u; col < end; ++col) {
            const cleartty_cell *cell = &cells[col];
            if (cleartty_cell_is_continuation(cell)) {
                if (col == 0u || cells[col-1u].width != 2u || cleartty_cell_is_continuation(&cells[col-1u])) return CLEARTTY_INVALID_DATA;
                continue;
            }
            if ((cell->width != 1u && cell->width != 2u) ||
                (cell->width == 2u && (col+1u >= end || !cleartty_cell_is_continuation(&cells[col+1u])))) return CLEARTTY_INVALID_DATA;
            cleartty_grapheme_view text;
            status = cleartty_grapheme_decode(screen->graphemes, &cell->codepoint, &text);
            if (status != CLEARTTY_OK) return status;
            for (size_t i = 0u; i < text.length; ++i) {
                uint32_t scalar = text.scalars[i] == 0u ? ' ' : text.scalars[i];
                if (scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu)) return CLEARTTY_INVALID_DATA;
                size_t bytes = text_scalar(scalar, NULL), next;
                if (bytes == 0u) return CLEARTTY_INVALID_DATA;
                if (!size_add(*offset, bytes, &next)) return CLEARTTY_CAPACITY_EXCEEDED;
                if (destination != NULL) (void)text_scalar(scalar, destination + *offset);
                *offset = next;
            }
        }
        if (state.wrap_at == 0u || row+1u == rows) {
            size_t next;
            if (!size_add(*offset, 1u, &next)) return CLEARTTY_CAPACITY_EXCEEDED;
            if (destination != NULL) destination[*offset] = '\n';
            *offset = next;
        }
    }
    return CLEARTTY_OK;
}
static cleartty_status transcript_export(const cleartty_screen *screen, char *destination, size_t *length) {
    cleartty_screen primary = *screen;
    if (screen->alternate_active) {
        primary.alternate_active = false; primary.cells = screen->other_cells;
        primary.row_states = screen->other_row_states;
    }
    size_t offset = 0u;
    cleartty_status status = transcript_bank(&primary, destination, &offset);
    if (status == CLEARTTY_OK && screen->alternate_active) status = transcript_bank(screen, destination, &offset);
    if (status == CLEARTTY_OK) *length = offset;
    return status;
}
cleartty_status cleartty_screen_copy_transcript(const cleartty_screen *screen, char *destination,
    size_t capacity, size_t *out_length) {
    if (screen == NULL || screen->cells == NULL || out_length == NULL ||
        (capacity != 0u && destination == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (screen->rows == 0u || screen->rows > CLEARTTY_MAX_SCREEN_ROWS || screen->cols == 0u || screen->cols > CLEARTTY_MAX_SCREEN_COLS ||
        screen->history_count > screen->history_capacity || screen->history_capacity > CLEARTTY_HISTORY_MAX_ROWS) return CLEARTTY_INVALID_STATE;
    size_t length;
    cleartty_status status = transcript_export(screen, NULL, &length);
    if (status != CLEARTTY_OK) return status;
    *out_length = length;
    if (length >= capacity) return CLEARTTY_CAPACITY_EXCEEDED;
    status = transcript_export(screen, destination, &length);
    if (status == CLEARTTY_OK) destination[length] = '\0';
    return status;
}

static cleartty_status screen_copy_selection_domain(const cleartty_screen *screen,
                                     const cleartty_selection *selection,
                                     char *destination, size_t capacity, size_t *out_length, bool logical, bool join_wraps) {
    cleartty_selection range;
    cleartty_status status;
    if (selection == NULL || !selection->active || out_length == NULL ||
        (capacity != 0u && destination == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    status = selection_set_domain(&range, screen, selection->first_row, selection->first_col,
        selection->last_row, selection->last_col,
        selection->rectangular ? CLEARTTY_SELECT_RECTANGLE : CLEARTTY_SELECT_CHARACTER, logical);
    if (status != CLEARTTY_OK) return status;
    return screen_export_range(screen, &range, destination, capacity, out_length, logical, join_wraps);
}

cleartty_status cleartty_screen_copy_selection(const cleartty_screen *screen, const cleartty_selection *selection,
    char *destination, size_t capacity, size_t *out_length) {
    return screen_copy_selection_domain(screen, selection, destination, capacity, out_length, false, false);
}

cleartty_status cleartty_screen_copy_logical_selection(const cleartty_screen *screen, const cleartty_selection *selection,
    char *destination, size_t capacity, size_t *out_length) {
    return screen_copy_selection_domain(screen, selection, destination, capacity, out_length, true, false);
}

cleartty_status cleartty_screen_copy_logical_lines(const cleartty_screen *screen, const cleartty_selection *selection,
    char *destination, size_t capacity, size_t *out_length) {
    if (selection != NULL)
        return screen_copy_selection_domain(screen, selection, destination, capacity, out_length, true, true);
    if (screen == NULL || screen->cells == NULL || out_length == NULL ||
        (capacity != 0u && destination == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t top = screen->alternate_active ? 0u : screen->history_count - screen->view_offset;
    uint32_t rows = screen->rows;
    while (rows != 0u) {
        const cleartty_cell *cells; cleartty_row_state state;
        cleartty_status status = screen_text_row(screen, top + rows - 1u, &cells, &state);
        if (status != CLEARTTY_OK) return status;
        if (state.wrap_at != 0u || text_row_end(screen, top + rows - 1u, true) != 0u) break;
        --rows;
    }
    if (rows == 0u) {
        *out_length = 0u;
        if (capacity == 0u) return CLEARTTY_CAPACITY_EXCEEDED;
        destination[0] = '\0'; return CLEARTTY_OK;
    }
    cleartty_selection range = {top, 0u, top + rows - 1u, screen->cols - 1u, true, false};
    return screen_export_range(screen, &range, destination, capacity, out_length, true, true);
}

void cleartty_screen_mark_all_dirty(cleartty_screen *screen) {
    size_t word;
    if (screen == NULL || screen->dirty_words == NULL) return;
    for (word = 0u; word < screen->dirty_word_count; ++word)
        screen->dirty_words[word] = UINT64_MAX;
    if ((screen->rows % 64u) != 0u)
        screen->dirty_words[screen->dirty_word_count - 1u] =
            (UINT64_C(1) << (screen->rows % 64u)) - 1u;
    ++screen->generation;
}

void cleartty_screen_clear_row_dirty(cleartty_screen *screen, uint32_t row) {
    if (screen == NULL || row >= screen->rows) return;
    screen->dirty_words[row / 64u] &= ~(UINT64_C(1) << (row % 64u));
}

static void advance_line(cleartty_screen *screen, bool soft) {
    uint32_t wrap_at = soft ?
        (screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols) : 0u;
    if (soft && screen->row_states[screen->cursor_row].used > wrap_at)
        wrap_at = screen->row_states[screen->cursor_row].used;
    if (screen->cursor_row != screen->scroll_bottom && screen->cursor_row + 1u == screen->rows) wrap_at = 0u;
    set_wrap(screen, screen->cursor_row, wrap_at);
    if (soft) screen->cursor_col = 0u;
    else if (screen->cursor_col == screen->cols) --screen->cursor_col;
    if (screen->cursor_row == screen->scroll_bottom)
        scroll_region(screen, screen->scroll_top, screen->scroll_bottom, 1u, false, true, soft);
    else if (screen->cursor_row + 1u < screen->rows) ++screen->cursor_row;
}

cleartty_status cleartty_screen_put(cleartty_screen *screen, uint32_t codepoint) {
    size_t index;
    uint8_t width;
    cleartty_cell incoming;
    bool extending = false;
    if (screen == NULL || screen->cells == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (codepoint == 0u) return CLEARTTY_OK;
    if (codepoint > 0x10ffffu || (codepoint >= 0xd800u && codepoint <= 0xdfffu)) return CLEARTTY_INVALID_DATA;
    incoming = screen->current;
    incoming.attrs = (uint16_t)((screen->current.attrs & CLEARTTY_ATTR_CELL_MASK) |
        (screen->active_hyperlink << CLEARTTY_ATTR_LINK_SHIFT));
    incoming.codepoint = codepoint;
    width = grapheme_width((cleartty_grapheme_view){&codepoint, 1u});
    if (width > screen->cols) return CLEARTTY_CAPACITY_EXCEEDED;
    if (screen->grapheme_pending && screen->grapheme_row == screen->cursor_row &&
        screen->grapheme_row_token == screen->row_tokens[screen->cursor_row]) {
        const cleartty_cell *previous = screen->cells + (size_t)screen->grapheme_row * screen->cols + screen->grapheme_col;
        uint32_t expected = screen->grapheme_col + previous->width;
        if (!screen->auto_wrap && expected == screen->cols) --expected;
        if (screen->cursor_col == expected) {
            cleartty_grapheme_view text;
            cleartty_status status = cleartty_grapheme_decode(screen->graphemes, &previous->codepoint, &text);
            if (status != CLEARTTY_OK) return status;
            status = grapheme_extends(text, codepoint, &extending);
            if (status != CLEARTTY_OK) return status;
            if (extending) {
                uint32_t scalars[CLEARTTY_GRAPHEME_MAX_SCALARS];
                if (text.length == CLEARTTY_GRAPHEME_MAX_SCALARS) return CLEARTTY_CAPACITY_EXCEEDED;
                memcpy(scalars, text.scalars, text.length * sizeof(uint32_t));
                scalars[text.length] = codepoint;
                incoming = *previous;
                cleartty_grapheme_metadata metadata;
                status = cleartty_grapheme_get_metadata(screen->graphemes, &previous->codepoint, &metadata);
                if (status != CLEARTTY_OK) return status;
                status = grapheme_intern_metadata(screen, scalars, text.length + 1u, &metadata, &incoming.codepoint);
                if (status != CLEARTTY_OK) return status;
                width = grapheme_width((cleartty_grapheme_view){scalars, text.length + 1u});
                if (width > screen->cols || (!screen->auto_wrap && width > screen->cols - screen->grapheme_col))
                    return CLEARTTY_CAPACITY_EXCEEDED;
                if (screen->row_states[screen->cursor_row].used == screen->grapheme_col + previous->width)
                    screen->row_states[screen->cursor_row].used = screen->grapheme_col;
                screen->cursor_col = screen->grapheme_col;
                if (width > screen->cols - screen->cursor_col && screen->auto_wrap) {
                    clear_cells(screen, (size_t)screen->cursor_row * screen->cols + screen->cursor_col, previous->width);
                    mark_row(screen, screen->cursor_row);
                }
            }
        }
    }
    if (width > screen->cols) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!extending) {
        cleartty_grapheme_metadata metadata = screen->color_metadata;
        if (codepoint != CLEARTTY_IMAGE_PLACEHOLDER) {
            metadata.foreground_index = CLEARTTY_COLOR_DIRECT;
        }
        cleartty_status status = grapheme_intern_metadata(screen, &codepoint, 1u, &metadata, &incoming.codepoint);
        if (status != CLEARTTY_OK) return status;
    }
    if (screen->cursor_col >= screen->cols || width > screen->cols - screen->cursor_col) {
        if (screen->auto_wrap) {
            advance_line(screen, true);
        } else {
            if (screen->cursor_col >= screen->cols) screen->cursor_col = screen->cols - 1u;
            if (width > screen->cols - screen->cursor_col) return CLEARTTY_CAPACITY_EXCEEDED;
        }
    }
    if (screen->insert_mode && !extending) {
        uint32_t incoming_wrap = screen->cursor_row != 0u ? screen->row_states[screen->cursor_row - 1u].wrap_at : 0u;
        cleartty_screen_insert_chars(screen, width);
        if (screen->cursor_row != 0u) screen->row_states[screen->cursor_row - 1u].wrap_at = incoming_wrap;
    }
    index = (size_t)screen->cursor_row * screen->cols + screen->cursor_col;
    clear_cells(screen, index, width);
    screen->cells[index] = incoming;
    screen->cells[index].width = width;
    screen->cells[index].flags &= (uint8_t)~CLEARTTY_CELL_CONTINUATION;
    if (width == 2u) {
        screen->cells[index + 1u] = incoming;
        screen->cells[index + 1u].attrs = screen->cells[index].attrs;
        screen->cells[index + 1u].codepoint = 0u;
        screen->cells[index + 1u].width = 0u;
        screen->cells[index + 1u].flags |= CLEARTTY_CELL_CONTINUATION;
    }
    if (screen->cursor_col + width > screen->row_states[screen->cursor_row].used)
        screen->row_states[screen->cursor_row].used = screen->cursor_col + width;
    if (screen->row_states[screen->cursor_row].wrap_at != 0u &&
        screen->row_states[screen->cursor_row].wrap_at < screen->row_states[screen->cursor_row].used)
        screen->row_states[screen->cursor_row].wrap_at = screen->row_states[screen->cursor_row].used;
    mark_row(screen, screen->cursor_row);
    screen->grapheme_row = screen->cursor_row; screen->grapheme_col = screen->cursor_col;
    screen->grapheme_row_token = screen->row_tokens[screen->cursor_row]; screen->grapheme_pending = true;
    screen->cursor_col += width;
    if (!screen->auto_wrap && screen->cursor_col == screen->cols) --screen->cursor_col;
    return CLEARTTY_OK;
}

void cleartty_screen_carriage_return(cleartty_screen *screen) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen != NULL) screen->cursor_col = 0u;
}

void cleartty_screen_line_feed(cleartty_screen *screen) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL || screen->cells == NULL) return;
    advance_line(screen, false);
}

void cleartty_screen_reverse_index(cleartty_screen *screen) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL || screen->cells == NULL) return;
    if (screen->cursor_col == screen->cols) --screen->cursor_col;
    if (screen->cursor_row == screen->scroll_top) cleartty_screen_scroll_down(screen, 1u);
    else if (screen->cursor_row != 0u) --screen->cursor_row;
}

void cleartty_screen_backspace(cleartty_screen *screen) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen != NULL && screen->cursor_col == screen->cols) --screen->cursor_col;
    if (screen != NULL && screen->cursor_col != 0u) --screen->cursor_col;
}

void cleartty_screen_tab(cleartty_screen *screen) {
    cleartty_screen_tabs(screen, 1u, false);
}

void cleartty_screen_tabs(cleartty_screen *screen, uint32_t count, bool backward) {
    if (screen != NULL) screen->grapheme_pending = false;
    uint32_t col;
    if (screen == NULL || screen->cells == NULL) return;
    if (count == 0u) count = 1u;
    col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
    /* Scan columns once rather than iterating an untrusted repeat count. */
    while (backward ? col != 0u : col + 1u < screen->cols) {
        if (backward) --col;
        else ++col;
        if ((screen->tab_stops[col / 64u] & (UINT64_C(1) << (col % 64u))) != 0u &&
            --count == 0u) break;
    }
    screen->cursor_col = col;
}

void cleartty_screen_set_tab(cleartty_screen *screen) {
    uint32_t col;
    if (screen == NULL || screen->cells == NULL) return;
    col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
    screen->tab_stops[col / 64u] |= UINT64_C(1) << (col % 64u);
}

void cleartty_screen_clear_tabs(cleartty_screen *screen, unsigned mode) {
    uint32_t col;
    if (screen == NULL || screen->cells == NULL) return;
    if (mode == 3u) memset(screen->tab_stops, 0, sizeof(screen->tab_stops));
    else if (mode == 0u) {
        col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
        screen->tab_stops[col / 64u] &= ~(UINT64_C(1) << (col % 64u));
    }
}

void cleartty_screen_move_cursor(cleartty_screen *screen, int row_delta, int col_delta) {
    if (screen != NULL) screen->grapheme_pending = false;
    int64_t row;
    int64_t col;
    uint32_t top, bottom;
    if (screen == NULL) return;
    top = screen->origin_mode || screen->cursor_row >= screen->scroll_top ? screen->scroll_top : 0u;
    bottom = screen->origin_mode || screen->cursor_row <= screen->scroll_bottom ?
        screen->scroll_bottom : screen->rows - 1u;
    row = (int64_t)screen->cursor_row + row_delta;
    col = (int64_t)(screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u) + col_delta;
    if (row < top) row = top;
    if (col < 0) col = 0;
    if (row > bottom) row = bottom;
    if (col >= (int64_t)screen->cols) col = (int64_t)screen->cols - 1;
    screen->cursor_row = (uint32_t)row;
    screen->cursor_col = (uint32_t)col;
}

void cleartty_screen_set_cursor(cleartty_screen *screen, uint32_t row, uint32_t col) {
    if (screen != NULL) screen->grapheme_pending = false;
    if (screen == NULL) return;
    screen->cursor_row = row < screen->rows ? row : screen->rows - 1u;
    screen->cursor_col = col < screen->cols ? col : screen->cols - 1u;
}

void cleartty_screen_erase_display(cleartty_screen *screen, unsigned mode) {
    if (screen != NULL) screen->grapheme_pending = false;
    size_t cursor;
    size_t count;
    size_t first, length;
    if (screen == NULL || screen->cells == NULL) return;
    count = (size_t)screen->rows * screen->cols;
    cursor = (size_t)screen->cursor_row * screen->cols +
        (screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u);
    if (mode == 0u) { first = cursor; length = count - cursor; }
    else if (mode == 1u) { first = 0u; length = cursor + 1u; }
    else if (mode == 2u) { first = 0u; length = count; images_clear(screen, false); }
    else if (mode == 3u) { cleartty_screen_clear_history(screen); return; }
    else return;
    clear_cells(screen, first, length);
    screen_semantic_erase(screen,first,length,mode == 2u);
    break_wrap(screen, (uint32_t)(first / screen->cols),
        (uint32_t)((first + length - 1u) / screen->cols));
    cleartty_screen_mark_all_dirty(screen);
}

void cleartty_screen_erase_line(cleartty_screen *screen, unsigned mode) {
    if (screen != NULL) screen->grapheme_pending = false;
    size_t row_start;
    uint32_t col;
    if (screen == NULL || screen->cells == NULL) return;
    row_start = (size_t)screen->cursor_row * screen->cols;
    col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
    if (mode == 0u)
        clear_cells(screen, row_start + col, screen->cols - col);
    else if (mode == 1u)
        clear_cells(screen, row_start, col + 1u);
    else if (mode == 2u)
        clear_cells(screen, row_start, screen->cols);
    else return;
    screen_semantic_erase(screen,row_start+(mode == 0u ? col : 0u),
        mode == 0u ? screen->cols-col : mode == 1u ? col+1u : screen->cols,mode == 2u);
    break_wrap(screen, screen->cursor_row, screen->cursor_row);
    mark_row(screen, screen->cursor_row);
}

/* Repair only glyphs split by a column edit; complete moved pairs survive. */
static void repair_row(cleartty_screen *screen, uint32_t row) {
    uint32_t col;
    cleartty_cell *cells = screen->cells + (size_t)row * screen->cols;
    for (col = 0u; col < screen->cols; ++col) {
        if (cells[col].width == 2u) {
            if (col + 1u < screen->cols && cleartty_cell_is_continuation(&cells[col + 1u])) ++col;
            else cells[col] = blank_cell(screen);
        } else if (cleartty_cell_is_continuation(&cells[col])) cells[col] = blank_cell(screen);
    }
}

static void edit_chars(cleartty_screen *screen, uint32_t count, bool insert) {
    uint32_t col, remaining, index, blank_col, used;
    cleartty_cell *row;
    if (screen == NULL || screen->cells == NULL || count == 0u) return;
    col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
    screen->cursor_col = col;
    remaining = screen->cols - col;
    if (count > remaining) count = remaining;
    row = screen->cells + (size_t)screen->cursor_row * screen->cols;
    used = screen->row_states[screen->cursor_row].used;
    uint8_t *marks = screen->semantic_marks+(size_t)screen->cursor_row*(screen->cols+1u);
    if (insert) {
        memmove(marks+col+count,marks+col,remaining-count+1u);
        memset(marks+col,0,count);
    } else {
        memmove(marks+col,marks+col+count,remaining-count+1u);
        memset(marks+screen->cols-count+1u,0,count);
    }
    if (insert) {
        if (cleartty_cell_is_continuation(&row[col]))
            clear_cells(screen, (size_t)screen->cursor_row * screen->cols + col, 1u);
        memmove(row + col + count, row + col, (size_t)(remaining - count) * sizeof(cleartty_cell));
        blank_col = col;
    } else {
        clear_cells(screen, (size_t)screen->cursor_row * screen->cols + col, count);
        memmove(row + col, row + col + count, (size_t)(remaining - count) * sizeof(cleartty_cell));
        blank_col = screen->cols - count;
    }
    for (index = 0u; index < count; ++index) row[blank_col + index] = blank_cell(screen);
    repair_row(screen, screen->cursor_row);
    if (insert && used > col) used = used > screen->cols - count ? screen->cols : used + count;
    else if (!insert && used > col) used = used > col + count ? used - count : col;
    screen->row_states[screen->cursor_row].used = used;
    break_wrap(screen, screen->cursor_row, screen->cursor_row);
    screen->row_tokens[screen->cursor_row] = screen_issue_row_token(screen);
    mark_row(screen, screen->cursor_row);
}

void cleartty_screen_insert_chars(cleartty_screen *screen, uint32_t count) { edit_chars(screen, count, true); }
void cleartty_screen_delete_chars(cleartty_screen *screen, uint32_t count) { edit_chars(screen, count, false); }

void cleartty_screen_erase_chars(cleartty_screen *screen, uint32_t count) {
    if (screen != NULL) screen->grapheme_pending = false;
    uint32_t col;
    if (screen == NULL || screen->cells == NULL || count == 0u) return;
    col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
    screen->cursor_col = col;
    if (count > screen->cols - col) count = screen->cols - col;
    clear_cells(screen, (size_t)screen->cursor_row * screen->cols + col, count);
    screen_semantic_erase(screen,(size_t)screen->cursor_row*screen->cols+col,count,false);
    break_wrap(screen, screen->cursor_row, screen->cursor_row);
    mark_row(screen, screen->cursor_row);
}
