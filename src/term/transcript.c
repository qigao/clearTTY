#include <cleartty/transcript.h>
#include "../common/allocation_internal.h"

static gty_status transcript_feed(gty_screen *screen, vstr text, uint32_t *out_rows) {
    uint32_t rows = 0u;
    while (text.len != 0u) {
        uint32_t scalar;
        if (!vstr_utf8_next(&text, &scalar)) return GTY_INVALID_DATA;
        if (scalar != '\n' && (scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu))) return GTY_INVALID_DATA;
        uint64_t before = screen->history_count == 0u ? 0u :
            gty_screen_logical_row_token(screen, screen->history_count-1u);
        gty_status status = GTY_OK;
        if (scalar == '\n') { gty_screen_carriage_return(screen); gty_screen_line_feed(screen); }
        else status = gty_screen_put(screen, scalar);
        if (status != GTY_OK) return status;
        uint64_t after = screen->history_count == 0u ? 0u :
            gty_screen_logical_row_token(screen, screen->history_count-1u);
        if (after != before && ++rows > GTY_HISTORY_MAX_ROWS) return GTY_CAPACITY_EXCEEDED;
    }
    *out_rows = rows; return GTY_OK;
}
/* Count with a bounded scratch ring, then build the complete retained root set.
 * A one-row counter alone cannot validate the store's4096 distinct clusters:
 * overwritten rows would free slots that the actual archive must keep alive. */
static gty_status transcript_prepare(stl_allocator allocator, vstr text, uint32_t cols, gty_terminal_colors colors,
    gty_screen *history, uint32_t *out_rows) {
    if (!gty_allocator_valid(allocator) || !vstr_is_valid(text) || out_rows == NULL || cols == 0u || cols > GTY_MAX_SCREEN_COLS) return GTY_INVALID_ARGUMENT;
    if (text.len > GTY_TRANSCRIPT_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (text.len != 0u && text.data[text.len-1u] != '\n') return GTY_INVALID_DATA;
    if (text.len == 0u) { *out_rows = 0u; return GTY_OK; }
    gty_screen counter = {0};
    gty_status status = gty_screen_init_with_history(allocator, &counter, 1u, cols, 1u);
    uint32_t count = 0u;
    if (status == GTY_OK) status = transcript_feed(&counter, text, &count);
    if (status == GTY_OK && (uint64_t)count * cols * sizeof(gty_cell) > GTY_HISTORY_MAX_BYTES) status = GTY_CAPACITY_EXCEEDED;
    gty_screen_destroy(&counter);
    if (status == GTY_OK) status = gty_screen_init_with_history(allocator, history, 1u, cols, count);
    if (status == GTY_OK) { history->colors = colors; gty_screen_reset(history); }
    uint32_t actual = 0u;
    if (status == GTY_OK) status = transcript_feed(history, text, &actual);
    if (status == GTY_OK && (actual != count || history->history_start != 0u || history->history_count != count)) status = GTY_INVALID_STATE;
    if (status == GTY_OK) *out_rows = count;
    return status;
}

gty_status gty_transcript_measure(stl_allocator allocator, vstr text, uint32_t cols, uint32_t *out_rows) {
    gty_screen history = {0};
    gty_status status = transcript_prepare(allocator, text, cols, gty_terminal_colors_defaults(), &history, out_rows);
    gty_screen_destroy(&history);
    return status;
}
gty_status gty_terminal_init_transcript(stl_allocator allocator, gty_terminal *out, uint32_t rows,
    uint32_t cols, uint32_t minimum_history_rows, vstr text, gty_terminal_colors colors) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    *out = (gty_terminal){0};
    if (rows == 0u || rows > GTY_MAX_SCREEN_ROWS || cols == 0u || cols > GTY_MAX_SCREEN_COLS ||
        minimum_history_rows > GTY_HISTORY_MAX_ROWS || !gty_terminal_colors_valid(colors)) return GTY_INVALID_ARGUMENT;
    if ((uint64_t)minimum_history_rows * cols * sizeof(gty_cell) > GTY_HISTORY_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
    uint32_t count = 0u;
    gty_screen history = {0};
    gty_status status = transcript_prepare(allocator, text, cols, colors, &history, &count);
    if (status != GTY_OK) { gty_screen_destroy(&history); return status; }
    uint32_t capacity = minimum_history_rows > count ? minimum_history_rows : count;
    status = gty_terminal_init_with_history(allocator, out, rows, cols, capacity);
    if (status == GTY_OK) { out->screen.colors = colors; gty_screen_reset(&out->screen); }
    if (status == GTY_OK && count != 0u) status = gty_screen_copy_resized(&history, &out->screen);
    gty_screen_destroy(&history);
    if (status != GTY_OK) gty_terminal_destroy(out);
    return status;
}
