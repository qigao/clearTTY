#ifndef CLEARTTY_TERMIO_POSIX_H
#define CLEARTTY_TERMIO_POSIX_H

#include <cleartty/pty_posix.h>
#include <cleartty/render_state.h>
#include <cleartty/session_options.h>

typedef struct cleartty_posix_termio cleartty_posix_termio;

enum { CLEARTTY_POSIX_TERMIO_QUEUE_BYTES = 65536 };

typedef struct cleartty_posix_termio_tick {
    size_t read_bytes, written_bytes;
    size_t pending_input, pending_replies;
    bool woken, eof, write_closed, resized; /* A changed grid committed this turn. */
    uint32_t delay_ms; /* Next shared terminal timer; UINT32_MAX idle. */
} cleartty_posix_termio_tick;

/* Host-owned serialized runtime. Owns the existing terminal/parser and real PTY,
 * plus two fixed Salts byte rings. No private parser or native worker thread.
 * Launch, pump, sync, resize, wait, stop and destroy require one serialized
 * I/O/lifecycle owner. One external controller may concurrently enqueue input,
 * publish/consume resize, request stop or wake; those calls must pin the owner
 * through return. Launch borrows
 * options only through return and constructs all parser/queue storage before
 * starting the child. Shared Session options require POSIX launch kind.
 * Transcript, baseline colors, cursor and metrics are installed before exec.
 * This host-driven API has no controller clipboard/notification service or
 * negotiated keyboard mode snapshot: enabled OSC52, notifications or Kitty
 * capability require managed cleartty_termio_launch. No silent downgrade. Native PTY launch
 * coordination still applies. No claim of external media or full Session. */
cleartty_status cleartty_posix_termio_launch(stl_allocator allocator,
    const cleartty_session_options *options, cleartty_posix_termio **out);

/* Copies the entire input into a bounded queue, or returns capacity without
 * publishing a prefix. One serialized producer, which may be the I/O owner
 * or a different controller thread. Admission and its stop/error/EOF fence
 * share a short Salts Core mutex; no blocking native read/write/wait under it.
 * Successful nonempty input wakes the owner. A notification failure follows
 * publication, fences further admission, and must not be retried as input.
 * Parser replies use an independent queue, sharing the same native write owner. */
cleartty_status cleartty_posix_termio_enqueue_input(cleartty_posix_termio *io,
    const uint8_t *bytes, size_t length);

/* At most one bounded native read and write per turn. The wait is bounded by
 * caller timeout and the shared terminal timer; idle timeout is a successful
 * empty tick. Service at most one resize request per turn; return promptly
 * after a resize already handled at entry, even for an infinite wait.
 * A partial native write retains its unconsumed span ahead of the
 * other channel. EOF is published once, releases synchronized output, and
 * retains the final screen; later pump returns CLOSED. An admitted stop request
 * is serviced on the I/O owner at turn boundaries (before/after poll, before
 * native write), and returns CLOSED only after native stop succeeds. A turn
 * already in progress may have consumed bytes; CLOSED does not publish a tick.
 * Pending byte counts
 * describe bytes not delivered, including on EOF. Errors fence further I/O and
 * snapshots with the original status; no replay. Output changes only on OK. */
cleartty_status cleartty_posix_termio_pump(cleartty_posix_termio *io, uint32_t timeout_ms,
    cleartty_posix_termio_tick *out_tick);

/* Existing sole-consumer snapshot contract; caller owns the initialized state
 * matching current dimensions. A normal EOF/stop still permits a final snapshot.
 * Resize prepares a reflowed screen before publishing the new grid to the
 * native child. Native resize failure after commit fences further execution. */
cleartty_status cleartty_posix_termio_sync(cleartty_posix_termio *io, cleartty_render_state *state,
    size_t *out_rows);
/* Direct owner operation for a serialized host. Do not mix with a live
 * controller resize transaction; that transaction completes via its ACK. */
cleartty_status cleartty_posix_termio_resize(cleartty_posix_termio *io, uint16_t cols, uint16_t rows);

/* One fixed controller request slot: pending, claimed, or unconsumed ACK.
 * Request copies validated dimensions, allocates a nonzero monotonic token,
 * and wakes the owner. OK means publication only. Full slot -> CAPACITY_EXCEEDED;
 * token exhaustion -> CAPACITY_EXCEEDED. A wake failure fences admission and
 * returns no token; no native resize is executed for that rejected publication.
 * Output token unchanged on error. Same-size request is a successful no-op. */
cleartty_status cleartty_posix_termio_request_resize(cleartty_posix_termio *io,
    uint16_t cols, uint16_t rows, uint64_t *out_token);
/* Nonblocking exact-token ACK consume: TIMEOUT while pending/claimed,
 * INVALID_STATE for empty/stale/wrong token. OK publishes the owner's operation
 * status (including an allocation or native error) and releases the slot.
 * Untaken requests are cancelled with CLOSED on stop/EOF/write-close, or the
 * first failure on error. A claimed request finishes before owner stop; its
 * ACK describes that operation, not a guarantee of a later frame or child
 * redraw. Acknowledged geometry is not reserved against later operations.
 * Outputs unchanged unless ACK consumed. All calls serialize on admission. */
cleartty_status cleartty_posix_termio_take_resize(cleartty_posix_termio *io,
    uint64_t token, cleartty_status *out_result);
cleartty_status cleartty_posix_termio_poll_exit(cleartty_posix_termio *io, uint32_t *out_code);
/* Blocking child wait; drain output first to avoid a full native PTY queue.
 * Unlike stop, this does not signal or terminate the child. */
cleartty_status cleartty_posix_termio_wait(cleartty_posix_termio *io, uint32_t *out_code);

/* Concurrent control publication. Fences further input before waking the
 * owner. Idempotent after successful admission; OK acknowledges publication,
 * not shutdown or join. No controller-side native close/reap. If the pump has
 * already exited on EOF/error, the lifecycle owner still calls stop explicitly.
 * Wake failure is latched; host must establish owner quiescence, never free
 * a borrowed owner. In-flight native work may finish at the next boundary. */
cleartty_status cleartty_posix_termio_request_stop(cleartty_posix_termio *io);
/* Concurrent notification only, not a counted request or a stop acknowledgement. */
cleartty_status cleartty_posix_termio_wake(cleartty_posix_termio *io);
/* Owner-only retirement. Fences admission, discards undelivered work, retains
 * the wake channel. All producer/owner calls must be quiescent and external
 * threads joined before destroy. The host remains responsible for join. */
cleartty_status cleartty_posix_termio_stop(cleartty_posix_termio *io);
void cleartty_posix_termio_destroy(cleartty_posix_termio *io);

#endif
