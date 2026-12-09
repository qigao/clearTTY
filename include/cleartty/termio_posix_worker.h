#ifndef CLEARTTY_TERMIO_POSIX_WORKER_H
#define CLEARTTY_TERMIO_POSIX_WORKER_H

#include <cleartty/termio_posix.h>
#include <cleartty/termio.h>

/* The managed POSIX owner is the actual cleartty_termio from termio.h. Launch,
 * enqueue, resize, sync, stop and destroy use that single native API.
 * Exactly one Salts Core thread owns the host-driven PosixTermIO. All calls
 * belong to one serialized controller; no raw Screen or I/O owner escapes.
 * Selected allocator context/code survive join and destroy and must support
 * concurrent use by other owners. Resize and snapshot calls acknowledge the
 * actual owner operation, never a child redraw or visible frame. */
/* Wait for a new owner activity sequence (initial cursor 0): actual native
 * output, changed geometry, shared Screen timer/generation change or explicit
 * composition update. Retained-model changes after join also publish activity. This
 * is a coalescing notification, not a frame ACK or a guarantee of visible
 * damage. A snapshot request alone does not publish activity. If a newer
 * sequence already exists, return immediately; after clean completion with
 * no newer sequence return CLOSED, or the original execution error.
 * One serialized controller; indefinite wait, no polling or lost wake.
 * Output changes only on OK. Do not pass a future sequence. */
cleartty_status cleartty_posix_termio_worker_wait_activity(cleartty_termio *worker,
    uint64_t after, uint64_t *out_sequence);

/* One coalesced, level-triggered activity/completion notification. The
 * sequence is the latest observed owner activity, not a frame count.
 * finished identifies worker completion (not necessarily child exit);
 * execution is meaningful on completion. The terminal event is published
 * even when no output or geometry changed. */
typedef struct cleartty_posix_termio_notification {
    uint64_t sequence;
    bool finished;
    cleartty_status execution;
} cleartty_posix_termio_notification;

/* Borrow the read descriptor for native poll/select/kqueue/epoll registration.
 * Do not read, write, duplicate, close or change its flags. Keep the worker
 * pinned and deregister before destroy; stop/join alone retain the descriptor.
 * Only the serialized controller consumes notifications. */
cleartty_status cleartty_posix_termio_worker_activity_fd(cleartty_termio *worker,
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
cleartty_status cleartty_posix_termio_worker_wait_notification(cleartty_termio *worker,
    uint32_t timeout_ms, cleartty_posix_termio_notification *out);

/* Observe worker completion independently of child exit. Poll is nonblocking;
 * TIMEOUT means active. Join waits for EOF, requested stop or execution error,
 * never signals a child and may block until completion; do not use join as
 * cancellation. Both publish execution status (including parser errors) only
 * on OK; clean EOF/stop is execution OK. Join itself is idempotent. */
cleartty_status cleartty_posix_termio_worker_poll(cleartty_termio *worker,
    cleartty_status *out_execution);
cleartty_status cleartty_posix_termio_worker_join(cleartty_termio *worker,
    cleartty_status *out_execution);

/* Use cleartty_termio_poll_exit (termio.h) for root-child observation while the
 * worker runs or after completion. Poll does not reap. The explicit wait
 * below still requires verified join and can block; for a natural exit wait
 * before stop. EOF/worker completion need not mean root exit. */
cleartty_status cleartty_posix_termio_worker_wait_exit(cleartty_termio *worker,
    uint32_t *out_code);

#endif
