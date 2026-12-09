#ifndef CLEARTTY_RENDER_REQUEST_H
#define CLEARTTY_RENDER_REQUEST_H

#include <cleartty/render_pipeline.h>
#include <cmeta/interface.h>

typedef struct cleartty_render_ack {
    cleartty_status status;
    uint64_t after_frame;
} cleartty_render_ack;

#define CLEARTTY_RENDER_REQUEST_METHODS(X, I) \
    X(I, R1, cleartty_status, publish, const cleartty_render_change *, change) \
    X(I, R0, cleartty_status, wake, _) \
    X(I, R0, bool, cancel, _) \
    X(I, R1, cleartty_status, wait, cleartty_render_ack *, out) \
    X(I, V1, void, quiesce, const cleartty_render_change *, change)
CMETA_INTERFACE(cleartty_render_request_backend, CLEARTTY_RENDER_REQUEST_METHODS);

/* Single GUI controller; initialize source/layout before worker launch, active
 * false. Source is borrowed, not owned. Native ACK serializes access to the
 * worker's active backend. Serialize with frame requests, stop and destroy;
 * callbacks cannot reenter any of those native operations. No live state copies.
 * The provider and old/new IOs, contexts and code outlive the entire drive.
 * publish copies the request into one bounded slot; failure retains no borrow.
 * cancel returns true ONLY after atomically retiring an untaken slot. wait
 * returns OK with an ACK (including error ACKs); transport failure returns its
 * status without publishing out. quiesce must stop/join before returning or
 * terminate; wake both old/new wait sources if execution may have switched them.
 * quiesce never frees caller-owned dependencies. */
typedef struct cleartty_render_requests {
    cleartty_termio *source;
    bool layout, active;
} cleartty_render_requests;

/* Admits all methods and cleartty_render_change_validate before callbacks. Reentry
 * rejects INVALID_STATE. Copies change for the entire drive. Success commits
 * source/layout and publishes out_after_frame, which is the PRE-apply frame
 * count, not a presentation ACK. Outputs/state facts stay unchanged on failure.
 * A wake error cancels only an untaken request, otherwise quiesces. Wait/ACK
 * errors quiesce before return. Original operation error survives cleanup;
 * no retry, rollback or output commit after failure. No allocation or queue.
 * Example: execute(&r, native_port, &active, &change, &seq); then wait_presented.
 */
cleartty_status cleartty_render_request_execute(cleartty_render_requests *state,
    cleartty_render_request_backend backend, const cleartty_render_thread_backend *active,
    const cleartty_render_change *change, uint64_t *out_after_frame);

#endif
