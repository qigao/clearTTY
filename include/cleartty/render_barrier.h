#ifndef CLEARTTY_RENDER_BARRIER_H
#define CLEARTTY_RENDER_BARRIER_H

#include <cleartty/render_worker.h>

/* Ordered scalar reads from native atomic facts, not a coherent owner snapshot.
 * Observed completed frames take priority over later failure/phase observations.
 * No IO/context/handle borrow or destruction authority is carried in this value. */
typedef struct cleartty_render_observation {
    uint64_t frames;
    cleartty_status failure;
    cleartty_render_worker_phase phase;
} cleartty_render_observation;

#define CLEARTTY_RENDER_BARRIER_METHODS(X, I) \
    X(I, R1, cleartty_status, observe, cleartty_render_observation *, out) \
    X(I, R1, cleartty_status, clock, uint64_t *, out_ms) \
    X(I, R1, cleartty_status, wait, uint32_t, timeout_ms)
CMETA_INTERFACE(cleartty_render_barrier_backend, CLEARTTY_RENDER_BARRIER_METHODS);

#define CLEARTTY_RENDER_REDRAW_METHODS(X, I) \
    X(I, R1, cleartty_status, observe, cleartty_render_observation *, out) \
    X(I, V0, void, publish, _) \
    X(I, R0, cleartty_status, wake, _)
CMETA_INTERFACE(cleartty_render_redraw_backend, CLEARTTY_RENDER_REDRAW_METHODS);

/* One serialized GUI controller; original provider self/table and native owners
 * outlive the call. Callbacks cannot dispatch, reenter, mutate controller facts
 * or retire handles. observe publishes out only on OK. clock is monotonic uint64
 * milliseconds; wait observes event AND worker termination. OK means re-observe,
 * TIMEOUT means the requested finite wait expired. Other errors pass unchanged.
 * All methods are required/admitted before callbacks, even for infinite/zero.
 * One checked deadline; backward clock => INVALID_DATA, overflow =>
 * CAPACITY_EXCEEDED. UINT32_MAX => infinite/no clock; infinite TIMEOUT =>
 * INVALID_STATE. Zero polls once. frames > after_frame => OK before failure/phase
 * checks. Otherwise original failure wins; STOPPED/NEW => INVALID_STATE,
 * unknown => INVALID_DATA; RUNNING/STOPPING may wait. Native timeout returns
 * immediately with no final observation. No retry/restart of an error, alternate
 * wait, deadline reset, join or ownership release. Example: wait(port,seq,2000). */
cleartty_status cleartty_render_barrier_wait(cleartty_render_barrier_backend backend,
    uint64_t after_frame, uint32_t timeout_ms);

/* Same controller/provider lifetime and admission contract. Requires healthy
 * RUNNING before publishing redraw and waking. Failure/new/stopping/stopped
 * rejects without redraw/wake/output mutation; unknown phase => INVALID_DATA.
 * Wake failure propagates and preserves output; the already published redraw
 * remains, with no rollback/retry. Existing dependencies stay borrowed until
 * successful stop/join. On success publish the observed pre-redraw frame count.
 * Example: request(port,&seq); barrier_wait(wait_port,seq,2000). */
cleartty_status cleartty_render_redraw_request(cleartty_render_redraw_backend backend,
    uint64_t *out_after_frame);

#endif
