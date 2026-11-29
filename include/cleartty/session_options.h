#ifndef CLEARTTY_SESSION_OPTIONS_H
#define CLEARTTY_SESSION_OPTIONS_H
#include <cleartty/terminal.h>
#include <core/vstr.h>
enum { GTY_SESSION_MAX_DIRECTORY_BYTES = 32766*4 };

/* Native launch representations are deliberately distinct. WIN32 uses the
 * command-line string; POSIX uses an absolute executable and explicit argv
 * and envp vectors. No shell parsing, PATH search or synthesized environment. */
typedef enum gty_session_launch_kind {
    GTY_SESSION_LAUNCH_WIN32 = 0, GTY_SESSION_LAUNCH_POSIX
} gty_session_launch_kind;
typedef struct gty_session_posix_launch {
    const char *executable;
    char *const *argv; /* NUL-terminated vector, nonempty argv[0]. */
    char *const *envp; /* NUL-terminated vector; {NULL} is explicit empty. */
} gty_session_posix_launch;

typedef struct gty_session_options {
    uint16_t cols, rows;
    vstr command_line, directory; /* POSIX command_line must be empty; directory is empty or absolute. */
    uint32_t history_rows, cell_width, cell_height;
    vstr transcript;
    gty_cursor_style cursor_style;
    gty_terminal_colors colors;
    unsigned clipboard_permissions; /* Explicit OSC52 READ/WRITE bits; zero denies. */
    bool keyboard_protocol; /* Host provides complete Kitty keyboard input; startup capability. */
    gty_notification_policy notifications; /* Immutable per-Session permission/filter. */
    gty_session_launch_kind launch_kind;
    gty_session_posix_launch posix; /* Zero in the WIN32 representation. */
} gty_session_options;

/* Pure scalar/view admission: nonzero supported grid/metrics, bounded history/
 * transcript bytes and opaque colors. Invalid fields return INVALID_ARGUMENT;
 * history/transcript storage overflow or directory bytes beyond
 * GTY_SESSION_MAX_DIRECTORY_BYTES returns CAPACITY_EXCEEDED. No mutation,
 * allocation or IO. Reject mixed launch representations and unknown kinds.
 * POSIX vectors borrow valid NUL-terminated C strings; argv[0] is nonempty,
 * executable and nonempty directory are absolute. Directory is a bounded
 * byte view, not assumed NUL-terminated. Backend additionally validates
 * supported host capabilities and complete archive content before starting
 * a child. Views and vectors borrow through create only. */
gty_status gty_session_options_validate(const gty_session_options *options);
#endif
