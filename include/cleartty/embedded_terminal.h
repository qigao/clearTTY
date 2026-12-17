#ifndef CLEARTTY_EMBEDDED_TERMINAL_H
#define CLEARTTY_EMBEDDED_TERMINAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(CLEARTTY_BUILD_EMBEDDED_TERMINAL)
#define CLEARTTY_EMBED_API __declspec(dllexport)
#elif defined(_WIN32)
#define CLEARTTY_EMBED_API __declspec(dllimport)
#elif defined(__GNUC__)
#define CLEARTTY_EMBED_API __attribute__((visibility("default")))
#else
#define CLEARTTY_EMBED_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct canvas_terminal cleartty_embedded_terminal;
typedef struct cleartty_render_state cleartty_embedded_snapshot;

typedef struct cleartty_embedded_frame {
    uint32_t rows, cols;
    uint32_t cursor_row, cursor_col, cursor_style;
    uint32_t background, cursor; /* 0xRRGGBBAA */
    bool cursor_visible, changed;
} cleartty_embedded_frame;

typedef struct cleartty_embedded_cell {
    uint32_t foreground, background; /* Resolved 0xRRGGBBAA, including inverse. */
    const uint32_t *scalars; /* Borrowed from the snapshot. */
    size_t length;
    uint8_t width;
    bool continuation, bold, underline;
} cleartty_embedded_cell;

enum {
    CLEARTTY_EMBED_SHIFT = 1u, CLEARTTY_EMBED_CONTROL = 2u, CLEARTTY_EMBED_ALT = 4u,
    CLEARTTY_EMBED_PASTE_LIMIT = 65536u
};

/* Calls are serialized by the owning UI. Error strings live in the library.
 * On Windows shell is a UTF-8 command line. On POSIX it is an absolute
 * executable path; it is launched interactively with the inherited environment.
 * The shell and directory strings are borrowed through open only. */
CLEARTTY_EMBED_API const char *cleartty_embed_open(cleartty_embedded_terminal **out, const char *shell,
    const char *directory, uint16_t cols, uint16_t rows, uint32_t cell_width, uint32_t cell_height);
#ifdef _WIN32
/* Receive borrowed ConPTY bytes on the reader thread. The callback must
 * return promptly. Its context must live through cleartty_embed_close. */
CLEARTTY_EMBED_API const char *cleartty_embed_open_observed(cleartty_embedded_terminal **out,
    const char *shell, const char *directory, uint16_t cols, uint16_t rows,
    uint32_t cell_width, uint32_t cell_height,
    void (*output)(void *, const char *, size_t), void *context);
#endif
CLEARTTY_EMBED_API void cleartty_embed_close(cleartty_embedded_terminal *terminal);
CLEARTTY_EMBED_API const char *cleartty_embed_resize(cleartty_embedded_terminal *terminal, uint16_t cols, uint16_t rows);
/* The snapshot and its cells are valid through the next snapshot, resize or close. */
CLEARTTY_EMBED_API const char *cleartty_embed_snapshot(cleartty_embedded_terminal *terminal,
    const cleartty_embedded_snapshot **out, cleartty_embedded_frame *frame);
CLEARTTY_EMBED_API bool cleartty_embed_cell(const cleartty_embedded_snapshot *snapshot, uint32_t row,
    uint32_t col, cleartty_embedded_cell *cell);
CLEARTTY_EMBED_API const char *cleartty_embed_exit(cleartty_embedded_terminal *terminal, int *exited, uint32_t *code);
CLEARTTY_EMBED_API const char *cleartty_embed_text(cleartty_embedded_terminal *terminal, const char *bytes, size_t size);
/* Navigation, editing and F1–F12 use Win32 virtual-key identities on every platform.
 * Text and C0 controls are delivered through cleartty_embed_text. */
CLEARTTY_EMBED_API const char *cleartty_embed_key(cleartty_embedded_terminal *terminal, uint32_t key, uint32_t mods);
CLEARTTY_EMBED_API const char *cleartty_embed_paste(cleartty_embedded_terminal *terminal, char *bytes, size_t size);
enum {
    CLEARTTY_EMBED_MOUSE_PRESS, CLEARTTY_EMBED_MOUSE_RELEASE,
    CLEARTTY_EMBED_MOUSE_MOVE, CLEARTTY_EMBED_MOUSE_WHEEL
};
/* Zero-based cell. Buttons are left/middle/right/none (0..3), wheel up/down (0/1).
 * On success, sent=false leaves the gesture to the embedding UI. */
CLEARTTY_EMBED_API const char *cleartty_embed_mouse(cleartty_embedded_terminal *terminal,
    uint32_t kind, uint32_t button, uint32_t row, uint32_t col, uint32_t mods, bool *sent);
CLEARTTY_EMBED_API const char *cleartty_embed_scroll(cleartty_embedded_terminal *terminal, int64_t rows);
CLEARTTY_EMBED_API const char *cleartty_embed_select(cleartty_embedded_terminal *terminal, uint32_t row, uint32_t col);
CLEARTTY_EMBED_API const char *cleartty_embed_drag(cleartty_embedded_terminal *terminal, uint32_t row, uint32_t col,
    bool finish, bool *dragging);
CLEARTTY_EMBED_API const char *cleartty_embed_end_selection(cleartty_embedded_terminal *terminal);
/* Call with NULL and capacity 0 to measure. Length excludes the trailing NUL. */
CLEARTTY_EMBED_API const char *cleartty_embed_copy(cleartty_embedded_terminal *terminal, char *text,
    size_t capacity, size_t *length);

#ifdef __cplusplus
}
#endif
#undef CLEARTTY_EMBED_API
#endif
