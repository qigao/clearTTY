#ifndef CLEARTTY_TERMIO_POSIX_H
#define CLEARTTY_TERMIO_POSIX_H

#include <cleartty/pty_posix.h>
#include <cleartty/render_state.h>

typedef struct gty_posix_termio gty_posix_termio;

enum { GTY_POSIX_TERMIO_QUEUE_BYTES = 65536 };
typedef struct gty_posix_termio_options {
    gty_posix_pty_options process;
    uint32_t history_rows;
    uint32_t cell_width, cell_height;
} gty_posix_termio_options;

typedef struct gty_posix_termio_tick {
    size_t read_bytes, written_bytes;
    size_t pending_input, pending_replies;
    bool woken, eof, write_closed;
    uint32_t delay_ms; /* Next shared terminal timer; UINT32_MAX idle. */
} gty_posix_termio_tick;

/* Host-owned serialized runtime. Owns the existing terminal/parser and real PTY,
 * plus two fixed Salts byte rings. No private parser or native worker thread.
 * All operations except wake require the same exclusive owner. Launch borrows
 * options only through return and constructs all parser/queue storage before
 * starting the child. Native PTY launch coordination still applies. No claim
 * of keyboard extension, clipboard, external media or complete Session ABI. */
gty_status gty_posix_termio_launch(stl_allocator allocator,
    const gty_posix_termio_options *options, gty_posix_termio **out);

/* Copies the entire input into a bounded queue, or returns capacity without
 * publishing a prefix. The caller drives pump; no synchronous child write.
 * Parser replies use an independent queue, sharing the same native write owner. */
gty_status gty_posix_termio_enqueue_input(gty_posix_termio *io,
    const uint8_t *bytes, size_t length);

/* At most one bounded native read and write per turn. The wait is bounded by
 * caller timeout and the shared terminal timer; idle timeout is a successful
 * empty tick. A partial native write retains its unconsumed span ahead of the
 * other channel. EOF is published once, releases synchronized output, and
 * retains the final screen; later pump returns CLOSED. Pending byte counts
 * describe bytes not delivered, including on EOF. Errors fence further I/O and
 * snapshots with the original status; no replay. Output changes only on OK. */
gty_status gty_posix_termio_pump(gty_posix_termio *io, uint32_t timeout_ms,
    gty_posix_termio_tick *out_tick);

/* Existing sole-consumer snapshot contract; caller owns the initialized state
 * matching current dimensions. A normal EOF/stop still permits a final snapshot.
 * Resize prepares a reflowed screen before publishing the new grid to the
 * native child. Native resize failure after commit fences further execution. */
gty_status gty_posix_termio_sync(gty_posix_termio *io, gty_render_state *state,
    size_t *out_rows);
gty_status gty_posix_termio_resize(gty_posix_termio *io, uint16_t cols, uint16_t rows);
gty_status gty_posix_termio_poll_exit(gty_posix_termio *io, uint32_t *out_code);
/* Blocking child wait; drain output first to avoid a full native PTY queue.
 * Unlike stop, this does not signal or terminate the child. */
gty_status gty_posix_termio_wait(gty_posix_termio *io, uint32_t *out_code);

/* The only concurrent operation. Same pinned lifetime as native PTY wake;
 * request/control publication belongs to the external host. Stop is serialized
 * and discards undelivered queues, but retains the native wake until destruction.
 * The host must quiesce any external producers/owner before destroy. */
gty_status gty_posix_termio_wake(gty_posix_termio *io);
gty_status gty_posix_termio_stop(gty_posix_termio *io);
void gty_posix_termio_destroy(gty_posix_termio *io);

#endif
