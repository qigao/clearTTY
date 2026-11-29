#include <cleartty/render_source_posix.h>
#include <cleartty/termio.h>
#include <cleartty/terminal.h>
#include "../../common/owned_bytes_internal.h"
#include "posix_io_internal.h"
#include "../link_current_internal.h"
#include "../../term/navigation_owner_internal.h"
#include "../../term/preedit_owner_internal.h"
#include "../../term/clipboard_owner_internal.h"
#include "../../term/notification_owner_internal.h"

#include <cstl/vec_alloc.h>
#include <queue/ring_buffer_spsc.h>
#include <threads/threads.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

enum { GTY_POSIX_TERMIO_CHUNK = 16384 };
typedef enum resize_phase {
    RESIZE_EMPTY, RESIZE_PENDING, RESIZE_CLAIMED, RESIZE_ACK
} resize_phase;

struct gty_posix_termio {
    stl_allocator allocator;
    gty_terminal terminal;
    gty_selection_owner selected;
    gty_preedit *preedit;
    gty_clipboard_owner clipboard;
    gty_notification_owner notices;
    uint64_t screen_namespace; /* Nonzero, replacement only, never wraps. */
    char title[GTY_VT_MAX_TITLE_BYTES + 1u];
    size_t title_length;
    uint64_t title_generation;
    gty_posix_pty *pty;
    vec_alloc_t *ring_controls;
    ring_spsc_t *input, *replies;
    uint8_t input_storage[GTY_POSIX_TERMIO_QUEUE_BYTES];
    uint8_t reply_storage[GTY_POSIX_TERMIO_QUEUE_BYTES];
    ring_spsc_t *active_write;
    size_t active_remaining;
    bool prefer_input, eof, write_closed, stopped;
    gty_status failure, retirement_status; /* Sole I/O owner. */
    /* Short publication critical section only. No poll, wait/reap, parser,
     * snapshot or allocator callback runs with this lock held. */
    mtx_t admission_lock;
    gty_status admission_status; /* OK, CLOSED or first published error. */
    bool stop_requested;
    resize_phase resize_phase;
    uint64_t resize_token;
    uint16_t resize_cols, resize_rows;
    gty_status resize_result;
};

static void lock_admission(gty_posix_termio *io) {
    if (mtx_lock(&io->admission_lock) != thrd_success) abort();
}
static void unlock_admission(gty_posix_termio *io) {
    if (mtx_unlock(&io->admission_lock) != thrd_success) abort();
}
/* Admission lock held. A claimed operation is exclusively owned by the
 * pump; never cancel it or overwrite an already published ACK. */
static void cancel_pending_resize(gty_posix_termio *io, gty_status status) {
    if (io->resize_phase == RESIZE_PENDING) {
        io->resize_result = status;
        io->resize_phase = RESIZE_ACK;
    }
}
static void fence_input(gty_posix_termio *io) {
    lock_admission(io);
    if (io->admission_status == GTY_OK) io->admission_status = GTY_CLOSED;
    cancel_pending_resize(io, io->admission_status);
    unlock_admission(io);
}

/* Called after publication while admission is serialized. A failed wake
 * cannot undo already copied input or a stop request. Retain the first
 * error; the controller must arrange owner quiescence before destruction. */
static gty_status notify_owner(gty_posix_termio *io) {
    gty_status status = gty_posix_pty_wake(io->pty);
    if (status != GTY_OK) {
        if (io->admission_status == GTY_OK || io->admission_status == GTY_CLOSED)
            io->admission_status = status;
        cancel_pending_resize(io, io->admission_status);
    }
    return status;
}

static gty_status enqueue(ring_spsc_t *ring, const uint8_t *bytes, size_t length) {
    if (length == 0u) return GTY_OK;
    if (length >= GTY_POSIX_TERMIO_QUEUE_BYTES) return GTY_CAPACITY_EXCEEDED;
    uint8_t *span = ring_spsc_write_acquire(ring, length);
    if (span == NULL) return GTY_CAPACITY_EXCEEDED;
    memcpy(span, bytes, length);
    ring_spsc_write_release(ring, length);
    return GTY_OK;
}

static gty_status reply(void *context, const uint8_t *bytes, size_t length) {
    gty_posix_termio *io = context;
    if (io->write_closed) return GTY_CLOSED;
    return enqueue(io->replies, bytes, length);
}

/* Same copied title contract as the Windows reader; no retained parser view. */
static gty_status title_changed(void *context, const uint8_t *bytes, size_t length) {
    gty_posix_termio *io = context;
    if (length > GTY_VT_MAX_TITLE_BYTES) return GTY_INVALID_DATA;
    if (io->title_generation != 0u && io->title_length == length &&
        memcmp(io->title, bytes, length) == 0) return GTY_OK;
    if (io->title_generation == UINT64_MAX) return GTY_CAPACITY_EXCEEDED;
    memcpy(io->title, bytes, length);
    io->title[length] = '\0';
    io->title_length = length;
    ++io->title_generation;
    return GTY_OK;
}

static gty_status advance(gty_posix_termio *io, uint32_t *out_delay) {
    uint64_t ms;
    const gty_status status = clock_ms(&ms);
    return status == GTY_OK ? gty_terminal_advance_time(&io->terminal, ms, out_delay) : status;
}

static gty_status fail(gty_posix_termio *io, gty_status status) {
    lock_admission(io);
    if (io->failure == GTY_OK) {
        io->failure = io->admission_status != GTY_OK && io->admission_status != GTY_CLOSED
            ? io->admission_status : status;
    }
    io->admission_status = io->failure;
    cancel_pending_resize(io, io->failure);
    unlock_admission(io);
    (void)gty_screen_set_synchronized_output(&io->terminal.screen, false);
    return io->failure;
}

static gty_status resize_owner(gty_posix_termio *io, uint16_t cols, uint16_t rows);

/* Only the I/O owner executes the request. Claim under admission, execute
 * outside it, publish one exact result; stop has priority over untaken work.
 * At most one resize per pump, even if the controller consumes its ACK and
 * immediately posts another. Recheck the stop/error fence after execution. */
static gty_status service_control(gty_posix_termio *io, bool *serviced, bool *resized) {
    for (;;) {
        lock_admission(io);
        const gty_status status = io->admission_status;
        const bool stop = io->stop_requested;
        const bool claim = status == GTY_OK && !stop && !*serviced &&
            io->resize_phase == RESIZE_PENDING;
        const uint16_t cols = io->resize_cols, rows = io->resize_rows;
        if (claim) io->resize_phase = RESIZE_CLAIMED;
        unlock_admission(io);
        if (status != GTY_OK && status != GTY_CLOSED) return fail(io, status);
        if (stop) {
            const gty_status retired = gty_posix_termio_stop(io);
            return retired == GTY_OK ? GTY_CLOSED : fail(io, retired);
        }
        if (!claim) return GTY_OK;
        *serviced = true;
        const bool changed = io->terminal.screen.cols != cols || io->terminal.screen.rows != rows;
        const gty_status applied = resize_owner(io, cols, rows);
        lock_admission(io);
        if (io->resize_phase != RESIZE_CLAIMED) abort();
        io->resize_result = applied;
        io->resize_phase = RESIZE_ACK;
        unlock_admission(io);
        if (applied == GTY_OK) *resized = changed;
        if (io->failure != GTY_OK) return io->failure;
        /* Precommit resize failure is an error ACK, not a failed pump. */
    }
}

static gty_status clipboard_enqueue(void *context, const gty_osc52_request *request) {
    gty_posix_termio *io = context;
    return gty_clipboard_owner_enqueue(&io->clipboard, io->allocator, request);
}

static gty_status notification_enqueue(void *context, const gty_notification *value) {
    gty_posix_termio *io = context;
    /* A native read already publishes owner activity, even for OSC-only
     * batches that never dirty the Screen. No second notification FD. */
    return gty_notification_owner_enqueue(&io->notices, value);
}

static gty_status validate_posix_launch(const gty_session_options *options, bool managed) {
    const gty_status status = gty_session_options_validate(options);
    if (status != GTY_OK) return status;
    if (options->launch_kind != GTY_SESSION_LAUNCH_POSIX) return GTY_INVALID_ARGUMENT;
    /* The host-driven pump does not expose the managed Session services or
     * negotiated keyboard mode snapshot. Do not advertise those capabilities. */
    if (!managed && (options->clipboard_permissions != 0u || options->keyboard_protocol ||
        options->notifications.desktop || options->notifications.command_finished != GTY_NOTIFICATION_NEVER))
        return GTY_INVALID_STATE;
    return GTY_OK;
}

/* Both public launch entries admit their supported policy before allocation. */
static gty_status launch_owner(stl_allocator allocator,
    const gty_session_options *options, gty_posix_termio **out) {
    *out = NULL;
    void *storage = NULL;
    size_t bytes;
    gty_status status = gty_array_allocate(allocator, 1u, sizeof(gty_posix_termio),
        &storage, &bytes);
    if (status != GTY_OK) return status;
    gty_posix_termio *io = storage;
    io->allocator = allocator;
    const int lock_status = mtx_init(&io->admission_lock, mtx_plain);
    if (lock_status != thrd_success) {
        allocator.deallocate(allocator.context, storage, bytes);
        return lock_status == thrd_nomem ? GTY_OUT_OF_MEMORY : GTY_DEPENDENCY_ERROR;
    }
    status = gty_terminal_init_transcript(allocator, &io->terminal,
        options->rows, options->cols, options->history_rows, options->transcript, options->colors);
    if (status != GTY_OK) goto cleanup;
    io->screen_namespace = 1u;
    io->terminal.screen.initial_cursor_style = options->cursor_style;
    io->terminal.screen.cursor_style = options->cursor_style;
    io->terminal.screen.cell_width = options->cell_width;
    io->terminal.screen.cell_height = options->cell_height;
    status = gty_preedit_create(allocator, &io->preedit);
    if (status != GTY_OK) goto cleanup_terminal;
    stl_status ring_status = vec_alloc_new_bytes(sizeof(ring_spsc_t), _Alignof(ring_spsc_t),
        2u, &allocator, &io->ring_controls);
    if (ring_status == STL_OK) ring_status = vec_alloc_resize(io->ring_controls, 2u);
    if (ring_status != STL_OK) {
        status = gty_allocation_status(ring_status);
        goto cleanup_terminal;
    }
    io->input = vec_alloc_at(io->ring_controls, 0u);
    io->replies = vec_alloc_at(io->ring_controls, 1u);
    if (!ring_spsc_init(io->input, io->input_storage, sizeof(io->input_storage)) ||
        !ring_spsc_init(io->replies, io->reply_storage, sizeof(io->reply_storage))) {
        status = GTY_DEPENDENCY_ERROR;
        goto cleanup_terminal;
    }
    if (options->notifications.desktop || options->notifications.command_finished != GTY_NOTIFICATION_NEVER) {
        status = gty_notification_owner_init(&io->notices, allocator);
        if (status != GTY_OK) goto cleanup_terminal;
    }
    status = gty_vt_parser_set_reply(&io->terminal.parser, io, reply);
    if (status == GTY_OK && options->keyboard_protocol)
        status = gty_vt_parser_enable_keyboard(&io->terminal.parser);
    if (status == GTY_OK)
        status = gty_vt_parser_set_title(&io->terminal.parser, io, title_changed);
    if (status == GTY_OK)
        status = gty_vt_parser_set_clipboard(&io->terminal.parser, options->clipboard_permissions, io, clipboard_enqueue);
    if (status == GTY_OK)
        status = gty_vt_parser_set_notification(&io->terminal.parser, options->notifications, io, notification_enqueue);
    if (status != GTY_OK) goto cleanup_terminal;
    /* A Session directory is a bounded view, not necessarily a C string.
     * Copy once into the selected allocator before native launch. */
    gty_owned_bytes directory = {0};
    if (options->directory.len != 0u)
        status = gty_owned_bytes_copy(allocator, options->directory,
            GTY_SESSION_MAX_DIRECTORY_BYTES, &directory);
    if (status == GTY_OK) {
        const gty_posix_pty_options process = {
            options->cols, options->rows, options->posix.executable,
            options->posix.argv, options->posix.envp, directory.bytes.data
        };
        status = gty_posix_pty_launch(allocator, &process, &io->pty);
    }
    gty_owned_bytes_destroy(&directory);
    if (status != GTY_OK) goto cleanup_terminal;
    *out = io;
    return GTY_OK;

cleanup_terminal:
    gty_notification_owner_discard(&io->notices, allocator);
    vec_alloc_destroy(io->ring_controls);
    gty_preedit_destroy(io->preedit);
    gty_terminal_destroy(&io->terminal);
cleanup:
    mtx_destroy(&io->admission_lock);
    allocator.deallocate(allocator.context, storage, bytes);
    return status;
}

gty_status gty_posix_termio_launch(stl_allocator allocator,
    const gty_session_options *options, gty_posix_termio **out) {
    if (!gty_allocator_valid(allocator) || out == NULL) return GTY_INVALID_ARGUMENT;
    const gty_status admission = validate_posix_launch(options, false);
    return admission == GTY_OK ? launch_owner(allocator, options, out) : admission;
}

gty_status gty_posix_termio_enqueue_input(gty_posix_termio *io,
    const uint8_t *bytes, size_t length) {
    if (io == NULL || (length != 0u && bytes == NULL)) return GTY_INVALID_ARGUMENT;
    lock_admission(io);
    gty_status status = io->admission_status;
    if (status == GTY_OK) {
        status = enqueue(io->input, bytes, length);
        if (status == GTY_OK && length != 0u) status = notify_owner(io);
    }
    unlock_admission(io);
    return status;
}

gty_status gty_posix_termio_request_resize(gty_posix_termio *io,
    uint16_t cols, uint16_t rows, uint64_t *out_token) {
    if (io == NULL || out_token == NULL || cols == 0u || rows == 0u ||
        cols > GTY_MAX_SCREEN_COLS || rows > GTY_MAX_SCREEN_ROWS)
        return GTY_INVALID_ARGUMENT;
    lock_admission(io);
    gty_status status = io->admission_status;
    if (status == GTY_OK) {
        if (io->resize_phase != RESIZE_EMPTY || io->resize_token == UINT64_MAX) {
            status = GTY_CAPACITY_EXCEEDED;
        } else {
            ++io->resize_token;
            io->resize_cols = cols;
            io->resize_rows = rows;
            io->resize_phase = RESIZE_PENDING;
            status = notify_owner(io);
            if (status == GTY_OK) *out_token = io->resize_token;
            else io->resize_phase = RESIZE_EMPTY; /* No token was published. */
        }
    }
    unlock_admission(io);
    return status;
}

gty_status gty_posix_termio_take_resize(gty_posix_termio *io,
    uint64_t token, gty_status *out_result) {
    if (io == NULL || token == 0u || out_result == NULL) return GTY_INVALID_ARGUMENT;
    lock_admission(io);
    gty_status status = GTY_INVALID_STATE;
    if (io->resize_phase != RESIZE_EMPTY && token == io->resize_token) {
        status = GTY_TIMEOUT;
        if (io->resize_phase == RESIZE_ACK) {
            *out_result = io->resize_result;
            io->resize_phase = RESIZE_EMPTY;
            status = GTY_OK;
        }
    }
    unlock_admission(io);
    return status;
}

/* Admission lock held. Managed shutdown may publish its distinct stop even
 * after an input/resize notification error, without replaying that operation
 * or replacing its first error. The controller never closes the live PTY. */
static gty_status publish_stop_locked(gty_posix_termio *io) {
    if (io->stop_requested) return GTY_OK;
    io->stop_requested = true;
    if (io->admission_status == GTY_OK) io->admission_status = GTY_CLOSED;
    const gty_status status = notify_owner(io);
    cancel_pending_resize(io, io->admission_status);
    return status;
}

gty_status gty_posix_termio_request_stop(gty_posix_termio *io) {
    if (io == NULL) return GTY_INVALID_ARGUMENT;
    lock_admission(io);
    gty_status status = io->admission_status;
    if (status == GTY_OK || status == GTY_CLOSED)
        status = publish_stop_locked(io);
    unlock_admission(io);
    return status;
}

/* The initially claimed contiguous span is the arbitration boundary. Partial
 * writes consume exactly the reported bytes; no other channel can interrupt
 * that span, even if the parser enqueues replies while it is outstanding. */
static gty_status flush_one(gty_posix_termio *io, size_t *out_written) {
    size_t available = 0u;
    const uint8_t *span;
    if (io->active_write == NULL) {
        ring_spsc_t *first = io->prefer_input ? io->input : io->replies;
        ring_spsc_t *second = io->prefer_input ? io->replies : io->input;
        span = ring_spsc_read_acquire(first, &available);
        if (available == 0u) {
            first = second;
            span = ring_spsc_read_acquire(first, &available);
        }
        if (available == 0u) return GTY_OK;
        io->active_write = first;
        io->active_remaining = available;
    } else {
        span = ring_spsc_read_acquire(io->active_write, &available);
        if (available < io->active_remaining) return GTY_INVALID_DATA;
    }
    size_t count = io->active_remaining;
    if (count > GTY_POSIX_TERMIO_CHUNK) count = GTY_POSIX_TERMIO_CHUNK;
    size_t written;
    gty_status status = gty_posix_pty_write(io->pty, span, count, &written);
    if (status == GTY_TIMEOUT) return GTY_OK;
    if (status == GTY_CLOSED) {
        io->write_closed = true;
        fence_input(io);
        return GTY_OK;
    }
    if (status != GTY_OK) return status;
    if (written == 0u || written > count) return GTY_INVALID_DATA;
    ring_spsc_read_release(io->active_write, written);
    io->active_remaining -= written;
    if (io->active_remaining == 0u) {
        io->prefer_input = io->active_write == io->replies;
        io->active_write = NULL;
    }
    *out_written = written;
    return GTY_OK;
}

gty_status gty_posix_termio_pump(gty_posix_termio *io, uint32_t timeout_ms,
    gty_posix_termio_tick *out_tick) {
    if (io == NULL || out_tick == NULL) return GTY_INVALID_ARGUMENT;
    if (io->failure != GTY_OK) return io->failure;
    if (io->stopped) return GTY_CLOSED;
    bool resize_serviced = false;
    gty_posix_termio_tick tick = {0};
    gty_status status = service_control(io, &resize_serviced, &tick.resized);
    if (status != GTY_OK) return status;
    if (io->eof) return GTY_CLOSED;
    status = advance(io, &tick.delay_ms);
    if (status != GTY_OK) return fail(io, status);
    unsigned events = GTY_POSIX_PTY_READ | GTY_POSIX_PTY_WAKE;
    if (!io->write_closed &&
        (ring_spsc_read_available(io->input) != 0u ||
         ring_spsc_read_available(io->replies) != 0u))
        events |= GTY_POSIX_PTY_WRITE;
    const uint32_t wait = resize_serviced ? 0u :
        (tick.delay_ms < timeout_ms ? tick.delay_ms : timeout_ms);
    unsigned ready = 0u;
    status = gty_posix_pty_poll(io->pty, events, wait, &ready);
    if (status != GTY_OK && status != GTY_TIMEOUT) return fail(io, status);
    status = service_control(io, &resize_serviced, &tick.resized);
    if (status != GTY_OK) return status;
    status = advance(io, &tick.delay_ms);
    if (status != GTY_OK) return fail(io, status);
    tick.woken = (ready & GTY_POSIX_PTY_WAKE) != 0u;
    if ((ready & GTY_POSIX_PTY_READ) != 0u) {
        uint8_t bytes[GTY_POSIX_TERMIO_CHUNK];
        status = gty_posix_pty_read(io->pty, bytes, sizeof(bytes), &tick.read_bytes);
        if (status == GTY_CLOSED) {
            io->eof = true;
            io->write_closed = true;
            fence_input(io);
            status = gty_screen_set_synchronized_output(&io->terminal.screen, false);
        } else if (status == GTY_OK) {
            const uint64_t generation = io->terminal.screen.generation;
            status = gty_terminal_feed(&io->terminal, bytes, tick.read_bytes);
            if ((io->selected.selection.active || io->selected.selection_dragging) &&
                generation != io->terminal.screen.generation)
                gty_selection_owner_revalidate(&io->selected, &io->terminal.screen);
        } else if (status == GTY_TIMEOUT) status = GTY_OK;
        if (status != GTY_OK) return fail(io, status);
    }
    status = service_control(io, &resize_serviced, &tick.resized);
    if (status != GTY_OK) return status;
    if (!io->write_closed && (ready & GTY_POSIX_PTY_WRITE) != 0u) {
        status = flush_one(io, &tick.written_bytes);
        if (status != GTY_OK) return fail(io, status);
    }
    status = advance(io, &tick.delay_ms);
    if (status != GTY_OK) return fail(io, status);
    tick.pending_input = ring_spsc_read_available(io->input);
    tick.pending_replies = ring_spsc_read_available(io->replies);
    tick.eof = io->eof;
    tick.write_closed = io->write_closed;
    *out_tick = tick;
    return GTY_OK;
}

gty_status gty_posix_termio_sync(gty_posix_termio *io, gty_render_state *state,
    size_t *out_rows) {
    if (io == NULL || state == NULL || out_rows == NULL) return GTY_INVALID_ARGUMENT;
    if (io->failure != GTY_OK) return io->failure;
    uint32_t delay;
    gty_status status = advance(io, &delay);
    if (status != GTY_OK) return fail(io, status);
    status = gty_render_state_sync(state, &io->terminal.screen, out_rows);
    if (status == GTY_OK && !gty_screen_synchronized_output(&io->terminal.screen))
        gty_selection_owner_overlay(&io->selected, &io->terminal.screen, state);
    if (status == GTY_OK)
        status = gty_preedit_owner_overlay(io->preedit, &io->terminal.screen, state, out_rows);
    return status;
}

static gty_status resize_owner(gty_posix_termio *io, uint16_t cols, uint16_t rows) {
    if (cols == 0u || rows == 0u || cols > GTY_MAX_SCREEN_COLS || rows > GTY_MAX_SCREEN_ROWS)
        return GTY_INVALID_ARGUMENT;
    if (io->failure != GTY_OK) return io->failure;
    if (io->stopped || io->eof) return GTY_CLOSED;
    gty_screen *screen = &io->terminal.screen;
    if (screen->cols == cols && screen->rows == rows) return GTY_OK;
    if (io->screen_namespace == UINT64_MAX) return GTY_CAPACITY_EXCEEDED;
    gty_screen candidate;
    gty_status status = gty_screen_init_with_history(io->allocator, &candidate, rows, cols,
        screen->history_capacity);
    if (status != GTY_OK) return status;
    status = gty_screen_copy_reflowed(screen, &candidate);
    if (status != GTY_OK) { gty_screen_destroy(&candidate); return status; }
    gty_screen previous = *screen;
    *screen = candidate;
    ++io->screen_namespace;
    gty_selection_owner_forget(&io->selected);
    status = gty_posix_pty_resize(io->pty, cols, rows);
    gty_screen_destroy(&previous);
    return status == GTY_OK ? GTY_OK : fail(io, status);
}

gty_status gty_posix_termio_resize(gty_posix_termio *io, uint16_t cols, uint16_t rows) {
    if (io == NULL) return GTY_INVALID_ARGUMENT;
    lock_admission(io);
    const bool idle = io->resize_phase == RESIZE_EMPTY;
    const gty_status status = io->admission_status;
    unlock_admission(io);
    if (status != GTY_OK) return status;
    if (!idle) return GTY_INVALID_STATE;
    return resize_owner(io, cols, rows);
}

gty_status gty_posix_termio_poll_exit(gty_posix_termio *io, uint32_t *out_code) {
    if (io == NULL) return GTY_INVALID_ARGUMENT;
    return gty_posix_pty_poll_exit(io->pty, out_code);
}
gty_status gty_posix_termio_wait(gty_posix_termio *io, uint32_t *out_code) {
    if (io == NULL) return GTY_INVALID_ARGUMENT;
    return gty_posix_pty_wait(io->pty, out_code);
}
gty_status gty_posix_termio_wake(gty_posix_termio *io) {
    if (io == NULL) return GTY_INVALID_ARGUMENT;
    return gty_posix_pty_wake(io->pty);
}
gty_status gty_posix_termio_stop(gty_posix_termio *io) {
    if (io == NULL) return GTY_INVALID_ARGUMENT;
    if (io->retirement_status != GTY_OK) return io->retirement_status;
    if (io->stopped) return GTY_OK;
    lock_admission(io);
    io->stop_requested = true;
    if (io->admission_status == GTY_OK) io->admission_status = GTY_CLOSED;
    cancel_pending_resize(io, io->admission_status);
    unlock_admission(io);
    gty_status status = gty_posix_pty_close(io->pty);
    if (status == GTY_OK)
        status = gty_screen_set_synchronized_output(&io->terminal.screen, false);
    if (status != GTY_OK) {
        io->retirement_status = status;
        (void)fail(io, status);
        return status;
    }
    io->stopped = true;
    return GTY_OK;
}
void gty_posix_termio_destroy(gty_posix_termio *io) {
    if (io == NULL) return;
    const gty_status status = gty_posix_termio_stop(io);
    if (status != GTY_OK) {
        fprintf(stderr, "ClearTTY POSIX TermIO: destroy cannot retire PTY, status=%d, first_error=%d\n",
            (int)status, (int)io->failure);
        abort();
    }
    gty_posix_pty_destroy(io->pty);
    gty_clipboard_owner_discard(&io->clipboard, io->allocator);
    gty_notification_owner_discard(&io->notices, io->allocator);
    vec_alloc_destroy(io->ring_controls);
    gty_preedit_destroy(io->preedit);
    gty_terminal_destroy(&io->terminal);
    mtx_destroy(&io->admission_lock);
    stl_allocator allocator = io->allocator;
    allocator.deallocate(allocator.context, io, sizeof(*io));
}


/* One synchronous terminal-owner request, borrowed only through its ACK.
 * Resize retains its existing exact-token mailbox. No raw Screen escapes. */
typedef enum worker_request_kind {
    WORKER_RENDER_DIMENSIONS, WORKER_RENDER_METRICS, WORKER_RENDER_SYNC,
    WORKER_RENDER_RELEASE, WORKER_RENDER_REBASE,
    WORKER_HISTORY, WORKER_SCROLL, WORKER_TRANSCRIPT, WORKER_INPUT_MODES,
    WORKER_TITLE, WORKER_DIRECTORY, WORKER_PROGRESS, WORKER_PASTE,
    WORKER_COPY_TEXT, WORKER_CURSOR, WORKER_COPY_HYPERLINK,
    WORKER_LINKS_SNAPSHOT, WORKER_LINK_CURRENT,
    WORKER_SELECTION_BEGIN, WORKER_SELECTION_EXTEND, WORKER_SELECTION_END,
    WORKER_SELECTION_CLEAR, WORKER_SELECTION_GET, WORKER_SELECTION_COPY,
    WORKER_FIND, WORKER_SHELL_ACTION, WORKER_BROWSE, WORKER_REGEX_CAPTURE, WORKER_REGEX_CURRENT,
    WORKER_PREEDIT, WORKER_IME_CURSOR, WORKER_POLL_EXIT,
    WORKER_CLIPBOARD_TAKE, WORKER_CLIPBOARD_FINISH, WORKER_NOTIFICATION
} worker_request_kind;
typedef struct worker_request {
    worker_request_kind kind;
    uint32_t width, height;
    gty_render_state *snapshot;
    const gty_terminal_colors *colors;
    uint32_t rows, cols;
    size_t copied;
    int64_t scroll;
    stl_allocator allocator;
    size_t maximum;
    gty_owned_bytes *transcript;
    gty_history_info *history;
    gty_vt_input_modes *modes;
    gty_shell_directory *directory;
    gty_progress *progress;
    gty_notification *notice;
    char *title;
    size_t title_capacity, title_length;
    uint64_t title_generation;
    bool title_reported;
    const uint8_t *input;
    size_t input_length;
    uint32_t row, col;
    char *destination;
    size_t capacity, *out_length;
    uint64_t *out_generation;
    const gty_link_snapshot *links;
    gty_link_snapshot **out_links;
    size_t link_index;
    bool *out_current;
    gty_selection_unit unit;
    bool finish, strict, *out_flag;
    gty_selection *out_selection;
    const uint32_t *query;
    size_t query_length;
    bool regex, backwards, restart, shell_output;
    gty_search_match *out_match;
    const gty_browse_request *browse;
    gty_browse_state *out_browse;
    gty_regex_capture_request *regex_capture;
    gty_regex_current_request *regex_current;
    vstr preedit_text;
    const uint8_t *attributes;
    size_t units, caret;
    uint32_t *exit_code;
    const gty_clipboard_message *clipboard_message;
    gty_status clipboard_status;
    gty_status status;
} worker_request;

/* Managed service over the same owner pump. The gate protects published
 * worker completion and one synchronous terminal-state borrow. Never hold it
 * across the pump, request execution, child wait or thread join. The only
 * nested lock order is controller gate -> TermIO admission. */
struct gty_termio {
    stl_allocator allocator;
    gty_posix_termio *io;
    mtx_t gate;
    cnd_t changed;
    thrd_t thread;
    bool finished, joined;
    int event[2]; /* Stable from launch through join; gate protects the latch. */
    bool notification_pending;
    uint64_t activity;
    gty_status execution, shutdown_failure;
    worker_request *request;
};

static void worker_lock(gty_termio *worker) {
    if (mtx_lock(&worker->gate) != thrd_success) abort();
}
static void worker_unlock(gty_termio *worker) {
    if (mtx_unlock(&worker->gate) != thrd_success) abort();
}
static void worker_changed(gty_termio *worker) {
    if (cnd_broadcast(&worker->changed) != thrd_success) abort();
}
static void worker_wait_changed(gty_termio *worker) {
    if (cnd_wait(&worker->changed, &worker->gate) != thrd_success) abort();
}

/* Gate held. The pipe is a binary latch, not an event queue. Only this
 * service writes/reads it, and the borrowed descriptor is poll-only.
 * A broken private descriptor is an ownership invariant violation, not
 * permission to leave a GUI waiter blocked with a false success. */
static void worker_notify(gty_termio *worker) {
    if (worker->notification_pending) return;
    const uint8_t byte = 1u;
    ssize_t count;
    do { count = write(worker->event[1], &byte, 1u); } while (count < 0 && errno == EINTR);
    if (count != 1) {
        const int error = errno;
        fprintf(stderr, "ClearTTY POSIX worker: notification write returned %ld, errno=%d\n",
            (long)count, error);
        abort();
    }
    worker->notification_pending = true;
}

/* Gate held. This counter cannot alias a previous observation. */
static void worker_activity(gty_termio *worker) {
    if (worker->activity == UINT64_MAX) abort();
    ++worker->activity;
    worker_notify(worker);
}

/* Owner snapshots bracketed mode and commits a complete paste claim.
 * The serialized controller is waiting for this request, so no competing
 * producer can use the input ring. The admission fence is still authoritative. */
static gty_status enqueue_paste_owner(gty_posix_termio *io, const uint8_t *bytes, size_t length) {
    static const uint8_t prefix[] = "\x1b[200~", suffix[] = "\x1b[201~";
    lock_admission(io);
    gty_status status = io->admission_status;
    if (status == GTY_OK && length != 0u) {
        const bool bracketed = io->terminal.screen.input_modes.bracketed_paste;
        const size_t framing = bracketed ? sizeof(prefix) + sizeof(suffix) - 2u : 0u;
        if (length >= GTY_POSIX_TERMIO_QUEUE_BYTES ||
            framing >= GTY_POSIX_TERMIO_QUEUE_BYTES - length) {
            status = GTY_CAPACITY_EXCEEDED;
        } else {
            const size_t total = length + framing;
            uint8_t *span = ring_spsc_write_acquire(io->input, total);
            if (span == NULL) status = GTY_CAPACITY_EXCEEDED;
            else {
                if (bracketed) {
                    memcpy(span, prefix, sizeof(prefix) - 1u);
                    memcpy(span + sizeof(prefix) - 1u, bytes, length);
                    memcpy(span + sizeof(prefix) - 1u + length, suffix, sizeof(suffix) - 1u);
                } else memcpy(span, bytes, length);
                ring_spsc_write_release(io->input, total);
                /* The owner is already awake; its next pump will observe input. */
            }
        }
    }
    unlock_admission(io);
    return status;
}

/* Count and copy through the existing bounded Screen transcript exporter.
 * Output is owned by the exact selected destination allocator. */
static gty_status copy_transcript_owner(const gty_screen *screen, stl_allocator allocator,
    size_t maximum, gty_owned_bytes *out) {
    size_t length = 0u;
    gty_owned_bytes text = {0};
    gty_status status = gty_screen_copy_transcript(screen, NULL, 0u, &length);
    if (status == GTY_CAPACITY_EXCEEDED) {
        status = gty_owned_bytes_allocate(allocator, length, maximum, &text);
        if (status == GTY_OK)
            status = gty_screen_copy_transcript(screen, (char *)text.bytes.data, length + 1u, &length);
    }
    if (status == GTY_OK) *out = text;
    else gty_owned_bytes_destroy(&text);
    return status;
}

/* Sole terminal owner, also after verified native join. These are actual
 * shared Screen operations, not cached GUI values or optional stubs. */
static gty_status execute_worker_request(gty_posix_termio *io, worker_request *request) {
    /* Root exit observation belongs to lifecycle, not the terminal-data
     * error fence. It never consumes output or retires the group. */
    if (request->kind == WORKER_POLL_EXIT)
        return gty_posix_termio_poll_exit(io, request->exit_code);
    /* Release the controller's active record even if parsing failed during
     * its synchronous host callback. Preserve the first native error. */
    if (request->kind == WORKER_CLIPBOARD_FINISH) {
        gty_clipboard_owner_finish(&io->clipboard, io->allocator);
        if (io->failure != GTY_OK) return io->failure;
        if (request->clipboard_status != GTY_OK && !io->eof)
            return fail(io, request->clipboard_status);
        return request->clipboard_status;
    }
    if (io->failure != GTY_OK) return io->failure;
    gty_screen *screen = &io->terminal.screen;
    switch (request->kind) {
    case WORKER_RENDER_DIMENSIONS:
        request->rows = screen->rows;
        request->cols = screen->cols;
        return GTY_OK;
    case WORKER_RENDER_METRICS:
        if (request->width == screen->cell_width && request->height == screen->cell_height)
            return GTY_OK;
        {
            const gty_status status = gty_screen_set_synchronized_output(screen, false);
            if (status != GTY_OK) return status;
        }
        screen->cell_width = request->width;
        screen->cell_height = request->height;
        gty_screen_mark_all_dirty(screen);
        return GTY_OK;
    case WORKER_RENDER_SYNC:
        return gty_posix_termio_sync(io, request->snapshot, &request->copied);
    case WORKER_RENDER_RELEASE:
        return gty_screen_set_synchronized_output(screen, false);
    case WORKER_RENDER_REBASE:
        return gty_screen_rebase_colors(screen, request->colors);
    case WORKER_HISTORY:
        *request->history = screen->alternate_active ? (gty_history_info){0} :
            (gty_history_info){screen->history_count, screen->history_capacity, screen->view_offset};
        return GTY_OK;
    case WORKER_SCROLL:
        (void)gty_screen_scroll_view(screen, request->scroll);
        return GTY_OK;
    case WORKER_TRANSCRIPT:
        return copy_transcript_owner(screen, request->allocator, request->maximum, request->transcript);
    case WORKER_INPUT_MODES:
        return gty_screen_input_modes(screen, request->modes);
    case WORKER_TITLE:
        request->title_length = io->title_length;
        request->title_generation = io->title_generation;
        request->title_reported = true;
        if (request->title_capacity <= io->title_length) return GTY_CAPACITY_EXCEEDED;
        memcpy(request->title, io->title, io->title_length + 1u);
        return GTY_OK;
    case WORKER_DIRECTORY:
        *request->directory = screen->shell_directory;
        return GTY_OK;
    case WORKER_PROGRESS:
        if (!gty_progress_valid(&screen->progress)) return GTY_INVALID_STATE;
        *request->progress = screen->progress;
        return GTY_OK;
    case WORKER_PASTE:
        return enqueue_paste_owner(io, request->input, request->input_length);
    case WORKER_COPY_TEXT:
        return gty_screen_copy_text(screen, request->destination, request->capacity, request->out_length);
    case WORKER_CURSOR:
        request->row = screen->cursor_row;
        request->col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
        return GTY_OK;
    case WORKER_COPY_HYPERLINK: {
        const gty_status status = gty_screen_copy_hyperlink(screen, request->row, request->col,
            request->destination, request->capacity, request->out_length);
        if (status == GTY_OK || status == GTY_CAPACITY_EXCEEDED)
            *request->out_generation = screen->generation;
        return status;
    }
    case WORKER_LINKS_SNAPSHOT:
        return gty_screen_links_snapshot(screen, request->out_links);
    case WORKER_LINK_CURRENT:
        return gty_link_current_owner(screen, request->links, request->link_index, request->out_current);
    case WORKER_SELECTION_BEGIN: {
        if (io->stopped) return GTY_INVALID_STATE;
        bool repaint;
        return gty_selection_owner_begin(&io->selected, screen, request->row, request->col,
            request->unit, &repaint);
    }
    case WORKER_SELECTION_EXTEND: {
        if (io->stopped) return GTY_INVALID_STATE;
        bool repaint;
        return gty_selection_owner_extend(&io->selected, screen, request->scroll, request->row,
            request->col, request->finish, request->strict, request->out_flag, &repaint);
    }
    case WORKER_SELECTION_END:
        return gty_selection_owner_end(&io->selected, screen);
    case WORKER_SELECTION_CLEAR:
        (void)gty_selection_owner_clear(&io->selected, screen, request->out_flag);
        return GTY_OK;
    case WORKER_SELECTION_GET:
        *request->out_selection = gty_selection_owner_projection(&io->selected, screen);
        return GTY_OK;
    case WORKER_SELECTION_COPY:
        return gty_selection_owner_copy(&io->selected, screen,
            request->destination, request->capacity, request->out_length);
    case WORKER_FIND:
        if (io->stopped) return GTY_INVALID_STATE;
        return gty_navigation_find(&io->selected, screen, request->query, request->query_length,
            request->regex, request->backwards, request->restart, request->out_match);
    case WORKER_SHELL_ACTION:
        if (io->stopped) return GTY_INVALID_STATE;
        return gty_navigation_shell_action(&io->selected, screen, request->shell_output,
            request->backwards, request->out_flag);
    case WORKER_BROWSE:
        if (io->stopped) return GTY_INVALID_STATE;
        return gty_navigation_browse(&io->selected, screen, request->browse, request->out_browse);
    case WORKER_REGEX_CAPTURE:
        if (io->stopped) return GTY_INVALID_STATE;
        return gty_navigation_regex_capture(io->allocator, screen, io->screen_namespace, request->regex_capture);
    case WORKER_REGEX_CURRENT:
        if (io->stopped) return GTY_INVALID_STATE;
        return gty_navigation_regex_current(screen, io->screen_namespace, request->regex_current);
    case WORKER_PREEDIT:
        if (io->stopped) return GTY_INVALID_STATE;
        return gty_preedit_update(io->preedit, request->preedit_text,
            request->attributes, request->units, request->caret);
    case WORKER_IME_CURSOR:
        return gty_preedit_owner_cursor(io->preedit, screen, &request->row, &request->col);
    case WORKER_CLIPBOARD_TAKE:
        if (io->stopped) return GTY_INVALID_STATE;
        request->clipboard_message = gty_clipboard_owner_take(&io->clipboard);
        if (io->eof && request->clipboard_message != NULL) {
            gty_clipboard_owner_finish(&io->clipboard, io->allocator);
            request->clipboard_message = NULL;
        }
        return GTY_OK;
    case WORKER_CLIPBOARD_FINISH:
        abort(); /* Dispatched before the terminal-data error fence. */
    case WORKER_NOTIFICATION:
        return gty_notification_owner_take(&io->notices, request->notice);
    case WORKER_POLL_EXIT:
        abort(); /* Dispatched before the terminal-data error fence. */
    }
    abort();
}

/* Gate held, after a completed request. Composition is snapshot-only, so
 * its successful update wakes the renderer without touching Screen generation. */
static void publish_request_activity(gty_termio *worker, const worker_request *request,
    gty_status status, uint64_t generation) {
    if (status == GTY_OK && (worker->io->terminal.screen.generation != generation ||
        request->kind == WORKER_PREEDIT))
        worker_activity(worker);
}

static int worker_main(void *context) {
    gty_termio *worker = context;
    bool terminal = false;
    gty_status execution = GTY_OK;
    for (;;) {
        worker_lock(worker);
        if (worker->request != NULL) {
            worker_request *request = worker->request;
            worker_unlock(worker);
            const uint64_t generation = worker->io->terminal.screen.generation;
            const gty_status status = execute_worker_request(worker->io, request);
            worker_lock(worker);
            publish_request_activity(worker, request, status, generation);
            request->status = status;
            worker->request = NULL;
            worker_changed(worker);
        }
        if (terminal) {
            worker->execution = worker->io->failure != GTY_OK
                ? worker->io->failure : execution;
            worker->finished = true;
            worker_notify(worker);
            worker_changed(worker);
            worker_unlock(worker);
            return 0;
        }
        worker_unlock(worker);
        const uint64_t generation = worker->io->terminal.screen.generation;
        gty_posix_termio_tick tick;
        const gty_status status = gty_posix_termio_pump(worker->io, UINT32_MAX, &tick);
        if (status != GTY_OK) {
            execution = status == GTY_CLOSED && worker->io->stopped &&
                worker->io->failure == GTY_OK ? GTY_OK : status;
            terminal = true;
        } else if (tick.eof) {
            /* EOF is not a license to terminate a naturally exiting child. */
            terminal = true;
        }
        worker_lock(worker);
        if (status == GTY_OK && (tick.read_bytes != 0u || tick.resized ||
            worker->io->terminal.screen.generation != generation))
            worker_activity(worker);
        worker_changed(worker); /* The pump may have published a resize ACK. */
        worker_unlock(worker);
    }
}

static gty_status thread_error(int status) {
    return status == thrd_nomem ? GTY_OUT_OF_MEMORY : GTY_DEPENDENCY_ERROR;
}

gty_status gty_termio_launch(stl_allocator allocator,
    const gty_session_options *options, gty_termio **out) {
    if (!gty_allocator_valid(allocator) || out == NULL) return GTY_INVALID_ARGUMENT;
    const gty_status admission = validate_posix_launch(options, true);
    if (admission != GTY_OK) return admission;
    *out = NULL;
    void *storage = NULL;
    size_t bytes;
    gty_status status = gty_array_allocate(allocator, 1u, sizeof(gty_termio),
        &storage, &bytes);
    if (status != GTY_OK) return status;
    gty_termio *worker = storage;
    worker->allocator = allocator;
    worker->event[0] = worker->event[1] = -1;
    int rc = mtx_init(&worker->gate, mtx_plain);
    if (rc != thrd_success) { status = thread_error(rc); goto free_owner; }
    rc = cnd_init(&worker->changed);
    if (rc != thrd_success) { status = thread_error(rc); goto free_gate; }
    if (!private_pipe(worker->event, true)) {
        status = GTY_DEPENDENCY_ERROR;
        goto free_condition;
    }
    status = launch_owner(allocator, options, &worker->io);
    if (status != GTY_OK) goto free_condition;
    rc = thrd_create(&worker->thread, worker_main, worker);
    if (rc != thrd_success) {
        status = thread_error(rc);
        gty_posix_termio_destroy(worker->io);
        goto free_condition;
    }
    *out = worker;
    return GTY_OK;

free_condition:
    release_fd(worker->event[0]);
    release_fd(worker->event[1]);
    cnd_destroy(&worker->changed);
free_gate:
    mtx_destroy(&worker->gate);
free_owner:
    allocator.deallocate(allocator.context, storage, bytes);
    return status;
}

gty_status gty_termio_enqueue_input(gty_termio *worker,
    const uint8_t *bytes, size_t length) {
    if (worker == NULL) return GTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    return gty_posix_termio_enqueue_input(worker->io, bytes, length);
}

gty_status gty_termio_resize(gty_termio *worker,
    uint16_t cols, uint16_t rows) {
    if (worker == NULL) return GTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    uint64_t token;
    gty_status status = gty_posix_termio_request_resize(worker->io, cols, rows, &token);
    if (status == GTY_OK) {
        gty_status applied;
        for (;;) {
            status = gty_posix_termio_take_resize(worker->io, token, &applied);
            if (status != GTY_TIMEOUT) break;
            /* A terminating pump must terminalize every admitted request. */
            if (worker->finished) abort();
            worker_wait_changed(worker);
        }
        if (status == GTY_OK) status = applied;
    }
    worker_unlock(worker);
    return status;
}

gty_status gty_posix_termio_worker_wait_activity(gty_termio *worker,
    uint64_t after, uint64_t *out_sequence) {
    if (worker == NULL || out_sequence == NULL) return GTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    gty_status status = GTY_INVALID_ARGUMENT;
    if (after <= worker->activity) {
        while (worker->activity == after && !worker->finished)
            worker_wait_changed(worker);
        if (worker->finished && worker->execution != GTY_OK)
            status = worker->execution;
        else if (worker->activity > after) {
            *out_sequence = worker->activity;
            status = GTY_OK;
        } else status = GTY_CLOSED;
    }
    worker_unlock(worker);
    return status;
}

gty_status gty_posix_termio_worker_activity_fd(gty_termio *worker,
    int *out_fd) {
    if (worker == NULL || out_fd == NULL) return GTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    *out_fd = worker->event[0];
    return GTY_OK;
}

/* Gate held. No other producer or consumer can interleave the byte removal
 * with the snapshot and latch reset. A later publication makes it readable. */
static gty_status take_notification(gty_termio *worker,
    gty_posix_termio_notification *out) {
    if (!worker->notification_pending)
        return worker->finished ? GTY_CLOSED : GTY_TIMEOUT;
    uint8_t byte;
    ssize_t count;
    do { count = read(worker->event[0], &byte, 1u); } while (count < 0 && errno == EINTR);
    if (count != 1 || byte != 1u) {
        const int error = errno;
        fprintf(stderr, "ClearTTY POSIX worker: notification read returned %ld, errno=%d\n",
            (long)count, error);
        abort();
    }
    *out = (gty_posix_termio_notification){
        .sequence = worker->activity, .finished = worker->finished,
        .execution = worker->finished ? worker->execution : GTY_OK
    };
    worker->notification_pending = false;
    return GTY_OK;
}

gty_status gty_posix_termio_worker_wait_notification(gty_termio *worker,
    uint32_t timeout_ms, gty_posix_termio_notification *out) {
    if (worker == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    gty_status status = take_notification(worker, out);
    worker_unlock(worker);
    if (status != GTY_TIMEOUT || timeout_ms == 0u) return status;
    struct pollfd fd = {.fd = worker->event[0], .events = POLLIN};
    status = poll_ready(&fd, 1u, timeout_ms);
    if (status != GTY_OK) return status;
    if ((fd.revents & (POLLNVAL | POLLHUP | POLLERR)) != 0 ||
        (fd.revents & POLLIN) == 0)
        return GTY_DEPENDENCY_ERROR;
    worker_lock(worker);
    status = take_notification(worker, out);
    worker_unlock(worker);
    /* The sole controller is the sole consumer. Readiness cannot vanish. */
    if (status != GTY_OK) abort();
    return GTY_OK;
}

gty_status gty_posix_termio_worker_poll(gty_termio *worker,
    gty_status *out_execution) {
    if (worker == NULL || out_execution == NULL) return GTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    const bool finished = worker->finished;
    if (finished) *out_execution = worker->execution;
    worker_unlock(worker);
    return finished ? GTY_OK : GTY_TIMEOUT;
}

static gty_status worker_join(gty_termio *worker) {
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    if (worker->joined) return GTY_OK;
    int result;
    if (thrd_join(worker->thread, &result) != thrd_success) {
        worker->shutdown_failure = GTY_DEPENDENCY_ERROR;
        return worker->shutdown_failure;
    }
    if (result != 0 || !worker->finished || worker->request != NULL) abort();
    worker->joined = true;
    return GTY_OK;
}

gty_status gty_posix_termio_worker_join(gty_termio *worker,
    gty_status *out_execution) {
    if (worker == NULL || out_execution == NULL) return GTY_INVALID_ARGUMENT;
    const gty_status status = worker_join(worker);
    if (status == GTY_OK) *out_execution = worker->execution;
    return status;
}

/* The existing owner handoff covers RenderSource and Session state. A single serialized controller owns the stack request until
 * acknowledgement; after join the same operation runs on the transferred
 * owner. No gate held during parser, Screen or allocator execution. */
static gty_status worker_call(gty_termio *worker, worker_request *request) {
    if (worker == NULL) return GTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    if (worker->finished) {
        worker_unlock(worker);
        gty_status status = worker_join(worker);
        if (status != GTY_OK) return status;
        const uint64_t generation = worker->io->terminal.screen.generation;
        status = execute_worker_request(worker->io, request);
        worker_lock(worker);
        publish_request_activity(worker, request, status, generation);
        worker_unlock(worker);
        return status;
    }
    if (worker->request != NULL) abort();
    worker->request = request;
    lock_admission(worker->io);
    gty_status status = notify_owner(worker->io);
    unlock_admission(worker->io);
    if (status == GTY_OK) {
        while (worker->request != NULL) worker_wait_changed(worker);
        status = request->status;
    } else {
        /* Still under gate: the worker cannot have taken this borrow. */
        worker->request = NULL;
    }
    worker_unlock(worker);
    return status;
}

gty_status gty_termio_sync_render_state(gty_termio *worker,
    gty_render_state *state, size_t *out_rows) {
    if (state == NULL || out_rows == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_RENDER_SYNC, .snapshot = state};
    const gty_status status = worker_call(worker, &request);
    if (status == GTY_OK) *out_rows = request.copied;
    return status;
}

/* Implement the existing Session-facing TermIO operations on the same
 * real managed identity. Full Session facet admission remains separate. */
gty_status gty_termio_history_info(gty_termio *io, gty_history_info *out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_HISTORY, .history = out};
    return worker_call(io, &request);
}
gty_status gty_termio_scroll_view(gty_termio *io, int64_t rows) {
    worker_request request = {.kind = WORKER_SCROLL, .scroll = rows};
    return worker_call(io, &request);
}
gty_status gty_termio_copy_transcript(stl_allocator allocator, gty_termio *io,
    size_t maximum, gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || out == NULL || maximum > GTY_TRANSCRIPT_MAX_BYTES)
        return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    worker_request request = {.kind = WORKER_TRANSCRIPT, .allocator = allocator,
        .maximum = maximum, .transcript = out};
    return worker_call(io, &request);
}
gty_status gty_termio_input_modes(gty_termio *io, gty_vt_input_modes *out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_INPUT_MODES, .modes = out};
    return worker_call(io, &request);
}
gty_status gty_termio_copy_title(gty_termio *io, char *destination, size_t capacity,
    size_t *out_length, uint64_t *out_generation) {
    if (destination == NULL || out_length == NULL || out_generation == NULL)
        return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_TITLE, .title = destination, .title_capacity = capacity};
    const gty_status status = worker_call(io, &request);
    if (request.title_reported && (status == GTY_OK || status == GTY_CAPACITY_EXCEEDED)) {
        *out_length = request.title_length;
        *out_generation = request.title_generation;
    }
    return status;
}
gty_status gty_termio_directory(gty_termio *io, gty_shell_directory *out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_DIRECTORY, .directory = out};
    return worker_call(io, &request);
}
gty_status gty_termio_progress(gty_termio *io, gty_progress *out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_PROGRESS, .progress = out};
    return worker_call(io, &request);
}
gty_status gty_termio_enqueue_paste(gty_termio *io, const uint8_t *bytes, size_t length) {
    if (length != 0u && bytes == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_PASTE, .input = bytes, .input_length = length};
    return worker_call(io, &request);
}

gty_status gty_termio_copy_text(gty_termio *io, char *destination,
    size_t capacity, size_t *out_length) {
    worker_request request = {.kind = WORKER_COPY_TEXT, .destination = destination,
        .capacity = capacity, .out_length = out_length};
    return worker_call(io, &request);
}

gty_status gty_termio_cursor(gty_termio *io, uint32_t *out_row, uint32_t *out_col) {
    if (out_row == NULL || out_col == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_CURSOR};
    const gty_status status = worker_call(io, &request);
    if (status == GTY_OK) { *out_row = request.row; *out_col = request.col; }
    return status;
}

gty_status gty_termio_copy_hyperlink(gty_termio *io, uint32_t row, uint32_t col,
    char *destination, size_t capacity, size_t *out_length, uint64_t *out_generation) {
    if (out_generation == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_COPY_HYPERLINK, .row = row, .col = col,
        .destination = destination, .capacity = capacity, .out_length = out_length,
        .out_generation = out_generation};
    return worker_call(io, &request);
}

gty_status gty_termio_links_snapshot(gty_termio *io, gty_link_snapshot **out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_LINKS_SNAPSHOT, .out_links = out};
    return worker_call(io, &request);
}

gty_status gty_termio_link_current(gty_termio *io, const gty_link_snapshot *snapshot,
    size_t index, bool *out_current) {
    if (snapshot == NULL || out_current == NULL ||
        snapshot->count > GTY_LINK_MAX_VISIBLE_TARGETS || index >= snapshot->count)
        return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_LINK_CURRENT, .links = snapshot,
        .link_index = index, .out_current = out_current};
    return worker_call(io, &request);
}

gty_status gty_termio_selection_begin(gty_termio *io, uint32_t row, uint32_t col) {
    return gty_termio_selection_begin_unit(io, row, col, GTY_SELECT_CHARACTER);
}
gty_status gty_termio_selection_begin_unit(gty_termio *io, uint32_t row, uint32_t col, gty_selection_unit unit) {
    worker_request request = {.kind = WORKER_SELECTION_BEGIN, .row = row, .col = col, .unit = unit};
    return worker_call(io, &request);
}
gty_status gty_termio_selection_update(gty_termio *io, uint32_t row, uint32_t col, bool finish) {
    bool dragging;
    worker_request request = {.kind = WORKER_SELECTION_EXTEND, .row = row, .col = col,
        .finish = finish, .strict = true, .out_flag = &dragging};
    return worker_call(io, &request);
}
gty_status gty_termio_selection_drag(gty_termio *io, int64_t scroll_rows,
    uint32_t row, uint32_t col, bool finish, bool *out_dragging) {
    if (out_dragging == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_SELECTION_EXTEND, .scroll = scroll_rows,
        .row = row, .col = col, .finish = finish, .out_flag = out_dragging};
    return worker_call(io, &request);
}
gty_status gty_termio_selection_end(gty_termio *io) {
    worker_request request = {.kind = WORKER_SELECTION_END};
    return worker_call(io, &request);
}
gty_status gty_termio_selection_clear(gty_termio *io, bool *out_cleared) {
    if (out_cleared == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_SELECTION_CLEAR, .out_flag = out_cleared};
    return worker_call(io, &request);
}
gty_status gty_termio_selection_get(gty_termio *io, gty_selection *out_selection) {
    if (out_selection == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_SELECTION_GET, .out_selection = out_selection};
    return worker_call(io, &request);
}
gty_status gty_termio_copy_for_clipboard(gty_termio *io, char *destination,
    size_t capacity, size_t *out_length) {
    worker_request request = {.kind = WORKER_SELECTION_COPY, .destination = destination,
        .capacity = capacity, .out_length = out_length};
    return worker_call(io, &request);
}

static gty_status gty_termio_find_mode(gty_termio *io, vstr query, bool regex,
    bool backwards, bool restart, gty_search_match *out_match) {
    if (io == NULL || out_match == NULL) return GTY_INVALID_ARGUMENT;
    uint32_t scalars[GTY_SEARCH_MAX_CODEPOINTS];
    size_t length;
    const gty_status status = gty_navigation_decode(query, scalars, &length);
    if (status != GTY_OK) return status;
    worker_request request = {.kind = WORKER_FIND, .query = scalars, .query_length = length,
        .regex = regex, .backwards = backwards, .restart = restart, .out_match = out_match};
    return worker_call(io, &request);
}
gty_status gty_termio_find(gty_termio *io, vstr query, bool backwards, bool restart,
    gty_search_match *out_match) {
    return gty_termio_find_mode(io, query, false, backwards, restart, out_match);
}
gty_status gty_termio_find_regex(gty_termio *io, vstr pattern, bool backwards, bool restart,
    gty_search_match *out_match) {
    return gty_termio_find_mode(io, pattern, true, backwards, restart, out_match);
}
gty_status gty_termio_shell_action(gty_termio *io, bool output, bool backwards, bool *out_changed) {
    if (out_changed == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_SHELL_ACTION, .shell_output = output,
        .backwards = backwards, .out_flag = out_changed};
    return worker_call(io, &request);
}
gty_status gty_termio_browse(gty_termio *io, const gty_browse_request *request, gty_browse_state *out) {
    if (out == NULL || !gty_browse_request_valid(request)) return GTY_INVALID_ARGUMENT;
    worker_request operation = {.kind = WORKER_BROWSE, .browse = request, .out_browse = out};
    return worker_call(io, &operation);
}
gty_status gty_termio_regex_capture(gty_termio *io, gty_regex_capture_request *request) {
    if (io == NULL || request == NULL) return GTY_INVALID_ARGUMENT;
    if (request->snapshot != NULL || request->namespace_id != 0u) return GTY_INVALID_STATE;
    worker_request operation = {.kind = WORKER_REGEX_CAPTURE, .regex_capture = request};
    return worker_call(io, &operation);
}
gty_status gty_termio_regex_current(gty_termio *io, gty_regex_current_request *request) {
    if (io == NULL || request == NULL || request->snapshot == NULL || request->namespace_id == 0u ||
        request->index >= gty_regex_snapshot_count(request->snapshot)) return GTY_INVALID_ARGUMENT;
    worker_request operation = {.kind = WORKER_REGEX_CURRENT, .regex_current = request};
    return worker_call(io, &operation);
}

gty_status gty_termio_preedit(gty_termio *io, vstr text, const uint8_t *attributes,
    size_t units, size_t caret) {
    worker_request request = {.kind = WORKER_PREEDIT, .preedit_text = text,
        .attributes = attributes, .units = units, .caret = caret};
    return worker_call(io, &request);
}
gty_status gty_termio_ime_cursor(gty_termio *io, uint32_t *out_row, uint32_t *out_col) {
    if (out_row == NULL || out_col == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_IME_CURSOR};
    const gty_status status = worker_call(io, &request);
    if (status == GTY_OK) { *out_row = request.row; *out_col = request.col; }
    return status;
}

gty_status gty_termio_service_clipboard(gty_termio *io, const gty_clipboard_port *port) {
    if (io == NULL || !gty_clipboard_port_valid(port)) return GTY_INVALID_ARGUMENT;
    worker_request take = {.kind = WORKER_CLIPBOARD_TAKE};
    gty_status status = worker_call(io, &take);
    if (status != GTY_OK || take.clipboard_message == NULL) return status;
    /* The actual port runs here on the controller, outside the worker and
     * gate. Its borrowed record remains pinned and charged until the ACK. */
    gty_owned_bytes reply = {0};
    status = gty_clipboard_message_exchange(take.clipboard_message, io->allocator, port, &reply);
    if (status == GTY_OK && take.clipboard_message->query)
        status = gty_termio_enqueue_input(io, (const uint8_t *)reply.bytes.data, reply.bytes.len);
    gty_owned_bytes_destroy(&reply);
    worker_request finish = {.kind = WORKER_CLIPBOARD_FINISH, .clipboard_status = status};
    /* On failed wake the active record still belongs to the native owner;
     * retirement frees it only after the controller borrow has ended. */
    return worker_call(io, &finish);
}
gty_status gty_termio_notification(gty_termio *io, gty_notification *out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_NOTIFICATION, .notice = out};
    return worker_call(io, &request);
}

gty_status gty_termio_dimensions(gty_termio *io, uint32_t *rows, uint32_t *cols) {
    if (rows == NULL || cols == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_RENDER_DIMENSIONS};
    const gty_status status = worker_call(io, &request);
    if (status == GTY_OK) { *rows = request.rows; *cols = request.cols; }
    return status;
}
static gty_status posix_source_dimensions(void *context, gty_termio *io,
    uint32_t *rows, uint32_t *cols) {
    (void)context;
    return gty_termio_dimensions(io, rows, cols);
}
static gty_status posix_source_resize(void *context, gty_termio *io,
    uint16_t cols, uint16_t rows) {
    (void)context;
    return gty_termio_resize(io, cols, rows);
}
gty_status gty_termio_set_cell_metrics(gty_termio *io, uint32_t width, uint32_t height) {
    if (width == 0u || width > 4096u || height == 0u || height > 4096u)
        return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_RENDER_METRICS, .width = width, .height = height};
    return worker_call(io, &request);
}
static gty_status posix_source_metrics(void *context, gty_termio *io,
    uint32_t width, uint32_t height) {
    (void)context;
    return gty_termio_set_cell_metrics(io, width, height);
}
static gty_status posix_source_sync(void *context, gty_termio *io,
    gty_render_state *state, size_t *copied) {
    (void)context;
    return gty_termio_sync_render_state(io, state, copied);
}
gty_status gty_termio_end_synchronized_output(gty_termio *io) {
    worker_request request = {.kind = WORKER_RENDER_RELEASE};
    return worker_call(io, &request);
}
static gty_status posix_source_release(void *context, gty_termio *io) {
    (void)context;
    return gty_termio_end_synchronized_output(io);
}
gty_status gty_termio_rebase_colors(gty_termio *io, const gty_terminal_colors *colors) {
    if (colors == NULL || !gty_terminal_colors_valid(*colors)) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_RENDER_REBASE, .colors = colors};
    return worker_call(io, &request);
}
static gty_status posix_source_rebase(void *context, gty_termio *io,
    const gty_terminal_colors *colors) {
    (void)context;
    return gty_termio_rebase_colors(io, colors);
}
CMETA_IMPLEMENTS(gty_render_source_backend, gty_posix_source, 0u,
    .dimensions = posix_source_dimensions, .resize = posix_source_resize,
    .cell_metrics = posix_source_metrics, .sync = posix_source_sync,
    .end_synchronized_output = posix_source_release, .rebase_colors = posix_source_rebase);

gty_render_source_backend gty_posix_render_source_backend(void *context) {
    return gty_posix_source_as_gty_render_source_backend(context);
}

gty_status gty_termio_poll_exit(gty_termio *io, uint32_t *out_code) {
    if (out_code == NULL) return GTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_POLL_EXIT, .exit_code = out_code};
    return worker_call(io, &request);
}
gty_status gty_posix_termio_worker_wait_exit(gty_termio *worker,
    uint32_t *out_code) {
    if (worker == NULL || out_code == NULL) return GTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    if (!worker->joined) return GTY_INVALID_STATE;
    return gty_posix_termio_wait(worker->io, out_code);
}

gty_status gty_termio_stop(gty_termio *worker) {
    if (worker == NULL) return GTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != GTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    gty_status status = GTY_OK;
    if (!worker->finished) {
        lock_admission(worker->io);
        status = publish_stop_locked(worker->io);
        unlock_admission(worker->io);
    }
    worker_unlock(worker);
    if (status == GTY_OK) status = worker_join(worker);
    if (status == GTY_OK) status = gty_posix_termio_stop(worker->io);
    if (status != GTY_OK) worker->shutdown_failure = status;
    return status;
}
void gty_termio_destroy(gty_termio *worker) {
    if (worker == NULL) return;
    if (gty_termio_stop(worker) != GTY_OK) abort();
    gty_posix_termio_destroy(worker->io);
    release_fd(worker->event[0]);
    release_fd(worker->event[1]);
    cnd_destroy(&worker->changed);
    mtx_destroy(&worker->gate);
    stl_allocator allocator = worker->allocator;
    allocator.deallocate(allocator.context, worker, sizeof(*worker));
}
