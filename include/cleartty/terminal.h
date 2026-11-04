#ifndef CLEARTTY_TERMINAL_H
#define CLEARTTY_TERMINAL_H

#include <cleartty/vt_parser.h>

/* Copied terminal history metadata, with no borrowed storage. Alternate-screen
 * snapshots report zero; the primary history owner remains retained. */
typedef struct gty_history_info {
    uint32_t retained_rows, capacity, view_offset;
} gty_history_info;

typedef struct gty_terminal {
    gty_screen screen;
    gty_vt_parser parser;
} gty_terminal;

/* Explicit allocator follows Screen ownership; context/code survive destroy.
 * Never init over a live owner. No input is retained beyond feed calls. */
gty_status gty_terminal_init(stl_allocator allocator, gty_terminal *terminal, uint32_t rows, uint32_t cols);
/* Explicit history variant; same screen-owned bounds and error contract as
 * gty_screen_init_with_history. Successful init is paired with destroy. */
gty_status gty_terminal_init_with_history(stl_allocator allocator, gty_terminal *terminal, uint32_t rows, uint32_t cols,
                                          uint32_t history_rows);
void gty_terminal_destroy(gty_terminal *terminal);
gty_status gty_terminal_feed(gty_terminal *terminal, const uint8_t *bytes, size_t length);

/* Advance terminal image/synchronized-output timers under the owner lock.
 * Marks released output/images dirty; performs no allocation or decoding.
 * out_delay receives milliseconds until the next active-bank frame/sync end, or
 * UINT32_MAX when idle. A backward clock returns INVALID_ARGUMENT; an
 * unrepresentable future deadline returns CAPACITY_EXCEEDED. */
gty_status gty_terminal_advance_time(gty_terminal *terminal, uint64_t now_ms,
    uint32_t *out_delay);

#endif
