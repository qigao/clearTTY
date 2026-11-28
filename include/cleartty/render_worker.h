#ifndef CLEARTTY_RENDER_WORKER_H
#define CLEARTTY_RENDER_WORKER_H

#include <cleartty/render_pipeline.h>
#include <cmeta/interface.h>

/* Values published by the native atomic lifecycle word, not another registry. */
typedef enum gty_render_worker_phase {
    GTY_RENDER_WORKER_NEW = 0, GTY_RENDER_WORKER_RUNNING,
    GTY_RENDER_WORKER_STOPPING, GTY_RENDER_WORKER_STOPPED
} gty_render_worker_phase;

typedef struct gty_render_worker_change {
    gty_render_change change;
    uint64_t after_frame; /* Completed native sequence observed before apply. */
} gty_render_worker_change;

#define GTY_RENDER_WORKER_METHODS(X, I) \
    X(I, R0, bool, running, _) \
    X(I, R1, bool, take, gty_render_worker_change *, out) \
    X(I, R2, gty_status, ack, gty_status, status, uint64_t, after_frame) \
    X(I, V0, void, redraw, _) \
    X(I, R0, bool, take_redraw, _) \
    X(I, R1, gty_status, presented, const gty_render_frame_result *, frame) \
    X(I, R1, gty_status, ready, gty_status, status) \
    X(I, R1, gty_status, wait, uint32_t, timeout_ms) \
    X(I, V1, void, fail, gty_status, status) \
    X(I, V2, void, finish, gty_status, startup_status, gty_status, pending_status)
CMETA_INTERFACE(gty_render_worker_backend, GTY_RENDER_WORKER_METHODS);

/* Exclusive worker-owner facts, initially {0}; no live copies or restart. The
 * pipeline/scene and original provider self/table outlive the whole drive and
 * verified native join. ready means successfully published startup success.
 * Native atomics remain the cross-thread lifecycle/request/error facts.
 * take copies ONE claimed slot and its pre-apply sequence; false retains no
 * claim. ack releases that claim even if notification fails. No second take
 * before ACK. All old/new IOs, contexts and callback code stay pinned by the
 * synchronous controller through ACK or join. Callbacks cannot reenter owners.
 * presented publishes completed counters before signalling; ready publishes
 * startup status before signalling. Both return notification errors. wait may
 * return TIMEOUT only for finite timeout_ms. fail records first error without
 * dispatch; finish ends admission with STOPPED after pipeline leave, then
 * publishes startup/pending outcomes without signalling or freeing dependencies.
 * STOPPED does not prove final publication/termination; join does.
 * All waits must also observe native worker termination. */
typedef struct gty_render_worker {
    bool started, ready;
    /* Private drive state. The admitted owner retains these borrows until finish. */
    bool active, busy;
    uint32_t clear_rgba;
    gty_render_pipeline *pipeline;
    gty_render_scene *scene;
    gty_render_worker_backend backend;
} gty_render_worker;

typedef struct gty_render_tick_result {
    bool active; /* false: orderly stop has completed; no next wait. */
    uint32_t delay_ms; /* UINT32_MAX means wait for damage/control indefinitely. */
} gty_render_tick_result;

/* Owner-thread event-loop entry. Same admission, layout and startup protocol as
 * run(), except wait is not required or invoked by the nonblocking drive.
 * The host owns event waiting and wakes, not a second render worker. Retains
 * the original scene, pipeline and port through finish. Entry failure after
 * admission finishes the owner; admission failure leaves it unchanged.
 * All operations execute on the same owner thread, with no reentry. */
gty_status gty_render_worker_start(gty_render_worker *worker,
    gty_render_pipeline *pipeline, gty_render_scene *scene,
    const gty_render_layout *initial_layout, uint32_t clear_rgba,
    gty_render_worker_backend backend);

/* One owner-thread iteration: running check, at most one change/ACK, prepare,
 * consume forced redraw, present/publish and next deadline. Does not wait.
 * The host schedules the returned deadline, calls its redraw port on an actual
 * finite timeout, and wakes for damage/control; it must not busy-poll.
 * A stopped port finishes once and returns active=false. An execution error
 * finishes once and leaves out_result untouched. No callbacks after finish.
 * An invalid/reentrant call does not disturb the admitted drive. */
gty_status gty_render_worker_tick(gty_render_worker *worker, gty_render_tick_result *out_result);

/* End a live drive on its owner thread, with OK for orderly host shutdown or
 * the original host failure (e.g. event-dispatch error). Fences reentry,
 * reports failure before pipeline leave, publishes terminal status once.
 * A finished owner cannot restart or be ended again. */
gty_status gty_render_worker_end(gty_render_worker *worker, gty_status status);

/* Blocking native adapter over start/tick/end. Requires fresh initialized
 * scene/pipeline and every port method (including wait). Invalid
 * admission mutates nothing. Initial layout is copied/validated before callbacks
 * and must match pipeline dimensions. NULL layout announces backend entry;
 * layout announces the first fully published frame. Once admitted, failure is
 * terminal: preserve operation error over notification error, fail before leave,
 * leave exactly once if entered, then finish. Returns the execution status;
 * normal stop returns OK, with INVALID_STATE for unfulfilled startup/pending ACK.
 * Native storage/resources may be retired only after join, not finish alone.
 * Example: run(&worker,&pipeline,&scene,&port_layout,clear,native_port). */
gty_status gty_render_worker_run(gty_render_worker *worker,
    gty_render_pipeline *pipeline, gty_render_scene *scene,
    const gty_render_layout *initial_layout, uint32_t clear_rgba,
    gty_render_worker_backend backend);

#define GTY_RENDER_STOP_METHODS(X, I) \
    X(I, R1, gty_status, fence, gty_render_worker_phase *, previous) \
    X(I, R0, gty_status, wake, _) \
    X(I, R0, gty_status, join, _) \
    X(I, V0, void, retire, _)
CMETA_INTERFACE(gty_render_stop_backend, GTY_RENDER_STOP_METHODS);

/* Single serialized controller, including error quiescence. fence atomically
 * changes RUNNING to STOPPING and returns the original native phase. Wake must
 * cover all pinned old/candidate wait sources. join verifies worker termination
 * (already retired handle => OK); retire closes/nulls the private handle only
 * after join and terminates if retirement fails. No callbacks dispatch/reenter.
 * All methods admitted before fence. RUNNING => wake/join/retire; STOPPED =>
 * join/retire without wake. NEW/STOPPING => INVALID_STATE; unknown => INVALID_DATA.
 * Errors stop later callbacks; no retry, release, rollback or alternate wake.
 * Native void cleanup must terminate if this cannot establish safe quiescence. */
gty_status gty_render_worker_stop(gty_render_stop_backend backend);

#endif
