#ifndef CLEARTTY_RENDER_SCENE_H
#define CLEARTTY_RENDER_SCENE_H

#include <cleartty/render_state.h>
#include <cmeta/interface.h>

typedef struct gty_termio gty_termio;

enum { GTY_RENDER_MAX_PANES = 32, GTY_RENDER_MAX_GRID_CELLS = 1024 * 1024 };

typedef struct gty_render_pane {
    gty_termio *termio;
    uint32_t col, row, cols, rows;
} gty_render_pane;

typedef struct gty_render_layout {
    uint32_t cols, rows, count, focused;
    gty_render_pane panes[GTY_RENDER_MAX_PANES];
} gty_render_layout;

#define GTY_RENDER_SOURCE_METHODS(X, I) \
    X(I, R3, gty_status, dimensions, gty_termio *, io, uint32_t *, rows, uint32_t *, cols) \
    X(I, R3, gty_status, resize, gty_termio *, io, uint16_t, cols, uint16_t, rows) \
    X(I, R3, gty_status, cell_metrics, gty_termio *, io, uint32_t, width, uint32_t, height) \
    X(I, R3, gty_status, sync, gty_termio *, io, gty_render_state *, state, size_t *, copied) \
    X(I, R1, gty_status, end_synchronized_output, gty_termio *, io) \
    X(I, R2, gty_status, rebase_colors, gty_termio *, io, const gty_terminal_colors *, colors)
CMETA_INTERFACE(gty_render_source_backend, GTY_RENDER_SOURCE_METHODS);

/* Exclusive render-owner value, initially {0}; do not copy a live scene. The
 * original provider self/vtable and selected IOs outlive scene destruction.
 * Only pane snapshots are owned here; IO/provider/output destruction is external.
 * Backend sync consumes damage and must produce the exact requested dimensions.
 * end_synchronized_output explicitly ends a held frame before cache replacement,
 * retaining accumulated damage; the pipeline calls it only after admission.
 * rebase_colors copies the new baseline and preserves OSC overrides/text under
 * the IO's lock; no resize, snapshot or retained borrows. Errors propagate.
 * Both operations must not stop input or retain IO/output borrows.
 * No concurrent resize or second damage consumer may use selected IOs. */
typedef struct gty_render_scene {
    gty_render_source_backend backend;
    gty_termio *source;
    gty_render_layout layout;
    gty_render_state *pane_states;
    size_t _pane_state_count, _pane_state_bytes;
    bool failed;
    stl_allocator _allocator; /* Copied for every pane cell/dirty snapshot. */
} gty_render_scene;

/* Pure admission: 1..32 unique, nonoverlapping sources in a positive grid bounded
 * to 4096 per axis and GTY_RENDER_MAX_GRID_CELLS. No dependency calls. */
gty_status gty_render_layout_validate(const gty_render_layout *layout);
/* All six callbacks and non-NULL self/source are required; no IO call/allocation.
 * Required allocator is copied for pane snapshot cell/dirty/grapheme storage.
 * Its context survives all calls and destroy; image payloads are separate.
 * Nonempty scene rejects INVALID_STATE.
 * Example: init(gty_heap_allocator(),&s,port,initial_io). */
gty_status gty_render_scene_init(stl_allocator allocator, gty_render_scene *scene, gty_render_source_backend backend,
                                 gty_termio *source);
/* Clears owned snapshots and binding only; NULL/empty allowed. After execution
 * failure this is the sole permitted operation. Native owner must join first. */
void gty_render_scene_destroy(gty_render_scene *scene);
/* Valid admission precedes mutation. Sizes are queried and resized only when
 * different. On success use a fresh output snapshot of layout.rows/cols. */
gty_status gty_render_scene_set_layout(gty_render_scene *scene, const gty_render_layout *layout);
/* Leaves layout mode; equal source dimensions preserve view/selection. On success
 * use a fresh rows/cols output. Example: select(&s, io, 80, 24). */
gty_status gty_render_scene_select(gty_render_scene *scene, gty_termio *source,
                                   uint16_t cols, uint16_t rows);
/* Single-source only; always calls resize. Zero or >4096 per-axis sizes reject
 * unchanged. The source owns allocation admission; fresh output required. */
gty_status gty_render_scene_resize(gty_render_scene *scene, uint16_t cols, uint16_t rows);
/* Initialized caller-owned output, matching layout dimensions in pane mode.
 * 0/0 metrics mean headless; otherwise both positive. Copied-row count publishes
 * only on OK. Execution failure can leave output partially updated; discard it,
 * stop/join the native worker, then destroy the scene. All execution errors fence
 * the scene; no retry or rollback. Example: sync(&s,&out,8,16,&rows).
 * Admission errors leave scene/output intact; uninitialized/failed => INVALID_STATE. */
gty_status gty_render_scene_sync(gty_render_scene *scene, gty_render_state *output,
                                 uint32_t cell_width, uint32_t cell_height, size_t *out_copied);

#endif
