#ifndef CLEARTTY_RENDER_PIPELINE_H
#define CLEARTTY_RENDER_PIPELINE_H

#include <cleartty/render_backend.h>
#include <cleartty/render_scene.h>
#include <cleartty/render_theme.h>

typedef enum gty_render_change_kind {
    GTY_RENDER_CHANGE_BACKEND = 0,
    GTY_RENDER_CHANGE_SIZE,
    GTY_RENDER_CHANGE_RESOURCES,
    GTY_RENDER_CHANGE_SOURCE,
    GTY_RENDER_CHANGE_LAYOUT,
    GTY_RENDER_CHANGE_LAYOUT_RESOURCES
} gty_render_change_kind;

/* Copied value. Controller pins old/new IOs and contexts through ACK; execution
 * failure requires stop/join before releasing either, even after an error ACK.
 * Selected IO/context and copied callback code remain borrowed through the next
 * successful replacement or stop. In-place candidate context borrows only through
 * ACK; its copied callback code must outlive the retained table. Unused fields
 * have no semantics. cols/rows match layout in either layout mode. Backend is
 * required only for BACKEND/RESOURCES/LAYOUT_RESOURCES. Requests never destroy
 * their dependencies. Optional theme is admitted only for LAYOUT_RESOURCES and
 * covers all visible panes. Its array/IO borrow ends at ACK/quiescence; it is not
 * stored in Scene/Pipeline after apply. No frame publishes between rebases. */
typedef struct gty_render_change {
    gty_render_change_kind kind;
    uint16_t cols, rows;
    gty_termio *source;
    gty_render_layout layout;
    gty_render_thread_backend backend;
    gty_render_theme theme;
} gty_render_change;

/* Pure shared controller/worker admission, no side effects or retained views.
 * Bad input/incompatible candidate => INVALID_ARGUMENT; unsupported mode/hook
 * => INVALID_STATE. The active frame backend must already be admitted. */
gty_status gty_render_change_validate(const gty_render_thread_backend *active,
    bool layout_mode, gty_termio *source, const gty_render_change *change);

/* Pipeline-owned pending metadata; callers do not edit or copy live work. */
typedef struct gty_render_frame_work {
    size_t copied_rows, rows_rebuilt;
    uint32_t glyph_count;
    bool cursor_changed;
} gty_render_frame_work;

typedef struct gty_render_frame_result {
    bool presented;
    size_t rows_rebuilt; /* Native aggregate counts this only when presented. */
} gty_render_frame_result;

/* Exclusive owner of CPU caches and backend entry obligation. Initially {0};
 * never copy a live value. Backend context/code are borrowed, never CPU-freed.
 * Native startup creates this before launch; after launch only the render owner
 * mutates it, through native stop/join. The native ACK serializes controller
 * capability reads. Scene is separate and shares that same execution owner. */
typedef struct gty_render_pipeline {
    gty_render_thread_backend backend;
    gty_render_state state;
    gty_cell_text *row_instances, *frame_instances;
    size_t *row_counts;
    bool entered, failed, started;
    bool frame_prepared;
    gty_render_frame_work frame_work;
    stl_allocator _allocator;
    size_t _cache_bytes[3]; /* Row/frame instances, then row counts; private extents. */
} gty_render_pipeline;

/* Copies the admitted table and allocates the full CPU cache transactionally.
 * Existing owner => INVALID_STATE; arithmetic overflow => CAPACITY_EXCEEDED;
 * allocation failure => OUT_OF_MEMORY. Failure leaves the zero owner unchanged.
 * Required allocator is copied for snapshot cell/dirty/grapheme storage and fixed
 * row/frame caches; its context survives all worker calls and destroy. Image and
 * backend-private allocations are separate. No backend callbacks or allocator
 * substitution. Example: init(gty_heap_allocator(),&p,&backend,24,80). */
gty_status gty_render_pipeline_init(stl_allocator allocator, gty_render_pipeline *pipeline,
    const gty_render_thread_backend *backend, uint32_t rows, uint32_t cols);
/* One initial render-owner call; leave does not authorize restart. An absent
 * affinity hook explicitly requires no entry work.
 * Enter failure fences the pipeline; provider cleans its partial entry itself. */
gty_status gty_render_pipeline_enter(gty_render_pipeline *pipeline);
/* Render-owner only. Admission precedes mutation. Then exit old (replacement
 * only), prepare scene, rebuild CPU cache, resize/update/enter backend. Updates
 * publish the candidate table only on success and retain the active context.
 * Execution error propagates unchanged and fences reuse; scene/backend/cache may
 * already have changed. No rollback/retry. Native ACK follows this return.
 * Example: apply(&p,&scene,&change), then publish its status and frame barrier. */
gty_status gty_render_pipeline_apply(gty_render_pipeline *pipeline,
    gty_render_scene *scene, const gty_render_change *change);
/* Render-owner frame protocol. prepare syncs Scene and rebuilds dirty rows;
 * exactly one present consumes the pending work before another prepare/apply/
 * deadline query. Native forced-redraw consumption belongs BETWEEN these calls.
 * Callbacks borrow cache storage only synchronously and must not reenter stateful
 * pipeline operations or mutate Scene. Call admission rejects unchanged; failures
 * from Scene/build/backend stages fence reuse (including INVALID_ARGUMENT/STATE
 * from a dependency), without retry or rollback.
 * A successful builder count above row capacity => CAPACITY_EXCEEDED before
 * caching/copying/uploading that count. Partial snapshot/rows remain disposable.
 * Example: prepare(&p,&s); force=take_native_force(); present(&p,force,clear,&r). */
gty_status gty_render_pipeline_prepare(gty_render_pipeline *pipeline, gty_render_scene *scene);
/* No work and !force => OK/presented=false, without uploads or frame callbacks.
 * A forced cached frame draws without glyph/snapshot reupload. Upload errors skip
 * submission/status queries; frame_status preserves backend error priority.
 * out_result publishes only on OK. Result describes this frame, not native counts.
 * Native frame counts/cold-start ACK must publish before next_delay. */
gty_status gty_render_pipeline_present(gty_render_pipeline *pipeline, bool force,
    uint32_t clear_rgba, gty_render_frame_result *out_result);
/* Minimum relative idle/image/dynamic delay. Idle0 and UINT32_MAX image/dynamic
 * mean no deadline; dynamic0 is INVALID_STATE and fences execution. No clock or
 * wait here. out_ms publishes only on OK; query once after present/skip. */
gty_status gty_render_pipeline_next_delay(gty_render_pipeline *pipeline, uint32_t *out_ms);

/* Exactly one exit for an entered backend, including after execution failure.
 * Render owner only, before join. Discards pending unpresented work; initial
 * entry cannot restart. Does not release CPU storage or IOs. */
void gty_render_pipeline_leave(gty_render_pipeline *pipeline);
/* NULL/empty allowed. After verified native join, releases CPU owners only.
 * An entered pipeline is an invariant violation: abort, never free live state. */
void gty_render_pipeline_destroy(gty_render_pipeline *pipeline);

#endif
