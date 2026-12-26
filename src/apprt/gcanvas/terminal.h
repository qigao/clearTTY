#ifndef CLEARTTY_GCANVAS_TERMINAL_H
#define CLEARTTY_GCANVAS_TERMINAL_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct canvas_terminal canvas_terminal;
struct cleartty_render_state;
struct cleartty_terminal_colors;
struct cleartty_shell_directory;

typedef struct canvas_launch {
    char **argv; /* Positional CLI form. */
    const char *command_line; /* INI form, run by /bin/sh on POSIX. */
    const char *directory;
    const struct cleartty_terminal_colors *colors; /* Borrowed during launch, NULL for built-in colors. */
    const struct cleartty_history_sink *history_sink;
    void (*output)(void *, const char *, size_t);
    void *output_context;
    bool configured_scrollback; /* Zero lines is distinct from the default. */
    uint32_t scrollback_lines;
} canvas_launch;

/* Set the desktop process's child environment once before starting window or PTY workers. */
const char *canvas_terminal_setup_environment(void);
const char *canvas_terminal_open(canvas_terminal **out, const canvas_launch *launch,
    uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height);
void canvas_terminal_close(canvas_terminal *terminal);
/* Returns a local directory within the caller's snapshot, or NULL to use the launch default. */
const char *canvas_terminal_directory(canvas_terminal *terminal, struct cleartty_shell_directory *snapshot);
const char *canvas_terminal_resize(canvas_terminal *terminal, uint16_t cols, uint16_t rows);
/* Desktop resize handoff. One worker owns scene sync and the pending
 * frame until it completes. The window can still draw the published frame.
 * Join the worker before publishing, synchronizing again, or closing. */
const struct cleartty_render_state *canvas_terminal_published(const canvas_terminal *terminal);
const char *canvas_terminal_prepare_resize(canvas_terminal *terminal, uint16_t cols, uint16_t rows);
void canvas_terminal_publish_resize(canvas_terminal *terminal);
const char *canvas_terminal_set_cell_metrics(canvas_terminal *terminal, uint32_t width, uint32_t height);
const char *canvas_terminal_rebase_colors(canvas_terminal *terminal, const struct cleartty_terminal_colors *colors);
const char *canvas_terminal_input(canvas_terminal *terminal, const char *bytes, size_t size);
const char *canvas_terminal_key(canvas_terminal *terminal, uint32_t key, uint32_t mods);
/* Validate the complete UTF-8 commit before enqueueing its original bytes. */
const char *canvas_terminal_commit_text(canvas_terminal *terminal, const char *bytes, size_t size);
/* Validates owned clipboard text, normalizes line endings in place and queues
 * the complete paste with the terminal's current bracketed-paste mode. */
const char *canvas_terminal_paste(canvas_terminal *terminal, char *text, size_t size);
const char *canvas_terminal_begin_selection(canvas_terminal *terminal, uint32_t row, uint32_t col);
const char *canvas_terminal_drag_selection(canvas_terminal *terminal, uint32_t row, uint32_t col,
    bool finish, bool *dragging);
const char *canvas_terminal_end_selection(canvas_terminal *terminal);
const char *canvas_terminal_clear_selection(canvas_terminal *terminal);
const char *canvas_terminal_copy_selection(canvas_terminal *terminal, char *destination,
    size_t capacity, size_t *length);
/* Queues one bounded xterm mouse report for the parser's negotiated modes. kind
 * is a cleartty_mouse_kind, button the xterm index 0..3, and the cell is viewport
 * zero-based. On success *out_sent reports whether those modes admit the report;
 * a rejected report is not an error, so the caller keeps its local behavior. */
const char *canvas_terminal_mouse(canvas_terminal *terminal, uint32_t kind, uint32_t button,
    uint32_t row, uint32_t col, uint32_t mods, bool *out_sent);
/* GUI owner scroll of the retained history; older rows are positive and the
 * viewport clamps at both ends. */
bool canvas_terminal_at_history_start(canvas_terminal *terminal);
const char *canvas_terminal_scroll_view(canvas_terminal *terminal, int64_t rows);
/* Borrow the scene's current snapshot until resize, sync or close. */
const char *canvas_terminal_snapshot(canvas_terminal *terminal,
    const struct cleartty_render_state **out);
const char *canvas_terminal_exit(canvas_terminal *terminal, int *exited, uint32_t *code);

#ifdef __cplusplus
}
#endif

#endif
