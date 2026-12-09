#ifndef CLEARTTY_RENDER_BACKEND_H
#define CLEARTTY_RENDER_BACKEND_H

#include <cleartty/render.h>

typedef struct cleartty_render_thread_backend {
    cleartty_render_backend frame;
    /* Borrowed only for this synchronous call; count is bounded by rows*cols. */
    cleartty_status (*upload_cells)(void *context, const cleartty_cell_text *cells,
                               size_t count);
    /* Optional affinity hooks; both execute only on the render thread. */
    cleartty_status (*thread_enter)(void *context);
    void (*thread_exit)(void *context);
    /* Optional error query after the legacy void submit/present callbacks. */
    cleartty_status (*frame_status)(void *context);
    /* Optional shaping seam; default is the headless codepoint cell builder. */
    cleartty_status (*build_row)(void *context, const cleartty_render_state *state,
                            uint32_t row, cleartty_cell_text *cells,
                            size_t capacity, size_t *out_count);
    cleartty_status (*upload_snapshot)(void *context, const cleartty_render_state *state);
    /* Optional in-place grid resize on the render owner. Retains the initialized
     * context/font; dimensions are already committed in termio. Failure stops
     * rendering and thread_exit releases the backend. No implicit fallback. */
    cleartty_status (*resize)(void *context, uint32_t cols, uint32_t rows);
    /* Optional prepared-resource update, retaining this initialized context.
     * candidate is exclusively borrowed for this call; adapter defines copy/move
     * semantics. On success candidate callbacks replace the table, with its
     * frame.context remapped to the retained active context. */
    cleartty_status (*update)(void *context, void *candidate, uint32_t cols, uint32_t rows);
    /* Requested idle redraw delay: 0 waits indefinitely for damage/control;
     * otherwise 1..UINT32_MAX-1 ms. UINT32_MAX is invalid (reserved by wait).
     * Copied with this backend at create/reconfigure/update acknowledgement.
     * Timeout redraws reuse row/glyph uploads; this is not a frame-rate cap. */
    uint32_t idle_frame_interval_ms;
    /* Optional render-owner dynamic deadline. Return 1..UINT32_MAX-1 ms or
     * UINT32_MAX for no deadline; zero is invalid. The earlier deadline wins
     * over idle_frame_interval_ms. No callback after thread_exit. */
    uint32_t (*next_frame_delay)(void *context);
    uint32_t cell_width, cell_height; /* Zero/zero if backend supplies no pixel metrics. */
} cleartty_render_thread_backend;

/* Pure admission of the frame/context and idle-delay contract. Optional hooks
 * are admitted by the operation that requests them; no dependency calls. */
cleartty_status cleartty_render_thread_backend_validate(const cleartty_render_thread_backend *backend);

#endif
