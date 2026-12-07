#ifndef CLEARTTY_GCANVAS_TERMINAL_H
#define CLEARTTY_GCANVAS_TERMINAL_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct canvas_terminal canvas_terminal;
struct gty_render_state;
struct gty_terminal_colors;

typedef struct canvas_launch {
    char **argv; /* Positional CLI form. */
    const char *command_line; /* INI form, run by /bin/sh on POSIX. */
    const char *directory;
    const struct gty_terminal_colors *colors; /* Borrowed during launch, NULL for built-in colors. */
} canvas_launch;

/* Set the desktop process's TERM once before starting window or PTY workers. */
const char *canvas_terminal_setup_environment(void);
const char *canvas_terminal_open(canvas_terminal **out, const canvas_launch *launch,
    uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height);
void canvas_terminal_close(canvas_terminal *terminal);
const char *canvas_terminal_resize(canvas_terminal *terminal, uint16_t cols, uint16_t rows);
const char *canvas_terminal_input(canvas_terminal *terminal, const char *bytes, size_t size);
/* Validate the complete UTF-8 commit before enqueueing its original bytes. */
const char *canvas_terminal_commit_text(canvas_terminal *terminal, const char *bytes, size_t size);
/* Validates owned clipboard text, normalizes line endings in place and queues
 * the complete paste with the terminal's current bracketed-paste mode. */
const char *canvas_terminal_paste(canvas_terminal *terminal, char *text, size_t size);
const char *canvas_terminal_begin_selection(canvas_terminal *terminal, uint32_t row, uint32_t col);
const char *canvas_terminal_drag_selection(canvas_terminal *terminal, uint32_t row, uint32_t col,
    bool finish, bool *dragging);
const char *canvas_terminal_end_selection(canvas_terminal *terminal);
const char *canvas_terminal_copy_selection(canvas_terminal *terminal, char *destination,
    size_t capacity, size_t *length);
/* Borrow the scene's current snapshot until resize, sync or close. */
const char *canvas_terminal_snapshot(canvas_terminal *terminal,
    const struct gty_render_state **out);
const char *canvas_terminal_exit(canvas_terminal *terminal, int *exited, uint32_t *code);

#ifdef __cplusplus
}
#endif

#endif
