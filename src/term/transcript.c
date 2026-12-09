#include <cleartty/transcript.h>
#include "../common/allocation_internal.h"

static cleartty_status transcript_feed(cleartty_screen *screen, vstr text, uint32_t *out_rows) {
    uint32_t rows = 0u;
    while (text.len != 0u) {
        uint32_t scalar;
        if (!vstr_utf8_next(&text, &scalar)) return CLEARTTY_INVALID_DATA;
        if (scalar != '\n' && (scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu))) return CLEARTTY_INVALID_DATA;
        uint64_t before = screen->history_count == 0u ? 0u :
            cleartty_screen_logical_row_token(screen, screen->history_count-1u);
        cleartty_status status = CLEARTTY_OK;
        if (scalar == '\n') { cleartty_screen_carriage_return(screen); cleartty_screen_line_feed(screen); }
        else status = cleartty_screen_put(screen, scalar);
        if (status != CLEARTTY_OK) return status;
        uint64_t after = screen->history_count == 0u ? 0u :
            cleartty_screen_logical_row_token(screen, screen->history_count-1u);
        if (after != before && ++rows > CLEARTTY_HISTORY_MAX_ROWS) return CLEARTTY_CAPACITY_EXCEEDED;
    }
    *out_rows = rows; return CLEARTTY_OK;
}
/* Count with a bounded scratch ring, then build the complete retained root set.
 * A one-row counter alone cannot validate the store's4096 distinct clusters:
 * overwritten rows would free slots that the actual archive must keep alive. */
static cleartty_status transcript_prepare(stl_allocator allocator, vstr text, uint32_t cols, cleartty_terminal_colors colors,
    cleartty_screen *history, uint32_t *out_rows) {
    if (!allocator_valid(allocator) || !vstr_is_valid(text) || out_rows == NULL || cols == 0u || cols > CLEARTTY_MAX_SCREEN_COLS) return CLEARTTY_INVALID_ARGUMENT;
    if (text.len > CLEARTTY_TRANSCRIPT_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (text.len != 0u && text.data[text.len-1u] != '\n') return CLEARTTY_INVALID_DATA;
    if (text.len == 0u) { *out_rows = 0u; return CLEARTTY_OK; }
    cleartty_screen counter = {0};
    cleartty_status status = cleartty_screen_init_with_history(allocator, &counter, 1u, cols, 1u);
    uint32_t count = 0u;
    if (status == CLEARTTY_OK) status = transcript_feed(&counter, text, &count);
    if (status == CLEARTTY_OK && (uint64_t)count * cols * sizeof(cleartty_cell) > CLEARTTY_HISTORY_MAX_BYTES) status = CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_screen_destroy(&counter);
    if (status == CLEARTTY_OK) status = cleartty_screen_init_with_history(allocator, history, 1u, cols, count);
    if (status == CLEARTTY_OK) { history->colors = colors; cleartty_screen_reset(history); }
    uint32_t actual = 0u;
    if (status == CLEARTTY_OK) status = transcript_feed(history, text, &actual);
    if (status == CLEARTTY_OK && (actual != count || history->history_start != 0u || history->history_count != count)) status = CLEARTTY_INVALID_STATE;
    if (status == CLEARTTY_OK) *out_rows = count;
    return status;
}

cleartty_status cleartty_transcript_measure(stl_allocator allocator, vstr text, uint32_t cols, uint32_t *out_rows) {
    cleartty_screen history = {0};
    cleartty_status status = transcript_prepare(allocator, text, cols, cleartty_terminal_colors_defaults(), &history, out_rows);
    cleartty_screen_destroy(&history);
    return status;
}
cleartty_status cleartty_terminal_init_transcript(stl_allocator allocator, cleartty_terminal *out, uint32_t rows,
    uint32_t cols, uint32_t minimum_history_rows, vstr text, cleartty_terminal_colors colors) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = (cleartty_terminal){0};
    if (rows == 0u || rows > CLEARTTY_MAX_SCREEN_ROWS || cols == 0u || cols > CLEARTTY_MAX_SCREEN_COLS ||
        minimum_history_rows > CLEARTTY_HISTORY_MAX_ROWS || !cleartty_terminal_colors_valid(colors)) return CLEARTTY_INVALID_ARGUMENT;
    if ((uint64_t)minimum_history_rows * cols * sizeof(cleartty_cell) > CLEARTTY_HISTORY_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    uint32_t count = 0u;
    cleartty_screen history = {0};
    cleartty_status status = transcript_prepare(allocator, text, cols, colors, &history, &count);
    if (status != CLEARTTY_OK) { cleartty_screen_destroy(&history); return status; }
    uint32_t capacity = minimum_history_rows > count ? minimum_history_rows : count;
    status = cleartty_terminal_init_with_history(allocator, out, rows, cols, capacity);
    if (status == CLEARTTY_OK) { out->screen.colors = colors; cleartty_screen_reset(&out->screen); }
    if (status == CLEARTTY_OK && count != 0u) status = cleartty_screen_copy_resized(&history, &out->screen);
    cleartty_screen_destroy(&history);
    if (status != CLEARTTY_OK) cleartty_terminal_destroy(out);
    return status;
}
