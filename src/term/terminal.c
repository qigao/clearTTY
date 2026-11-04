#include <cleartty/terminal.h>
#include "../vt/image_internal.h"
#include "../common/allocation_internal.h"

gty_status gty_terminal_init(stl_allocator allocator, gty_terminal *terminal, uint32_t rows, uint32_t cols) {
    return gty_terminal_init_with_history(allocator, terminal, rows, cols, 0u);
}

gty_status gty_terminal_init_with_history(stl_allocator allocator, gty_terminal *terminal, uint32_t rows, uint32_t cols,
                                          uint32_t history_rows) {
    gty_status status;
    if (terminal == NULL || !gty_allocator_valid(allocator)) return GTY_INVALID_ARGUMENT;
    *terminal = (gty_terminal){0};
    status = gty_screen_init_with_history(allocator, &terminal->screen, rows, cols, history_rows);
    if (status != GTY_OK) return status;
    status = gty_vt_parser_init(&terminal->parser, &terminal->screen);
    if (status != GTY_OK) {
        gty_screen_destroy(&terminal->screen);
        return status;
    }
    return GTY_OK;
}

void gty_terminal_destroy(gty_terminal *terminal) {
    if (terminal == NULL) return;
    gty_screen_destroy(&terminal->screen);
    *terminal = (gty_terminal){0};
}

gty_status gty_terminal_feed(gty_terminal *terminal, const uint8_t *bytes, size_t length) {
    if (terminal == NULL) return GTY_INVALID_ARGUMENT;
    return gty_vt_parser_feed(&terminal->parser, bytes, length);
}

gty_status gty_terminal_advance_time(gty_terminal *terminal, uint64_t now_ms,
    uint32_t *out_delay) {
    if (terminal == NULL || out_delay == NULL) return GTY_INVALID_ARGUMENT;
    return gty_screen_advance_time(&terminal->screen,now_ms,out_delay);
}
