#ifndef CLEARTTY_RENDER_SCENE_H
#define CLEARTTY_RENDER_SCENE_H

#include <cleartty/render_state.h>
#include <cmeta/interface.h>

typedef struct cleartty_termio cleartty_termio;

enum { CLEARTTY_RENDER_MAX_PANES = 32, CLEARTTY_RENDER_MAX_GRID_CELLS = 1024 * 1024 };

typedef struct cleartty_render_pane {
    cleartty_termio *termio;
    uint32_t col, row, cols, rows;
} cleartty_render_pane;

typedef struct cleartty_render_layout {
    uint32_t cols, rows, count, focused;
    cleartty_render_pane panes[CLEARTTY_RENDER_MAX_PANES];
} cleartty_render_layout;

#define CLEARTTY_RENDER_SOURCE_METHODS(X, I) \
    X(I, R3, cleartty_status, dimensions, cleartty_termio *, io, uint32_t *, rows, uint32_t *, cols) \
    X(I, R3, cleartty_status, resize, cleartty_termio *, io, uint16_t, cols, uint16_t, rows) \
    X(I, R3, cleartty_status, cell_metrics, cleartty_termio *, io, uint32_t, width, uint32_t, height) \
    X(I, R3, cleartty_status, sync, cleartty_termio *, io, cleartty_render_state *, state, size_t *, copied) \
    X(I, R1, cleartty_status, end_synchronized_output, cleartty_termio *, io) \
    X(I, R2, cleartty_status, rebase_colors, cleartty_termio *, io, const cleartty_terminal_colors *, colors)
CMETA_INTERFACE(cleartty_render_source_backend, CLEARTTY_RENDER_SOURCE_METHODS);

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
typedef struct cleartty_render_scene {
    cleartty_render_source_backend backend;
    cleartty_termio *source;
    cleartty_render_layout layout;
    cleartty_render_state *pane_states;
    size_t _pane_state_count, _pane_state_bytes;
    bool failed;
    stl_allocator _allocator; /* Copied for every pane cell/dirty snapshot. */
} cleartty_render_scene;

/* Pure admission: 1..32 unique, nonoverlapping sources in a positive grid bounded
 * to 4096 per axis and CLEARTTY_RENDER_MAX_GRID_CELLS. No dependency calls. */
cleartty_status cleartty_render_layout_validate(const cleartty_render_layout *layout);
/* All six callbacks and non-NULL self/source are required; no IO call/allocation.
 * Required allocator is copied for pane snapshot cell/dirty/grapheme storage.
 * Its context survives all calls and destroy; image payloads are separate.
 * Nonempty scene rejects INVALID_STATE.
 * Example: init(cleartty_heap_allocator(),&s,port,initial_io). */
cleartty_status cleartty_render_scene_init(stl_allocator allocator, cleartty_render_scene *scene, cleartty_render_source_backend backend,
                                 cleartty_termio *source);
/* Clears owned snapshots and binding only; NULL/empty allowed. After execution
 * failure this is the sole permitted operation. Native owner must join first. */
void cleartty_render_scene_destroy(cleartty_render_scene *scene);
/* Valid admission precedes mutation. Sizes are queried and resized only when
 * different. On success use a fresh output snapshot of layout.rows/cols. */
cleartty_status cleartty_render_scene_set_layout(cleartty_render_scene *scene, const cleartty_render_layout *layout);
/* Leaves layout mode; equal source dimensions preserve view/selection. On success
 * use a fresh rows/cols output. Example: select(&s, io, 80, 24). */
cleartty_status cleartty_render_scene_select(cleartty_render_scene *scene, cleartty_termio *source,
                                   uint16_t cols, uint16_t rows);
/* Single-source only; always calls resize. Zero or >4096 per-axis sizes reject
 * unchanged. The source owns allocation admission; fresh output required. */
cleartty_status cleartty_render_scene_resize(cleartty_render_scene *scene, uint16_t cols, uint16_t rows);
/* Initialized caller-owned output, matching layout dimensions in pane mode.
 * 0/0 metrics mean headless; otherwise both positive. Copied-row count publishes
 * only on OK. Execution failure can leave output partially updated; discard it,
 * stop/join the native worker, then destroy the scene. All execution errors fence
 * the scene; no retry or rollback. Example: sync(&s,&out,8,16,&rows).
 * Admission errors leave scene/output intact; uninitialized/failed => INVALID_STATE. */
cleartty_status cleartty_render_scene_sync(cleartty_render_scene *scene, cleartty_render_state *output,
                                 uint32_t cell_width, uint32_t cell_height, size_t *out_copied);

#endif
