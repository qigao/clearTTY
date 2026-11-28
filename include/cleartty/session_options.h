#ifndef CLEARTTY_SESSION_OPTIONS_H
#define CLEARTTY_SESSION_OPTIONS_H
#include <cleartty/terminal.h>
#include <core/vstr.h>
enum { GTY_SESSION_MAX_DIRECTORY_BYTES = 32766*4 };

typedef struct gty_session_options {
    uint16_t cols, rows;
    vstr command_line, directory;
    uint32_t history_rows, cell_width, cell_height;
    vstr transcript;
    gty_cursor_style cursor_style;
    gty_terminal_colors colors;
    unsigned clipboard_permissions; /* Explicit OSC52 READ/WRITE bits; zero denies. */
    bool keyboard_protocol; /* Host provides complete Kitty keyboard input; startup capability. */
    gty_notification_policy notifications; /* Immutable per-Session permission/filter. */
} gty_session_options;

/* Pure scalar/view admission: nonzero supported grid/metrics, bounded history/
 * transcript bytes and opaque colors. Invalid fields return INVALID_ARGUMENT;
 * history/transcript storage overflow or directory bytes beyond
 * GTY_SESSION_MAX_DIRECTORY_BYTES returns CAPACITY_EXCEEDED. No mutation,
 * allocation or IO. Backend additionally validates platform strings and complete
 * archive content before starting a child. Views borrow through create only. */
gty_status gty_session_options_validate(const gty_session_options *options);
#endif
