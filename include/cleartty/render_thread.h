#ifndef CLEARTTY_RENDER_THREAD_H
#define CLEARTTY_RENDER_THREAD_H

#include <cleartty/render_backend.h>
#include <cleartty/render_scene.h>
#include <cleartty/render_theme.h>
#include <cleartty/termio.h>
#include <stddef.h>
#include <stdint.h>

typedef struct cleartty_render_thread cleartty_render_thread;
typedef struct cleartty_render_thread_stats {
    uint64_t wake_count; /* Damage/control event wakes; excludes idle expirations. */
    uint64_t frames_presented;
    uint64_t rows_rebuilt;
} cleartty_render_thread_stats;

/*
 * termio must outlive the worker. Backend context is borrowed until successful
 * reconfiguration or stop. The worker exclusively owns its snapshot/cell cache.
 * Required allocator is copied for worker metadata, fixed caches and snapshot
 * cell/dirty/grapheme storage; its context survives join AND destroy. Callbacks execute
 * on controller and worker (serialized for this owner); a context shared with
 * other workers/controllers must synchronize itself. Image/backend
 * payloads are separately allocated. Allocation errors propagate without retry.
 */
cleartty_status cleartty_render_thread_create(stl_allocator allocator, cleartty_termio *termio,
                                    const cleartty_render_thread_backend *backend,
                                    uint32_t clear_rgba,
                                    cleartty_render_thread **out_thread);
/* Start directly with a complete composite layout, before backend entry or any
 * screen-damage consumption. Layout is copied synchronously; every termio and
 * backend context outlives the worker. No other render consumer or independent
 * resize may use those termios. Uses set_layout validation and normal sizing;
 * matching dimensions preserve view/selection. Malformed input mutates no
 * dependency. Success waits through backend entry and the first complete frame;
 * cold initialization has no live-resize deadline. Any initialization/frame
 * failure joins before returning. Non-NULL output is
 * cleared on failure after valid admission.
 * Example: create_layout(cleartty_heap_allocator(),&layout,&backend,clear,&worker). */
cleartty_status cleartty_render_thread_create_layout(stl_allocator allocator, const cleartty_render_layout *layout,
    const cleartty_render_thread_backend *backend,uint32_t clear_rgba,cleartty_render_thread **out_thread);

/* Synchronous single-controller reconfiguration; serialize with request/stop/
 * destroy and never call from a backend callback. Keeps the OS worker alive.
 * On that worker: exits old backend, resizes termio, rebuilds fixed caches, then
 * enters the copied new backend. Neither context nor termio may be destroyed or
 * independently resized during this call. New context is borrowed through stop
 * or the next successful reconfigure; old context is released before return.
 * Invalid arguments leave everything intact. A published execution/completion
 * failure stops and joins before return (termio may already have resized).
 * An untaken request cancelled after wake failure retains the existing backend;
 * stop/join it before releasing old dependencies. A taken request preserves the
 * wake error and joins, even if it committed before the error was observed.
 * The candidate context is released on failure. No rollback/retry of a failed resize.
 * out_after_frame changes only on success; use wait_presented for the new surface:
 * reconfigure(t, cols, rows, &b, &seq); wait_presented(t, seq, timeout_ms).
 * One bounded request slot; caller blocks for acknowledgement, no queued growth.
 */
cleartty_status cleartty_render_thread_reconfigure(cleartty_render_thread *thread,
                                        uint16_t cols, uint16_t rows,
                                        const cleartty_render_thread_backend *backend,
                                        uint64_t *out_after_frame);

/* Same single-controller, failure and frame-barrier contract as reconfigure,
 * but retains the active backend and calls its resize hook without exit/enter.
 * Requires that hook; unsupported/stopped returns INVALID_STATE before mutation.
 * Zero/out-of-range dimensions or NULL output return INVALID_ARGUMENT unchanged.
 * On published execution/completion failure the worker joins before return.
 * Example: cleartty_render_thread_resize(t, 120, 40, &seq), then wait_presented.
 */
cleartty_status cleartty_render_thread_resize(cleartty_render_thread *thread, uint16_t cols, uint16_t rows,
                                   uint64_t *out_after_frame);

/* Selects a different retained terminal on the same worker/backend/context.
 * Same controller/acknowledgement/frame/failure contract as resize. Both old
 * and candidate termio must stay alive and exclude independent resize until
 * acknowledgement; candidate stays borrowed through the next switch/stop.
 * At matching dimensions its history/view/selection is preserved. Otherwise
 * it is resized using normal clipping/live-bottom semantics before a fresh
 * full snapshot. Inactive termios may keep their own reader/writer running.
 * Requires resize hook. NULL/same terminal or invalid dimensions/output reject
 * unchanged; published execution/completion failure joins before return. After
 * untaken cancellation stop/join before releasing the old terminal. No second concurrent consumer of screen damage.
 * In layout mode, selecting even the focused source explicitly leaves layout mode.
 * Example: select_terminal(t, next, 80, 24, &seq); wait_presented(t, seq, ms). */
cleartty_status cleartty_render_thread_select_terminal(cleartty_render_thread *thread, cleartty_termio *termio,
                                            uint16_t cols, uint16_t rows,
                                            uint64_t *out_after_frame);

/* Copied single-controller layout, 1..4 nonoverlapping visible retained sources,
 * unique termios, positive rectangles within a <=4096 x4096 grid, <=1M cells.
 * Same ACK/frame/failure/borrow protocol as select_terminal, for ALL old/new sources.
 * Resizes sources only when dimensions differ; fresh snapshots preserve clean data.
 * candidate may be NULL (retained backend resize) or a compatible CPU resource
 * candidate (same update protocol as update), atomically committed with layout.
 * Invalid admission leaves layout/output intact. Published execution/completion
 * failure joins; untaken cancellation still requires stop/join of the old sources. Legacy resize/reconfigure/update reject
 * layout mode; select_terminal explicitly returns to single-source mode.
 * Example: set_layout(t,&two_panes,NULL,&seq); wait_presented(t,seq,ms). */
cleartty_status cleartty_render_thread_set_layout(cleartty_render_thread *thread, const cleartty_render_layout *layout,
                                       const cleartty_render_thread_backend *candidate, uint64_t *out_after_frame);
/* Layout+resource+theme transaction on the same render owner. Requires candidate
 * and a nonempty theme covering every visible source once, plus hidden Sessions
 * owned by the caller. Pure admission precedes native publication. Scene/cache/
 * backend resource preparation precedes any color rebase; no frame occurs until
 * all sources commit. Source/OS execution failure fences and joins as above;
 * it may have changed baselines and does not promise rollback. Array and every
 * IO stay pinned through this synchronous call; successful ACK or failure
 * quiescence ends the array borrow (retained visible IOs keep normal layout life).
 * Success updates margin clear color, preserves OSC overrides, and releases held
 * output. out_after_frame changes only on OK. Example: set_layout_theme(t,&l,
 * &candidate,&theme,&seq), then wait_presented(t,seq,ms). */
cleartty_status cleartty_render_thread_set_layout_theme(cleartty_render_thread *thread, const cleartty_render_layout *layout,
    const cleartty_render_thread_backend *candidate, const cleartty_render_theme *theme, uint64_t *out_after_frame);

/* Same controller/acknowledgement/frame/failure contract as resize. Updates the
 * active context from a prepared candidate without exit/enter. Requires an update
 * hook and the identical hook in candidate; contexts must differ. Unsupported
 * returns INVALID_STATE; malformed/incompatible candidate returns INVALID_ARGUMENT.
 * candidate context is borrowed only until return; candidate callback code must
 * outlive the retained backend. Resource transfer semantics belong to the hook.
 * Published execution/completion failure joins before return; untaken cancellation
 * still requires stop/join before destroying active resources. Termio may have resized. out_after_frame changes only on success.
 * Example: update(t, cols, rows, &candidate_backend, &seq), then wait_presented.
 */
cleartty_status cleartty_render_thread_update(cleartty_render_thread *thread, uint16_t cols, uint16_t rows,
                                   const cleartty_render_thread_backend *candidate,
                                   uint64_t *out_after_frame);

/* Requests presentation and returns the last completed frame sequence.
 * A failed worker returns its original error; a normally stopped worker returns
 * INVALID_STATE. A recorded failure rejects even before native stop publication.
 * Any failure preserves out_after_frame. Wake failure may leave redraw published;
 * stop/join before releasing existing dependencies. No rollback/restart/retry. */
cleartty_status cleartty_render_thread_request_frame(cleartty_render_thread *thread,
                                           uint64_t *out_after_frame);

/* Waits until frames_presented is greater than after_frame. Observed completion
 * wins over later worker failure/stop; otherwise the original worker error wins.
 * timeout_ms=0 polls, UINT32_MAX waits indefinitely. One monotonic finite budget;
 * clock/deadline overflow fails CAPACITY_EXCEEDED, backward clock INVALID_DATA.
 * Native timeout returns TIMEOUT without a final observation. Event/worker wakes
 * re-observe without resetting the budget. Does not join or release borrows. */
cleartty_status cleartty_render_thread_wait_presented(cleartty_render_thread *thread,
                                            uint64_t after_frame,
                                            uint32_t timeout_ms);
cleartty_status cleartty_render_thread_last_status(cleartty_render_thread *thread);
cleartty_status cleartty_render_thread_get_stats(cleartty_render_thread *thread,
                                       cleartty_render_thread_stats *out_stats);

/* Stop is idempotent after a successful join and must run before destroying
 * borrowed dependencies. Wake/join errors propagate; no dependency may be
 * released on error. Private-handle retirement failure terminates. */
cleartty_status cleartty_render_thread_stop(cleartty_render_thread *thread);
/* Synchronous stop/join before releasing worker storage. Terminates if stop
 * fails; freeing memory still borrowed by a worker is never an error recovery. */
void cleartty_render_thread_destroy(cleartty_render_thread *thread);

#endif
