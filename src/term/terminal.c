#include <cleartty/terminal.h>
#include "../vt/image_internal.h"
#include "../common/allocation_internal.h"

cleartty_status cleartty_terminal_init(stl_allocator allocator, cleartty_terminal *terminal, uint32_t rows, uint32_t cols) {
    return cleartty_terminal_init_with_history(allocator, terminal, rows, cols, 0u);
}

cleartty_status cleartty_terminal_init_with_history(stl_allocator allocator, cleartty_terminal *terminal, uint32_t rows, uint32_t cols,
                                          uint32_t history_rows) {
    cleartty_status status;
    if (terminal == NULL || !allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    *terminal = (cleartty_terminal){0};
    status = cleartty_screen_init_with_history(allocator, &terminal->screen, rows, cols, history_rows);
    if (status != CLEARTTY_OK) return status;
    status = cleartty_vt_parser_init(&terminal->parser, &terminal->screen);
    if (status != CLEARTTY_OK) {
        cleartty_screen_destroy(&terminal->screen);
        return status;
    }
    return CLEARTTY_OK;
}

void cleartty_terminal_destroy(cleartty_terminal *terminal) {
    if (terminal == NULL) return;
    cleartty_screen_destroy(&terminal->screen);
    *terminal = (cleartty_terminal){0};
}

cleartty_status cleartty_terminal_feed(cleartty_terminal *terminal, const uint8_t *bytes, size_t length) {
    if (terminal == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_vt_parser_feed(&terminal->parser, bytes, length);
}

cleartty_status cleartty_terminal_advance_time(cleartty_terminal *terminal, uint64_t now_ms,
    uint32_t *out_delay) {
    if (terminal == NULL || out_delay == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_screen_advance_time(&terminal->screen,now_ms,out_delay);
}
