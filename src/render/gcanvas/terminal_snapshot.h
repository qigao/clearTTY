#ifndef CLEARTTY_GCANVAS_TERMINAL_SNAPSHOT_H
#define CLEARTTY_GCANVAS_TERMINAL_SNAPSHOT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct gty_render_state;

typedef struct canvas_cursor {
    uint32_t row, col;
    int visible;
} canvas_cursor;

typedef void (*canvas_cell_fn)(void *context, uint32_t row, uint32_t col,
    uint32_t foreground, uint32_t background, const uint32_t *text, size_t length);

typedef enum canvas_cell_pass {
    GTY_CANVAS_ALL_BACKGROUNDS, GTY_CANVAS_DEFAULT_BACKGROUNDS,
    GTY_CANVAS_EXPLICIT_BACKGROUNDS, GTY_CANVAS_TEXT
} canvas_cell_pass;

/* NULL text denotes a background pass. A text view borrows the immutable
 * snapshot through its callback only. */
const char *canvas_visit_snapshot(const struct gty_render_state *snapshot,
    canvas_cell_pass pass, canvas_cell_fn cell, void *context, canvas_cursor *cursor);

#ifdef __cplusplus
}
#endif

#endif
