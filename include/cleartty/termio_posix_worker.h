#ifndef CLEARTTY_TERMIO_POSIX_WORKER_H
#define CLEARTTY_TERMIO_POSIX_WORKER_H

#include <cleartty/termio_posix.h>

/* The POSIX managed worker is this platform's concrete native TermIO
 * identity, also used by the existing shared RenderSource ABI. */
typedef struct gty_termio gty_posix_termio_worker;

/* Managed variant of the existing host-driven PosixTermIO. Owns exactly one
 * Salts Core thread and one PosixTermIO. Launch/allocator/PTY coordination
 * requirements are unchanged. The selected allocator context must survive
 * join and destroy and support any concurrent use by other owners.
 * All public calls belong to one serialized controller, never the worker.
 * No raw underlying TermIO or Screen borrow escapes the service.
 * Launch publishes only after thread creation; failure retires unpublished
 * resources. A successful launch is not a child-ready or first-frame ACK. */
gty_status gty_posix_termio_worker_launch(stl_allocator allocator,
    const gty_session_options *options, gty_posix_termio_worker **out);
gty_status gty_posix_termio_worker_enqueue_input(gty_posix_termio_worker *worker,
    const uint8_t *bytes, size_t length);

/* Synchronous exact operation ACK using the existing bounded resize slot.
 * The controller waits for owner publication, never runs live native resize.
 * Returns the operation status, not a child redraw/frame ACK. No polling. */
gty_status gty_posix_termio_worker_resize(gty_posix_termio_worker *worker,
    uint16_t cols, uint16_t rows);

/* One synchronous borrowed snapshot request. The initialized caller-owned
 * state and its allocator stay pinned until return; do not access them
 * concurrently. The sole worker calls the existing sync operation. After
 * terminal completion, verified join transfers the owner and permits a
 * final snapshot. Errors preserve the existing snapshot contract. */
gty_status gty_posix_termio_worker_sync(gty_posix_termio_worker *worker,
    gty_render_state *state, size_t *out_rows);

/* Wait for a new owner activity sequence (initial cursor 0): actual native
 * output, changed geometry, shared Screen timer/generation change or explicit
 * composition update. Retained-model changes after join also publish activity. This
 * is a coalescing notification, not a frame ACK or a guarantee of visible
 * damage. A snapshot request alone does not publish activity. If a newer
 * sequence already exists, return immediately; after clean completion with
 * no newer sequence return CLOSED, or the original execution error.
 * One serialized controller; indefinite wait, no polling or lost wake.
 * Output changes only on OK. Do not pass a future sequence. */
gty_status gty_posix_termio_worker_wait_activity(gty_posix_termio_worker *worker,
    uint64_t after, uint64_t *out_sequence);

/* One coalesced, level-triggered activity/completion notification. The
 * sequence is the latest observed owner activity, not a frame count.
 * finished identifies worker completion (not necessarily child exit);
 * execution is meaningful on completion. The terminal event is published
 * even when no output or geometry changed. */
typedef struct gty_posix_termio_notification {
    uint64_t sequence;
    bool finished;
    gty_status execution;
} gty_posix_termio_notification;

/* Borrow the read descriptor for native poll/select/kqueue/epoll registration.
 * Do not read, write, duplicate, close or change its flags. Keep the worker
 * pinned and deregister before destroy; stop/join alone retain the descriptor.
 * Only the serialized controller consumes notifications. */
gty_status gty_posix_termio_worker_activity_fd(gty_posix_termio_worker *worker,
    int *out_fd);

/* Wait and consume one latest notification. timeout_ms=0 is nonblocking;
 * UINT32_MAX waits indefinitely. Finite waits use one monotonic poll budget.
 * A producer racing with consumption either belongs to this snapshot or
 * leaves the descriptor readable again. Return TIMEOUT while active and idle,
 * CLOSED when finished and idle, or the transport
 * failure. OK may carry an execution error in the terminal event. Outputs
 * unchanged on non-OK. A later retained-model update can rearm the latch even
 * after terminal completion. Existing wait_activity observes the same sequence
 * without consuming this native notification. */
gty_status gty_posix_termio_worker_wait_notification(gty_posix_termio_worker *worker,
    uint32_t timeout_ms, gty_posix_termio_notification *out);

/* Observe worker completion independently of child exit. Poll is nonblocking;
 * TIMEOUT means active. Join waits for EOF, requested stop or execution error,
 * never signals a child and may block until completion; do not use join as
 * cancellation. Both publish execution status (including parser errors) only
 * on OK; clean EOF/stop is execution OK. Join itself is idempotent. */
gty_status gty_posix_termio_worker_poll(gty_posix_termio_worker *worker,
    gty_status *out_execution);
gty_status gty_posix_termio_worker_join(gty_posix_termio_worker *worker,
    gty_status *out_execution);

/* Native child observation is allowed only after verified worker join.
 * EOF/worker completion does not necessarily mean that the child has exited.
 * Wait is explicit and can block; for a natural exit wait before stop. */
gty_status gty_posix_termio_worker_poll_exit(gty_posix_termio_worker *worker,
    uint32_t *out_code);
gty_status gty_posix_termio_worker_wait_exit(gty_posix_termio_worker *worker,
    uint32_t *out_code);

/* Fence input, publish one stop request, wake and join the live owner. If the
 * owner has already completed at EOF/error, retire on the transferred owner
 * after join. Stop returns retirement status, not the first execution error
 * (retained by poll/join). Failed notification/join/retirement fences reuse
 * and never permits freeing a borrowed owner. No retry or forced thread
 * cancellation. Destroy requires successful stop, otherwise terminates. */
gty_status gty_posix_termio_worker_stop(gty_posix_termio_worker *worker);
void gty_posix_termio_worker_destroy(gty_posix_termio_worker *worker);

#endif
