#include <cleartty/termio_posix_worker.h>
#include <cleartty/termio.h>
#include <cleartty/terminal.h>
#include "../../common/owned_bytes_internal.h"
#include "posix_io_internal.h"
#include "../link_current_internal.h"
#include "../termio_selection_internal.h"
#include "../../term/navigation_owner_internal.h"
#include "../../term/preedit_owner_internal.h"
#include "../../term/clipboard_owner_internal.h"
#include "../../term/notification_owner_internal.h"

#include <cstl/vec_alloc.h>
#include <queue/spsc_ring.h>
#include <threads/threads.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

enum { POSIX_TERMIO_CHUNK = 16384 };
typedef enum resize_phase {
    RESIZE_EMPTY, RESIZE_PENDING, RESIZE_CLAIMED, RESIZE_ACK
} resize_phase;

struct cleartty_posix_termio {
    stl_allocator allocator;
    cleartty_terminal terminal;
    selection_owner selected;
    cleartty_preedit *preedit;
    clipboard_owner clipboard;
    notification_queue_owner notices;
    uint64_t screen_namespace; /* Nonzero, replacement only, never wraps. */
    char title[CLEARTTY_VT_MAX_TITLE_BYTES + 1u];
    size_t title_length;
    uint64_t title_generation;
    cleartty_posix_pty *pty;
    vec_alloc_t *ring_controls;
    spsc_ring *input, *replies;
    uint8_t input_storage[CLEARTTY_POSIX_TERMIO_QUEUE_BYTES];
    uint8_t reply_storage[CLEARTTY_POSIX_TERMIO_QUEUE_BYTES];
    spsc_ring *active_write;
    size_t active_remaining;
    bool prefer_input, eof, write_closed, stopped;
    cleartty_status failure, retirement_status; /* Sole I/O owner. */
    /* Short publication critical section only. No poll, wait/reap, parser,
     * snapshot or allocator callback runs with this lock held. */
    mtx_t admission_lock;
    cleartty_status admission_status; /* OK, CLOSED or first published error. */
    bool stop_requested;
    resize_phase resize_phase;
    uint64_t resize_token;
    uint16_t resize_cols, resize_rows;
    cleartty_status resize_result;
};

static void lock_admission(cleartty_posix_termio *io) {
    if (mtx_lock(&io->admission_lock) != thrd_success) abort();
}
static void unlock_admission(cleartty_posix_termio *io) {
    if (mtx_unlock(&io->admission_lock) != thrd_success) abort();
}
/* Admission lock held. A claimed operation is exclusively owned by the
 * pump; never cancel it or overwrite an already published ACK. */
static void cancel_pending_resize(cleartty_posix_termio *io, cleartty_status status) {
    if (io->resize_phase == RESIZE_PENDING) {
        io->resize_result = status;
        io->resize_phase = RESIZE_ACK;
    }
}
static void fence_input(cleartty_posix_termio *io) {
    lock_admission(io);
    if (io->admission_status == CLEARTTY_OK) io->admission_status = CLEARTTY_CLOSED;
    cancel_pending_resize(io, io->admission_status);
    unlock_admission(io);
}

/* Called after publication while admission is serialized. A failed wake
 * cannot undo already copied input or a stop request. Retain the first
 * error; the controller must arrange owner quiescence before destruction. */
static cleartty_status notify_owner(cleartty_posix_termio *io) {
    cleartty_status status = cleartty_posix_pty_wake(io->pty);
    if (status != CLEARTTY_OK) {
        if (io->admission_status == CLEARTTY_OK || io->admission_status == CLEARTTY_CLOSED)
            io->admission_status = status;
        cancel_pending_resize(io, io->admission_status);
    }
    return status;
}

static cleartty_status enqueue(spsc_ring *ring, const uint8_t *bytes, size_t length) {
    if (length == 0u) return CLEARTTY_OK;
    if (length >= CLEARTTY_POSIX_TERMIO_QUEUE_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    uint8_t *span = spsc_ring_write_acquire(ring, length);
    if (span == NULL) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(span, bytes, length);
    spsc_ring_write_release(ring, length);
    return CLEARTTY_OK;
}

static cleartty_status reply(void *context, const uint8_t *bytes, size_t length) {
    cleartty_posix_termio *io = context;
    if (io->write_closed) return CLEARTTY_CLOSED;
    return enqueue(io->replies, bytes, length);
}

/* Same copied title contract as the Windows reader; no retained parser view. */
static cleartty_status title_changed(void *context, const uint8_t *bytes, size_t length) {
    cleartty_posix_termio *io = context;
    if (length > CLEARTTY_VT_MAX_TITLE_BYTES) return CLEARTTY_INVALID_DATA;
    if (io->title_generation != 0u && io->title_length == length &&
        memcmp(io->title, bytes, length) == 0) return CLEARTTY_OK;
    if (io->title_generation == UINT64_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(io->title, bytes, length);
    io->title[length] = '\0';
    io->title_length = length;
    ++io->title_generation;
    return CLEARTTY_OK;
}

static cleartty_status advance(cleartty_posix_termio *io, uint32_t *out_delay) {
    uint64_t ms;
    const cleartty_status status = clock_ms(&ms);
    return status == CLEARTTY_OK ? cleartty_terminal_advance_time(&io->terminal, ms, out_delay) : status;
}

static cleartty_status fail(cleartty_posix_termio *io, cleartty_status status) {
    lock_admission(io);
    if (io->failure == CLEARTTY_OK) {
        io->failure = io->admission_status != CLEARTTY_OK && io->admission_status != CLEARTTY_CLOSED
            ? io->admission_status : status;
    }
    io->admission_status = io->failure;
    cancel_pending_resize(io, io->failure);
    unlock_admission(io);
    (void)cleartty_screen_set_synchronized_output(&io->terminal.screen, false);
    return io->failure;
}

static cleartty_status resize_owner(cleartty_posix_termio *io, uint16_t cols, uint16_t rows);

/* Only the I/O owner executes the request. Claim under admission, execute
 * outside it, publish one exact result; stop has priority over untaken work.
 * At most one resize per pump, even if the controller consumes its ACK and
 * immediately posts another. Recheck the stop/error fence after execution. */
static cleartty_status service_control(cleartty_posix_termio *io, bool *serviced, bool *resized) {
    for (;;) {
        lock_admission(io);
        const cleartty_status status = io->admission_status;
        const bool stop = io->stop_requested;
        const bool claim = status == CLEARTTY_OK && !stop && !*serviced &&
            io->resize_phase == RESIZE_PENDING;
        const uint16_t cols = io->resize_cols, rows = io->resize_rows;
        if (claim) io->resize_phase = RESIZE_CLAIMED;
        unlock_admission(io);
        if (status != CLEARTTY_OK && status != CLEARTTY_CLOSED) return fail(io, status);
        if (stop) {
            const cleartty_status retired = cleartty_posix_termio_stop(io);
            return retired == CLEARTTY_OK ? CLEARTTY_CLOSED : fail(io, retired);
        }
        if (!claim) return CLEARTTY_OK;
        *serviced = true;
        const bool changed = io->terminal.screen.cols != cols || io->terminal.screen.rows != rows;
        const cleartty_status applied = resize_owner(io, cols, rows);
        lock_admission(io);
        if (io->resize_phase != RESIZE_CLAIMED) abort();
        io->resize_result = applied;
        io->resize_phase = RESIZE_ACK;
        unlock_admission(io);
        if (applied == CLEARTTY_OK) *resized = changed;
        if (io->failure != CLEARTTY_OK) return io->failure;
        /* Precommit resize failure is an error ACK, not a failed pump. */
    }
}

static cleartty_status clipboard_enqueue(void *context, const cleartty_osc52_request *request) {
    cleartty_posix_termio *io = context;
    return clipboard_owner_enqueue(&io->clipboard, io->allocator, request);
}

static cleartty_status notification_enqueue(void *context, const cleartty_notification *value) {
    cleartty_posix_termio *io = context;
    /* A native read already publishes owner activity, even for OSC-only
     * batches that never dirty the Screen. No second notification FD. */
    return notification_owner_enqueue(&io->notices, value);
}

static cleartty_status validate_posix_launch(const cleartty_session_options *options, bool managed) {
    const cleartty_status status = cleartty_session_options_validate(options);
    if (status != CLEARTTY_OK) return status;
    if (options->launch_kind != CLEARTTY_SESSION_LAUNCH_POSIX) return CLEARTTY_INVALID_ARGUMENT;
    /* The host-driven pump does not expose the managed Session services or
     * negotiated keyboard mode snapshot. Do not advertise those capabilities. */
    if (!managed && (options->clipboard_permissions != 0u || options->keyboard_protocol ||
        options->notifications.desktop || options->notifications.command_finished != CLEARTTY_NOTIFICATION_NEVER))
        return CLEARTTY_INVALID_STATE;
    return CLEARTTY_OK;
}

/* Both public launch entries admit their supported policy before allocation. */
static cleartty_status launch_owner(stl_allocator allocator,
    const cleartty_session_options *options, cleartty_posix_termio **out) {
    *out = NULL;
    void *storage = NULL;
    size_t bytes;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(cleartty_posix_termio),
        &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    cleartty_posix_termio *io = storage;
    io->allocator = allocator;
    const int lock_status = mtx_init(&io->admission_lock, mtx_plain);
    if (lock_status != thrd_success) {
        allocator.deallocate(allocator.context, storage, bytes);
        return lock_status == thrd_nomem ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_DEPENDENCY_ERROR;
    }
    status = cleartty_terminal_init_transcript(allocator, &io->terminal,
        options->rows, options->cols, options->history_rows, options->transcript, options->colors);
    if (status != CLEARTTY_OK) goto cleanup;
    io->screen_namespace = 1u;
    io->terminal.screen.initial_cursor_style = options->cursor_style;
    io->terminal.screen.cursor_style = options->cursor_style;
    io->terminal.screen.cell_width = options->cell_width;
    io->terminal.screen.cell_height = options->cell_height;
    status = cleartty_preedit_create(allocator, &io->preedit);
    if (status != CLEARTTY_OK) goto cleanup_terminal;
    stl_status ring_status = vec_alloc_new_bytes(sizeof(spsc_ring), _Alignof(spsc_ring),
        2u, &allocator, &io->ring_controls);
    if (ring_status == STL_OK) ring_status = vec_alloc_resize(io->ring_controls, 2u);
    if (ring_status != STL_OK) {
        status = status_from_allocation(ring_status);
        goto cleanup_terminal;
    }
    io->input = vec_alloc_at(io->ring_controls, 0u);
    io->replies = vec_alloc_at(io->ring_controls, 1u);
    if (!spsc_ring_init(io->input, io->input_storage, sizeof(io->input_storage)) ||
        !spsc_ring_init(io->replies, io->reply_storage, sizeof(io->reply_storage))) {
        status = CLEARTTY_DEPENDENCY_ERROR;
        goto cleanup_terminal;
    }
    if (options->notifications.desktop || options->notifications.command_finished != CLEARTTY_NOTIFICATION_NEVER) {
        status = notification_owner_init(&io->notices, allocator);
        if (status != CLEARTTY_OK) goto cleanup_terminal;
    }
    status = cleartty_vt_parser_set_reply(&io->terminal.parser, io, reply);
    if (status == CLEARTTY_OK && options->keyboard_protocol)
        status = cleartty_vt_parser_enable_keyboard(&io->terminal.parser);
    if (status == CLEARTTY_OK)
        status = cleartty_vt_parser_set_title(&io->terminal.parser, io, title_changed);
    if (status == CLEARTTY_OK)
        status = cleartty_vt_parser_set_clipboard(&io->terminal.parser, options->clipboard_permissions, io, clipboard_enqueue);
    if (status == CLEARTTY_OK)
        status = cleartty_vt_parser_set_notification(&io->terminal.parser, options->notifications, io, notification_enqueue);
    if (status != CLEARTTY_OK) goto cleanup_terminal;
    /* A Session directory is a bounded view, not necessarily a C string.
     * Copy once into the selected allocator before native launch. */
    cleartty_owned_bytes directory = {0};
    if (options->directory.len != 0u)
        status = cleartty_owned_bytes_copy(allocator, options->directory,
            CLEARTTY_SESSION_MAX_DIRECTORY_BYTES, &directory);
    if (status == CLEARTTY_OK) {
        const cleartty_posix_pty_options process = {
            options->cols, options->rows, options->posix.executable,
            options->posix.argv, options->posix.envp, directory.bytes.data
        };
        status = cleartty_posix_pty_launch(allocator, &process, &io->pty);
    }
    cleartty_owned_bytes_destroy(&directory);
    if (status != CLEARTTY_OK) goto cleanup_terminal;
    *out = io;
    return CLEARTTY_OK;

cleanup_terminal:
    notification_owner_discard(&io->notices, allocator);
    vec_alloc_destroy(io->ring_controls);
    cleartty_preedit_destroy(io->preedit);
    cleartty_terminal_destroy(&io->terminal);
cleanup:
    mtx_destroy(&io->admission_lock);
    allocator.deallocate(allocator.context, storage, bytes);
    return status;
}

cleartty_status cleartty_posix_termio_launch(stl_allocator allocator,
    const cleartty_session_options *options, cleartty_posix_termio **out) {
    if (!allocator_valid(allocator) || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    const cleartty_status admission = validate_posix_launch(options, false);
    return admission == CLEARTTY_OK ? launch_owner(allocator, options, out) : admission;
}

cleartty_status cleartty_posix_termio_enqueue_input(cleartty_posix_termio *io,
    const uint8_t *bytes, size_t length) {
    if (io == NULL || (length != 0u && bytes == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    lock_admission(io);
    cleartty_status status = io->admission_status;
    if (status == CLEARTTY_OK) {
        status = enqueue(io->input, bytes, length);
        if (status == CLEARTTY_OK && length != 0u) status = notify_owner(io);
    }
    unlock_admission(io);
    return status;
}

cleartty_status cleartty_posix_termio_request_resize(cleartty_posix_termio *io,
    uint16_t cols, uint16_t rows, uint64_t *out_token) {
    if (io == NULL || out_token == NULL || cols == 0u || rows == 0u ||
        cols > CLEARTTY_MAX_SCREEN_COLS || rows > CLEARTTY_MAX_SCREEN_ROWS)
        return CLEARTTY_INVALID_ARGUMENT;
    lock_admission(io);
    cleartty_status status = io->admission_status;
    if (status == CLEARTTY_OK) {
        if (io->resize_phase != RESIZE_EMPTY || io->resize_token == UINT64_MAX) {
            status = CLEARTTY_CAPACITY_EXCEEDED;
        } else {
            ++io->resize_token;
            io->resize_cols = cols;
            io->resize_rows = rows;
            io->resize_phase = RESIZE_PENDING;
            status = notify_owner(io);
            if (status == CLEARTTY_OK) *out_token = io->resize_token;
            else io->resize_phase = RESIZE_EMPTY; /* No token was published. */
        }
    }
    unlock_admission(io);
    return status;
}

cleartty_status cleartty_posix_termio_take_resize(cleartty_posix_termio *io,
    uint64_t token, cleartty_status *out_result) {
    if (io == NULL || token == 0u || out_result == NULL) return CLEARTTY_INVALID_ARGUMENT;
    lock_admission(io);
    cleartty_status status = CLEARTTY_INVALID_STATE;
    if (io->resize_phase != RESIZE_EMPTY && token == io->resize_token) {
        status = CLEARTTY_TIMEOUT;
        if (io->resize_phase == RESIZE_ACK) {
            *out_result = io->resize_result;
            io->resize_phase = RESIZE_EMPTY;
            status = CLEARTTY_OK;
        }
    }
    unlock_admission(io);
    return status;
}

/* Admission lock held. Managed shutdown may publish its distinct stop even
 * after an input/resize notification error, without replaying that operation
 * or replacing its first error. The controller never closes the live PTY. */
static cleartty_status publish_stop_locked(cleartty_posix_termio *io) {
    if (io->stop_requested) return CLEARTTY_OK;
    io->stop_requested = true;
    if (io->admission_status == CLEARTTY_OK) io->admission_status = CLEARTTY_CLOSED;
    const cleartty_status status = notify_owner(io);
    cancel_pending_resize(io, io->admission_status);
    return status;
}

cleartty_status cleartty_posix_termio_request_stop(cleartty_posix_termio *io) {
    if (io == NULL) return CLEARTTY_INVALID_ARGUMENT;
    lock_admission(io);
    cleartty_status status = io->admission_status;
    if (status == CLEARTTY_OK || status == CLEARTTY_CLOSED)
        status = publish_stop_locked(io);
    unlock_admission(io);
    return status;
}

/* The initially claimed contiguous span is the arbitration boundary. Partial
 * writes consume exactly the reported bytes; no other channel can interrupt
 * that span, even if the parser enqueues replies while it is outstanding. */
static cleartty_status flush_one(cleartty_posix_termio *io, size_t *out_written) {
    size_t available = 0u;
    const uint8_t *span;
    if (io->active_write == NULL) {
        spsc_ring *first = io->prefer_input ? io->input : io->replies;
        spsc_ring *second = io->prefer_input ? io->replies : io->input;
        span = spsc_ring_read_acquire(first, &available);
        if (available == 0u) {
            first = second;
            span = spsc_ring_read_acquire(first, &available);
        }
        if (available == 0u) return CLEARTTY_OK;
        io->active_write = first;
        io->active_remaining = available;
    } else {
        span = spsc_ring_read_acquire(io->active_write, &available);
        if (available < io->active_remaining) return CLEARTTY_INVALID_DATA;
    }
    size_t count = io->active_remaining;
    if (count > POSIX_TERMIO_CHUNK) count = POSIX_TERMIO_CHUNK;
    size_t written;
    cleartty_status status = cleartty_posix_pty_write(io->pty, span, count, &written);
    if (status == CLEARTTY_TIMEOUT) return CLEARTTY_OK;
    if (status == CLEARTTY_CLOSED) {
        io->write_closed = true;
        fence_input(io);
        return CLEARTTY_OK;
    }
    if (status != CLEARTTY_OK) return status;
    if (written == 0u || written > count) return CLEARTTY_INVALID_DATA;
    spsc_ring_read_release(io->active_write, written);
    io->active_remaining -= written;
    if (io->active_remaining == 0u) {
        io->prefer_input = io->active_write == io->replies;
        io->active_write = NULL;
    }
    *out_written = written;
    return CLEARTTY_OK;
}

cleartty_status cleartty_posix_termio_pump(cleartty_posix_termio *io, uint32_t timeout_ms,
    cleartty_posix_termio_tick *out_tick) {
    if (io == NULL || out_tick == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (io->failure != CLEARTTY_OK) return io->failure;
    if (io->stopped) return CLEARTTY_CLOSED;
    bool resize_serviced = false;
    cleartty_posix_termio_tick tick = {0};
    cleartty_status status = service_control(io, &resize_serviced, &tick.resized);
    if (status != CLEARTTY_OK) return status;
    if (io->eof) return CLEARTTY_CLOSED;
    status = advance(io, &tick.delay_ms);
    if (status != CLEARTTY_OK) return fail(io, status);
    unsigned events = CLEARTTY_POSIX_PTY_READ | CLEARTTY_POSIX_PTY_WAKE;
    if (!io->write_closed &&
        (spsc_ring_read_available(io->input) != 0u ||
         spsc_ring_read_available(io->replies) != 0u))
        events |= CLEARTTY_POSIX_PTY_WRITE;
    const uint32_t wait = resize_serviced ? 0u :
        (tick.delay_ms < timeout_ms ? tick.delay_ms : timeout_ms);
    unsigned ready = 0u;
    status = cleartty_posix_pty_poll(io->pty, events, wait, &ready);
    if (status != CLEARTTY_OK && status != CLEARTTY_TIMEOUT) return fail(io, status);
    status = service_control(io, &resize_serviced, &tick.resized);
    if (status != CLEARTTY_OK) return status;
    status = advance(io, &tick.delay_ms);
    if (status != CLEARTTY_OK) return fail(io, status);
    tick.woken = (ready & CLEARTTY_POSIX_PTY_WAKE) != 0u;
    if ((ready & CLEARTTY_POSIX_PTY_READ) != 0u) {
        uint8_t bytes[POSIX_TERMIO_CHUNK];
        status = cleartty_posix_pty_read(io->pty, bytes, sizeof(bytes), &tick.read_bytes);
        if (status == CLEARTTY_CLOSED) {
            io->eof = true;
            io->write_closed = true;
            fence_input(io);
            status = cleartty_screen_set_synchronized_output(&io->terminal.screen, false);
        } else if (status == CLEARTTY_OK) {
            const uint64_t generation = io->terminal.screen.generation;
            status = cleartty_terminal_feed(&io->terminal, bytes, tick.read_bytes);
            if ((io->selected.selection.active || io->selected.selection_dragging) &&
                generation != io->terminal.screen.generation)
                selection_owner_revalidate(&io->selected, &io->terminal.screen);
        } else if (status == CLEARTTY_TIMEOUT) status = CLEARTTY_OK;
        if (status != CLEARTTY_OK) return fail(io, status);
    }
    status = service_control(io, &resize_serviced, &tick.resized);
    if (status != CLEARTTY_OK) return status;
    if (!io->write_closed && (ready & CLEARTTY_POSIX_PTY_WRITE) != 0u) {
        status = flush_one(io, &tick.written_bytes);
        if (status != CLEARTTY_OK) return fail(io, status);
    }
    status = advance(io, &tick.delay_ms);
    if (status != CLEARTTY_OK) return fail(io, status);
    tick.pending_input = spsc_ring_read_available(io->input);
    tick.pending_replies = spsc_ring_read_available(io->replies);
    tick.eof = io->eof;
    tick.write_closed = io->write_closed;
    *out_tick = tick;
    return CLEARTTY_OK;
}

cleartty_status cleartty_posix_termio_sync(cleartty_posix_termio *io, cleartty_render_state *state,
    size_t *out_rows) {
    if (io == NULL || state == NULL || out_rows == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (io->failure != CLEARTTY_OK) return io->failure;
    uint32_t delay;
    cleartty_status status = advance(io, &delay);
    if (status != CLEARTTY_OK) return fail(io, status);
    status = cleartty_render_state_sync(state, &io->terminal.screen, out_rows);
    if (status == CLEARTTY_OK && !cleartty_screen_synchronized_output(&io->terminal.screen))
        selection_owner_overlay(&io->selected, &io->terminal.screen, state);
    if (status == CLEARTTY_OK)
        status = preedit_owner_overlay(io->preedit, &io->terminal.screen, state, out_rows);
    return status;
}

static cleartty_status resize_owner(cleartty_posix_termio *io, uint16_t cols, uint16_t rows) {
    if (cols == 0u || rows == 0u || cols > CLEARTTY_MAX_SCREEN_COLS || rows > CLEARTTY_MAX_SCREEN_ROWS)
        return CLEARTTY_INVALID_ARGUMENT;
    if (io->failure != CLEARTTY_OK) return io->failure;
    if (io->stopped || io->eof) return CLEARTTY_CLOSED;
    cleartty_screen *screen = &io->terminal.screen;
    if (screen->cols == cols && screen->rows == rows) return CLEARTTY_OK;
    if (io->screen_namespace == UINT64_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_screen candidate;
    cleartty_status status = cleartty_screen_init_with_history(io->allocator, &candidate, rows, cols,
        screen->history_capacity);
    if (status != CLEARTTY_OK) return status;
    status = cleartty_screen_copy_reflowed(screen, &candidate);
    if (status != CLEARTTY_OK) { cleartty_screen_destroy(&candidate); return status; }
    cleartty_screen previous = *screen;
    *screen = candidate;
    ++io->screen_namespace;
    selection_owner_forget(&io->selected);
    status = cleartty_posix_pty_resize(io->pty, cols, rows);
    cleartty_screen_destroy(&previous);
    return status == CLEARTTY_OK ? CLEARTTY_OK : fail(io, status);
}

cleartty_status cleartty_posix_termio_resize(cleartty_posix_termio *io, uint16_t cols, uint16_t rows) {
    if (io == NULL) return CLEARTTY_INVALID_ARGUMENT;
    lock_admission(io);
    const bool idle = io->resize_phase == RESIZE_EMPTY;
    const cleartty_status status = io->admission_status;
    unlock_admission(io);
    if (status != CLEARTTY_OK) return status;
    if (!idle) return CLEARTTY_INVALID_STATE;
    return resize_owner(io, cols, rows);
}

cleartty_status cleartty_posix_termio_poll_exit(cleartty_posix_termio *io, uint32_t *out_code) {
    if (io == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_posix_pty_poll_exit(io->pty, out_code);
}
cleartty_status cleartty_posix_termio_wait(cleartty_posix_termio *io, uint32_t *out_code) {
    if (io == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_posix_pty_wait(io->pty, out_code);
}
cleartty_status cleartty_posix_termio_wake(cleartty_posix_termio *io) {
    if (io == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_posix_pty_wake(io->pty);
}
cleartty_status cleartty_posix_termio_stop(cleartty_posix_termio *io) {
    if (io == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (io->retirement_status != CLEARTTY_OK) return io->retirement_status;
    if (io->stopped) return CLEARTTY_OK;
    lock_admission(io);
    io->stop_requested = true;
    if (io->admission_status == CLEARTTY_OK) io->admission_status = CLEARTTY_CLOSED;
    cancel_pending_resize(io, io->admission_status);
    unlock_admission(io);
    cleartty_status status = cleartty_posix_pty_close(io->pty);
    if (status == CLEARTTY_OK)
        status = cleartty_screen_set_synchronized_output(&io->terminal.screen, false);
    if (status != CLEARTTY_OK) {
        io->retirement_status = status;
        (void)fail(io, status);
        return status;
    }
    io->stopped = true;
    return CLEARTTY_OK;
}
void cleartty_posix_termio_destroy(cleartty_posix_termio *io) {
    if (io == NULL) return;
    const cleartty_status status = cleartty_posix_termio_stop(io);
    if (status != CLEARTTY_OK) {
        fprintf(stderr, "ClearTTY POSIX TermIO: destroy cannot retire PTY, status=%d, first_error=%d\n",
            (int)status, (int)io->failure);
        abort();
    }
    cleartty_posix_pty_destroy(io->pty);
    clipboard_owner_discard(&io->clipboard, io->allocator);
    notification_owner_discard(&io->notices, io->allocator);
    vec_alloc_destroy(io->ring_controls);
    cleartty_preedit_destroy(io->preedit);
    cleartty_terminal_destroy(&io->terminal);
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
    cleartty_render_state *snapshot;
    const cleartty_terminal_colors *colors;
    uint32_t rows, cols;
    size_t copied;
    int64_t scroll;
    stl_allocator allocator;
    size_t maximum;
    cleartty_owned_bytes *transcript;
    cleartty_history_info *history;
    cleartty_vt_input_modes *modes;
    cleartty_shell_directory *directory;
    cleartty_progress *progress;
    cleartty_notification *notice;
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
    const cleartty_link_snapshot *links;
    cleartty_link_snapshot **out_links;
    size_t link_index;
    bool *out_current;
    cleartty_selection_unit unit;
    bool finish, strict, *out_flag;
    cleartty_selection *out_selection;
    const uint32_t *query;
    size_t query_length;
    bool regex, backwards, restart, shell_output;
    cleartty_search_match *out_match;
    const cleartty_browse_request *browse;
    cleartty_browse_state *out_browse;
    cleartty_regex_capture_request *regex_capture;
    cleartty_regex_current_request *regex_current;
    vstr preedit_text;
    const uint8_t *attributes;
    size_t units, caret;
    uint32_t *exit_code;
    const clipboard_exchange_message *clipboard_message;
    cleartty_status clipboard_status;
    cleartty_status status;
} worker_request;

/* Managed service over the same owner pump. The gate protects published
 * worker completion and one synchronous terminal-state borrow. Never hold it
 * across the pump, request execution, child wait or thread join. The only
 * nested lock order is controller gate -> TermIO admission. */
struct cleartty_termio {
    stl_allocator allocator;
    cleartty_posix_termio *io;
    mtx_t gate;
    cnd_t changed;
    thrd_t thread;
    bool finished, joined;
    int event[2]; /* Stable from launch through join; gate protects the latch. */
    bool notification_pending;
    uint64_t activity;
    cleartty_status execution, shutdown_failure;
    worker_request *request;
};

static void worker_lock(cleartty_termio *worker) {
    if (mtx_lock(&worker->gate) != thrd_success) abort();
}
static void worker_unlock(cleartty_termio *worker) {
    if (mtx_unlock(&worker->gate) != thrd_success) abort();
}
static void worker_changed(cleartty_termio *worker) {
    if (cnd_broadcast(&worker->changed) != thrd_success) abort();
}
static void worker_wait_changed(cleartty_termio *worker) {
    if (cnd_wait(&worker->changed, &worker->gate) != thrd_success) abort();
}

/* Gate held. The pipe is a binary latch, not an event queue. Only this
 * service writes/reads it, and the borrowed descriptor is poll-only.
 * A broken private descriptor is an ownership invariant violation, not
 * permission to leave a GUI waiter blocked with a false success. */
static void worker_notify(cleartty_termio *worker) {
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
static void worker_activity(cleartty_termio *worker) {
    if (worker->activity == UINT64_MAX) abort();
    ++worker->activity;
    worker_notify(worker);
}

/* Owner snapshots bracketed mode and commits a complete paste claim.
 * The serialized controller is waiting for this request, so no competing
 * producer can use the input ring. The admission fence is still authoritative. */
static cleartty_status enqueue_paste_owner(cleartty_posix_termio *io, const uint8_t *bytes, size_t length) {
    static const uint8_t prefix[] = "\x1b[200~", suffix[] = "\x1b[201~";
    lock_admission(io);
    cleartty_status status = io->admission_status;
    if (status == CLEARTTY_OK && length != 0u) {
        const bool bracketed = io->terminal.screen.input_modes.bracketed_paste;
        const size_t framing = bracketed ? sizeof(prefix) + sizeof(suffix) - 2u : 0u;
        if (length >= CLEARTTY_POSIX_TERMIO_QUEUE_BYTES ||
            framing >= CLEARTTY_POSIX_TERMIO_QUEUE_BYTES - length) {
            status = CLEARTTY_CAPACITY_EXCEEDED;
        } else {
            const size_t total = length + framing;
            uint8_t *span = spsc_ring_write_acquire(io->input, total);
            if (span == NULL) status = CLEARTTY_CAPACITY_EXCEEDED;
            else {
                if (bracketed) {
                    memcpy(span, prefix, sizeof(prefix) - 1u);
                    memcpy(span + sizeof(prefix) - 1u, bytes, length);
                    memcpy(span + sizeof(prefix) - 1u + length, suffix, sizeof(suffix) - 1u);
                } else memcpy(span, bytes, length);
                spsc_ring_write_release(io->input, total);
                /* The owner is already awake; its next pump will observe input. */
            }
        }
    }
    unlock_admission(io);
    return status;
}

/* Count and copy through the existing bounded Screen transcript exporter.
 * Output is owned by the exact selected destination allocator. */
static cleartty_status copy_transcript_owner(const cleartty_screen *screen, stl_allocator allocator,
    size_t maximum, cleartty_owned_bytes *out) {
    size_t length = 0u;
    cleartty_owned_bytes text = {0};
    cleartty_status status = cleartty_screen_copy_transcript(screen, NULL, 0u, &length);
    if (status == CLEARTTY_CAPACITY_EXCEEDED) {
        status = owned_bytes_allocate(allocator, length, maximum, &text);
        if (status == CLEARTTY_OK)
            status = cleartty_screen_copy_transcript(screen, (char *)text.bytes.data, length + 1u, &length);
    }
    if (status == CLEARTTY_OK) *out = text;
    else cleartty_owned_bytes_destroy(&text);
    return status;
}

/* Sole terminal owner, also after verified native join. These are actual
 * shared Screen operations, not cached GUI values or optional stubs. */
static cleartty_status execute_worker_request(cleartty_posix_termio *io, worker_request *request) {
    /* Root exit observation belongs to lifecycle, not the terminal-data
     * error fence. It never consumes output or retires the group. */
    if (request->kind == WORKER_POLL_EXIT)
        return cleartty_posix_termio_poll_exit(io, request->exit_code);
    /* Release the controller's active record even if parsing failed during
     * its synchronous host callback. Preserve the first native error. */
    if (request->kind == WORKER_CLIPBOARD_FINISH) {
        clipboard_owner_finish(&io->clipboard, io->allocator);
        if (io->failure != CLEARTTY_OK) return io->failure;
        if (request->clipboard_status != CLEARTTY_OK && !io->eof)
            return fail(io, request->clipboard_status);
        return request->clipboard_status;
    }
    if (io->failure != CLEARTTY_OK) return io->failure;
    cleartty_screen *screen = &io->terminal.screen;
    switch (request->kind) {
    case WORKER_RENDER_DIMENSIONS:
        request->rows = screen->rows;
        request->cols = screen->cols;
        return CLEARTTY_OK;
    case WORKER_RENDER_METRICS:
        if (request->width == screen->cell_width && request->height == screen->cell_height)
            return CLEARTTY_OK;
        {
            const cleartty_status status = cleartty_screen_set_synchronized_output(screen, false);
            if (status != CLEARTTY_OK) return status;
        }
        screen->cell_width = request->width;
        screen->cell_height = request->height;
        cleartty_screen_mark_all_dirty(screen);
        return CLEARTTY_OK;
    case WORKER_RENDER_SYNC:
        return cleartty_posix_termio_sync(io, request->snapshot, &request->copied);
    case WORKER_RENDER_RELEASE:
        return cleartty_screen_set_synchronized_output(screen, false);
    case WORKER_RENDER_REBASE:
        return cleartty_screen_rebase_colors(screen, request->colors);
    case WORKER_HISTORY:
        *request->history = screen->alternate_active ? (cleartty_history_info){0} :
            (cleartty_history_info){screen->history_count, screen->history_capacity, screen->view_offset};
        return CLEARTTY_OK;
    case WORKER_SCROLL:
        (void)cleartty_screen_scroll_view(screen, request->scroll);
        return CLEARTTY_OK;
    case WORKER_TRANSCRIPT:
        return copy_transcript_owner(screen, request->allocator, request->maximum, request->transcript);
    case WORKER_INPUT_MODES:
        return cleartty_screen_input_modes(screen, request->modes);
    case WORKER_TITLE:
        request->title_length = io->title_length;
        request->title_generation = io->title_generation;
        request->title_reported = true;
        if (request->title_capacity <= io->title_length) return CLEARTTY_CAPACITY_EXCEEDED;
        memcpy(request->title, io->title, io->title_length + 1u);
        return CLEARTTY_OK;
    case WORKER_DIRECTORY:
        *request->directory = screen->shell_directory;
        return CLEARTTY_OK;
    case WORKER_PROGRESS:
        if (!cleartty_progress_valid(&screen->progress)) return CLEARTTY_INVALID_STATE;
        *request->progress = screen->progress;
        return CLEARTTY_OK;
    case WORKER_PASTE:
        return enqueue_paste_owner(io, request->input, request->input_length);
    case WORKER_COPY_TEXT:
        return cleartty_screen_copy_text(screen, request->destination, request->capacity, request->out_length);
    case WORKER_CURSOR:
        request->row = screen->cursor_row;
        request->col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
        return CLEARTTY_OK;
    case WORKER_COPY_HYPERLINK: {
        const cleartty_status status = cleartty_screen_copy_hyperlink(screen, request->row, request->col,
            request->destination, request->capacity, request->out_length);
        if (status == CLEARTTY_OK || status == CLEARTTY_CAPACITY_EXCEEDED)
            *request->out_generation = screen->generation;
        return status;
    }
    case WORKER_LINKS_SNAPSHOT:
        return cleartty_screen_links_snapshot(screen, request->out_links);
    case WORKER_LINK_CURRENT:
        return link_current_owner(screen, request->links, request->link_index, request->out_current);
    case WORKER_SELECTION_BEGIN: {
        if (io->stopped) return CLEARTTY_INVALID_STATE;
        bool repaint;
        return selection_owner_begin(&io->selected, screen, request->row, request->col,
            request->unit, &repaint);
    }
    case WORKER_SELECTION_EXTEND: {
        if (io->stopped) return CLEARTTY_INVALID_STATE;
        bool repaint;
        return selection_owner_extend(&io->selected, screen, request->scroll, request->row,
            request->col, request->finish, request->strict, request->out_flag, &repaint);
    }
    case WORKER_SELECTION_END:
        return selection_owner_end(&io->selected, screen);
    case WORKER_SELECTION_CLEAR:
        (void)selection_owner_clear(&io->selected, screen, request->out_flag);
        return CLEARTTY_OK;
    case WORKER_SELECTION_GET:
        *request->out_selection = selection_owner_projection(&io->selected, screen);
        return CLEARTTY_OK;
    case WORKER_SELECTION_COPY:
        return selection_owner_copy(&io->selected, screen,
            request->strict, request->destination, request->capacity, request->out_length);
    case WORKER_FIND:
        if (io->stopped) return CLEARTTY_INVALID_STATE;
        return navigation_find(&io->selected, screen, request->query, request->query_length,
            request->regex, request->backwards, request->restart, request->out_match);
    case WORKER_SHELL_ACTION:
        if (io->stopped) return CLEARTTY_INVALID_STATE;
        return navigation_shell_action(&io->selected, screen, request->shell_output,
            request->backwards, request->out_flag);
    case WORKER_BROWSE:
        if (io->stopped) return CLEARTTY_INVALID_STATE;
        return navigation_browse(&io->selected, screen, request->browse, request->out_browse);
    case WORKER_REGEX_CAPTURE:
        if (io->stopped) return CLEARTTY_INVALID_STATE;
        return navigation_regex_capture(io->allocator, screen, io->screen_namespace, request->regex_capture);
    case WORKER_REGEX_CURRENT:
        if (io->stopped) return CLEARTTY_INVALID_STATE;
        return navigation_regex_current(screen, io->screen_namespace, request->regex_current);
    case WORKER_PREEDIT:
        if (io->stopped) return CLEARTTY_INVALID_STATE;
        return cleartty_preedit_update(io->preedit, request->preedit_text,
            request->attributes, request->units, request->caret);
    case WORKER_IME_CURSOR:
        return preedit_owner_cursor(io->preedit, screen, &request->row, &request->col);
    case WORKER_CLIPBOARD_TAKE:
        if (io->stopped) return CLEARTTY_INVALID_STATE;
        request->clipboard_message = clipboard_owner_take(&io->clipboard);
        if (io->eof && request->clipboard_message != NULL) {
            clipboard_owner_finish(&io->clipboard, io->allocator);
            request->clipboard_message = NULL;
        }
        return CLEARTTY_OK;
    case WORKER_CLIPBOARD_FINISH:
        abort(); /* Dispatched before the terminal-data error fence. */
    case WORKER_NOTIFICATION:
        return notification_owner_take(&io->notices, request->notice);
    case WORKER_POLL_EXIT:
        abort(); /* Dispatched before the terminal-data error fence. */
    }
    abort();
}

/* Gate held, after a completed request. Composition is snapshot-only, so
 * its successful update wakes the renderer without touching Screen generation. */
static void publish_request_activity(cleartty_termio *worker, const worker_request *request,
    cleartty_status status, uint64_t generation) {
    if (status == CLEARTTY_OK && (worker->io->terminal.screen.generation != generation ||
        request->kind == WORKER_PREEDIT))
        worker_activity(worker);
}

static int worker_main(void *context) {
    cleartty_termio *worker = context;
    bool terminal = false;
    cleartty_status execution = CLEARTTY_OK;
    for (;;) {
        worker_lock(worker);
        if (worker->request != NULL) {
            worker_request *request = worker->request;
            worker_unlock(worker);
            const uint64_t generation = worker->io->terminal.screen.generation;
            const cleartty_status status = execute_worker_request(worker->io, request);
            worker_lock(worker);
            publish_request_activity(worker, request, status, generation);
            request->status = status;
            worker->request = NULL;
            worker_changed(worker);
        }
        if (terminal) {
            worker->execution = worker->io->failure != CLEARTTY_OK
                ? worker->io->failure : execution;
            worker->finished = true;
            worker_notify(worker);
            worker_changed(worker);
            worker_unlock(worker);
            return 0;
        }
        worker_unlock(worker);
        const uint64_t generation = worker->io->terminal.screen.generation;
        cleartty_posix_termio_tick tick;
        const cleartty_status status = cleartty_posix_termio_pump(worker->io, UINT32_MAX, &tick);
        if (status != CLEARTTY_OK) {
            execution = status == CLEARTTY_CLOSED && worker->io->stopped &&
                worker->io->failure == CLEARTTY_OK ? CLEARTTY_OK : status;
            terminal = true;
        } else if (tick.eof) {
            /* EOF is not a license to terminate a naturally exiting child. */
            terminal = true;
        }
        worker_lock(worker);
        if (status == CLEARTTY_OK && (tick.read_bytes != 0u || tick.resized ||
            worker->io->terminal.screen.generation != generation))
            worker_activity(worker);
        worker_changed(worker); /* The pump may have published a resize ACK. */
        worker_unlock(worker);
    }
}

static cleartty_status thread_error(int status) {
    return status == thrd_nomem ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_termio_launch(stl_allocator allocator,
    const cleartty_session_options *options, cleartty_termio **out) {
    if (!allocator_valid(allocator) || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    const cleartty_status admission = validate_posix_launch(options, true);
    if (admission != CLEARTTY_OK) return admission;
    *out = NULL;
    void *storage = NULL;
    size_t bytes;
    cleartty_status status = array_allocate(allocator, 1u, sizeof(cleartty_termio),
        &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    cleartty_termio *worker = storage;
    worker->allocator = allocator;
    worker->event[0] = worker->event[1] = -1;
    int rc = mtx_init(&worker->gate, mtx_plain);
    if (rc != thrd_success) { status = thread_error(rc); goto free_owner; }
    rc = cnd_init(&worker->changed);
    if (rc != thrd_success) { status = thread_error(rc); goto free_gate; }
    if (!private_pipe(worker->event, true)) {
        status = CLEARTTY_DEPENDENCY_ERROR;
        goto free_condition;
    }
    status = launch_owner(allocator, options, &worker->io);
    if (status != CLEARTTY_OK) goto free_condition;
    rc = thrd_create(&worker->thread, worker_main, worker);
    if (rc != thrd_success) {
        status = thread_error(rc);
        cleartty_posix_termio_destroy(worker->io);
        goto free_condition;
    }
    *out = worker;
    return CLEARTTY_OK;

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

cleartty_status cleartty_termio_enqueue_input(cleartty_termio *worker,
    const uint8_t *bytes, size_t length) {
    if (worker == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    return cleartty_posix_termio_enqueue_input(worker->io, bytes, length);
}

cleartty_status cleartty_termio_resize(cleartty_termio *worker,
    uint16_t cols, uint16_t rows) {
    if (worker == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    uint64_t token;
    cleartty_status status = cleartty_posix_termio_request_resize(worker->io, cols, rows, &token);
    if (status == CLEARTTY_OK) {
        cleartty_status applied;
        for (;;) {
            status = cleartty_posix_termio_take_resize(worker->io, token, &applied);
            if (status != CLEARTTY_TIMEOUT) break;
            /* A terminating pump must terminalize every admitted request. */
            if (worker->finished) abort();
            worker_wait_changed(worker);
        }
        if (status == CLEARTTY_OK) status = applied;
    }
    worker_unlock(worker);
    return status;
}

cleartty_status cleartty_posix_termio_worker_wait_activity(cleartty_termio *worker,
    uint64_t after, uint64_t *out_sequence) {
    if (worker == NULL || out_sequence == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    cleartty_status status = CLEARTTY_INVALID_ARGUMENT;
    if (after <= worker->activity) {
        while (worker->activity == after && !worker->finished)
            worker_wait_changed(worker);
        if (worker->finished && worker->execution != CLEARTTY_OK)
            status = worker->execution;
        else if (worker->activity > after) {
            *out_sequence = worker->activity;
            status = CLEARTTY_OK;
        } else status = CLEARTTY_CLOSED;
    }
    worker_unlock(worker);
    return status;
}

cleartty_status cleartty_posix_termio_worker_activity_fd(cleartty_termio *worker,
    int *out_fd) {
    if (worker == NULL || out_fd == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    *out_fd = worker->event[0];
    return CLEARTTY_OK;
}

/* Gate held. No other producer or consumer can interleave the byte removal
 * with the snapshot and latch reset. A later publication makes it readable. */
static cleartty_status take_notification(cleartty_termio *worker,
    cleartty_posix_termio_notification *out) {
    if (!worker->notification_pending)
        return worker->finished ? CLEARTTY_CLOSED : CLEARTTY_TIMEOUT;
    uint8_t byte;
    ssize_t count;
    do { count = read(worker->event[0], &byte, 1u); } while (count < 0 && errno == EINTR);
    if (count != 1 || byte != 1u) {
        const int error = errno;
        fprintf(stderr, "ClearTTY POSIX worker: notification read returned %ld, errno=%d\n",
            (long)count, error);
        abort();
    }
    *out = (cleartty_posix_termio_notification){
        .sequence = worker->activity, .finished = worker->finished,
        .execution = worker->finished ? worker->execution : CLEARTTY_OK
    };
    worker->notification_pending = false;
    return CLEARTTY_OK;
}

cleartty_status cleartty_posix_termio_worker_wait_notification(cleartty_termio *worker,
    uint32_t timeout_ms, cleartty_posix_termio_notification *out) {
    if (worker == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    cleartty_status status = take_notification(worker, out);
    worker_unlock(worker);
    if (status != CLEARTTY_TIMEOUT || timeout_ms == 0u) return status;
    struct pollfd fd = {.fd = worker->event[0], .events = POLLIN};
    status = poll_ready(&fd, 1u, timeout_ms);
    if (status != CLEARTTY_OK) return status;
    if ((fd.revents & (POLLNVAL | POLLHUP | POLLERR)) != 0 ||
        (fd.revents & POLLIN) == 0)
        return CLEARTTY_DEPENDENCY_ERROR;
    worker_lock(worker);
    status = take_notification(worker, out);
    worker_unlock(worker);
    /* The sole controller is the sole consumer. Readiness cannot vanish. */
    if (status != CLEARTTY_OK) abort();
    return CLEARTTY_OK;
}

cleartty_status cleartty_posix_termio_worker_poll(cleartty_termio *worker,
    cleartty_status *out_execution) {
    if (worker == NULL || out_execution == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    const bool finished = worker->finished;
    if (finished) *out_execution = worker->execution;
    worker_unlock(worker);
    return finished ? CLEARTTY_OK : CLEARTTY_TIMEOUT;
}

static cleartty_status worker_join(cleartty_termio *worker) {
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    if (worker->joined) return CLEARTTY_OK;
    int result;
    if (thrd_join(worker->thread, &result) != thrd_success) {
        worker->shutdown_failure = CLEARTTY_DEPENDENCY_ERROR;
        return worker->shutdown_failure;
    }
    if (result != 0 || !worker->finished || worker->request != NULL) abort();
    worker->joined = true;
    return CLEARTTY_OK;
}

cleartty_status cleartty_posix_termio_worker_join(cleartty_termio *worker,
    cleartty_status *out_execution) {
    if (worker == NULL || out_execution == NULL) return CLEARTTY_INVALID_ARGUMENT;
    const cleartty_status status = worker_join(worker);
    if (status == CLEARTTY_OK) *out_execution = worker->execution;
    return status;
}

/* The existing owner handoff covers RenderSource and Session state. A single serialized controller owns the stack request until
 * acknowledgement; after join the same operation runs on the transferred
 * owner. No gate held during parser, Screen or allocator execution. */
static cleartty_status worker_call(cleartty_termio *worker, worker_request *request) {
    if (worker == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    if (worker->finished) {
        worker_unlock(worker);
        cleartty_status status = worker_join(worker);
        if (status != CLEARTTY_OK) return status;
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
    cleartty_status status = notify_owner(worker->io);
    unlock_admission(worker->io);
    if (status == CLEARTTY_OK) {
        while (worker->request != NULL) worker_wait_changed(worker);
        status = request->status;
    } else {
        /* Still under gate: the worker cannot have taken this borrow. */
        worker->request = NULL;
    }
    worker_unlock(worker);
    return status;
}

cleartty_status cleartty_termio_sync_render_state(cleartty_termio *worker,
    cleartty_render_state *state, size_t *out_rows) {
    if (state == NULL || out_rows == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_RENDER_SYNC, .snapshot = state};
    const cleartty_status status = worker_call(worker, &request);
    if (status == CLEARTTY_OK) *out_rows = request.copied;
    return status;
}

/* Implement the existing Session-facing TermIO operations on the same
 * real managed identity. Full Session facet admission remains separate. */
cleartty_status cleartty_termio_history_info(cleartty_termio *io, cleartty_history_info *out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_HISTORY, .history = out};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_scroll_view(cleartty_termio *io, int64_t rows) {
    worker_request request = {.kind = WORKER_SCROLL, .scroll = rows};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_copy_transcript(stl_allocator allocator, cleartty_termio *io,
    size_t maximum, cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || out == NULL || maximum > CLEARTTY_TRANSCRIPT_MAX_BYTES)
        return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    worker_request request = {.kind = WORKER_TRANSCRIPT, .allocator = allocator,
        .maximum = maximum, .transcript = out};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_input_modes(cleartty_termio *io, cleartty_vt_input_modes *out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_INPUT_MODES, .modes = out};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_copy_title(cleartty_termio *io, char *destination, size_t capacity,
    size_t *out_length, uint64_t *out_generation) {
    if (destination == NULL || out_length == NULL || out_generation == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_TITLE, .title = destination, .title_capacity = capacity};
    const cleartty_status status = worker_call(io, &request);
    if (request.title_reported && (status == CLEARTTY_OK || status == CLEARTTY_CAPACITY_EXCEEDED)) {
        *out_length = request.title_length;
        *out_generation = request.title_generation;
    }
    return status;
}
cleartty_status cleartty_termio_directory(cleartty_termio *io, cleartty_shell_directory *out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_DIRECTORY, .directory = out};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_progress(cleartty_termio *io, cleartty_progress *out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_PROGRESS, .progress = out};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_enqueue_paste(cleartty_termio *io, const uint8_t *bytes, size_t length) {
    if (length != 0u && bytes == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_PASTE, .input = bytes, .input_length = length};
    return worker_call(io, &request);
}

cleartty_status cleartty_termio_copy_text(cleartty_termio *io, char *destination,
    size_t capacity, size_t *out_length) {
    worker_request request = {.kind = WORKER_COPY_TEXT, .destination = destination,
        .capacity = capacity, .out_length = out_length};
    return worker_call(io, &request);
}

cleartty_status cleartty_termio_cursor(cleartty_termio *io, uint32_t *out_row, uint32_t *out_col) {
    if (out_row == NULL || out_col == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_CURSOR};
    const cleartty_status status = worker_call(io, &request);
    if (status == CLEARTTY_OK) { *out_row = request.row; *out_col = request.col; }
    return status;
}

cleartty_status cleartty_termio_copy_hyperlink(cleartty_termio *io, uint32_t row, uint32_t col,
    char *destination, size_t capacity, size_t *out_length, uint64_t *out_generation) {
    if (out_generation == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_COPY_HYPERLINK, .row = row, .col = col,
        .destination = destination, .capacity = capacity, .out_length = out_length,
        .out_generation = out_generation};
    return worker_call(io, &request);
}

cleartty_status cleartty_termio_links_snapshot(cleartty_termio *io, cleartty_link_snapshot **out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_LINKS_SNAPSHOT, .out_links = out};
    return worker_call(io, &request);
}

cleartty_status cleartty_termio_link_current(cleartty_termio *io, const cleartty_link_snapshot *snapshot,
    size_t index, bool *out_current) {
    if (snapshot == NULL || out_current == NULL ||
        snapshot->count > CLEARTTY_LINK_MAX_VISIBLE_TARGETS || index >= snapshot->count)
        return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_LINK_CURRENT, .links = snapshot,
        .link_index = index, .out_current = out_current};
    return worker_call(io, &request);
}

cleartty_status cleartty_termio_selection_begin(cleartty_termio *io, uint32_t row, uint32_t col) {
    return cleartty_termio_selection_begin_unit(io, row, col, CLEARTTY_SELECT_CHARACTER);
}
cleartty_status cleartty_termio_selection_begin_unit(cleartty_termio *io, uint32_t row, uint32_t col, cleartty_selection_unit unit) {
    worker_request request = {.kind = WORKER_SELECTION_BEGIN, .row = row, .col = col, .unit = unit};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_selection_update(cleartty_termio *io, uint32_t row, uint32_t col, bool finish) {
    bool dragging;
    worker_request request = {.kind = WORKER_SELECTION_EXTEND, .row = row, .col = col,
        .finish = finish, .strict = true, .out_flag = &dragging};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_selection_drag(cleartty_termio *io, int64_t scroll_rows,
    uint32_t row, uint32_t col, bool finish, bool *out_dragging) {
    if (out_dragging == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_SELECTION_EXTEND, .scroll = scroll_rows,
        .row = row, .col = col, .finish = finish, .out_flag = out_dragging};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_selection_end(cleartty_termio *io) {
    worker_request request = {.kind = WORKER_SELECTION_END};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_selection_clear(cleartty_termio *io, bool *out_cleared) {
    if (out_cleared == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_SELECTION_CLEAR, .out_flag = out_cleared};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_selection_get(cleartty_termio *io, cleartty_selection *out_selection) {
    if (out_selection == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_SELECTION_GET, .out_selection = out_selection};
    return worker_call(io, &request);
}
static cleartty_status termio_copy_selection_mode(cleartty_termio *io, bool selection_only,
    char *destination, size_t capacity, size_t *out_length) {
    worker_request request = {.kind = WORKER_SELECTION_COPY, .strict = selection_only, .destination = destination,
        .capacity = capacity, .out_length = out_length};
    return worker_call(io, &request);
}

cleartty_status cleartty_termio_copy_for_clipboard(cleartty_termio *io, char *destination,
    size_t capacity, size_t *out_length) {
    return termio_copy_selection_mode(io, false, destination, capacity, out_length);
}

cleartty_status termio_copy_selection(cleartty_termio *io, char *destination,
    size_t capacity, size_t *out_length) {
    return termio_copy_selection_mode(io, true, destination, capacity, out_length);
}

static cleartty_status termio_find_mode(cleartty_termio *io, vstr query, bool regex,
    bool backwards, bool restart, cleartty_search_match *out_match) {
    if (io == NULL || out_match == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t scalars[CLEARTTY_SEARCH_MAX_CODEPOINTS];
    size_t length;
    const cleartty_status status = navigation_decode(query, scalars, &length);
    if (status != CLEARTTY_OK) return status;
    worker_request request = {.kind = WORKER_FIND, .query = scalars, .query_length = length,
        .regex = regex, .backwards = backwards, .restart = restart, .out_match = out_match};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_find(cleartty_termio *io, vstr query, bool backwards, bool restart,
    cleartty_search_match *out_match) {
    return termio_find_mode(io, query, false, backwards, restart, out_match);
}
cleartty_status cleartty_termio_find_regex(cleartty_termio *io, vstr pattern, bool backwards, bool restart,
    cleartty_search_match *out_match) {
    return termio_find_mode(io, pattern, true, backwards, restart, out_match);
}
cleartty_status cleartty_termio_shell_action(cleartty_termio *io, bool output, bool backwards, bool *out_changed) {
    if (out_changed == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_SHELL_ACTION, .shell_output = output,
        .backwards = backwards, .out_flag = out_changed};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_browse(cleartty_termio *io, const cleartty_browse_request *request, cleartty_browse_state *out) {
    if (out == NULL || !cleartty_browse_request_valid(request)) return CLEARTTY_INVALID_ARGUMENT;
    worker_request operation = {.kind = WORKER_BROWSE, .browse = request, .out_browse = out};
    return worker_call(io, &operation);
}
cleartty_status cleartty_termio_regex_capture(cleartty_termio *io, cleartty_regex_capture_request *request) {
    if (io == NULL || request == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (request->snapshot != NULL || request->namespace_id != 0u) return CLEARTTY_INVALID_STATE;
    worker_request operation = {.kind = WORKER_REGEX_CAPTURE, .regex_capture = request};
    return worker_call(io, &operation);
}
cleartty_status cleartty_termio_regex_current(cleartty_termio *io, cleartty_regex_current_request *request) {
    if (io == NULL || request == NULL || request->snapshot == NULL || request->namespace_id == 0u ||
        request->index >= cleartty_regex_snapshot_count(request->snapshot)) return CLEARTTY_INVALID_ARGUMENT;
    worker_request operation = {.kind = WORKER_REGEX_CURRENT, .regex_current = request};
    return worker_call(io, &operation);
}

cleartty_status cleartty_termio_preedit(cleartty_termio *io, vstr text, const uint8_t *attributes,
    size_t units, size_t caret) {
    worker_request request = {.kind = WORKER_PREEDIT, .preedit_text = text,
        .attributes = attributes, .units = units, .caret = caret};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_ime_cursor(cleartty_termio *io, uint32_t *out_row, uint32_t *out_col) {
    if (out_row == NULL || out_col == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_IME_CURSOR};
    const cleartty_status status = worker_call(io, &request);
    if (status == CLEARTTY_OK) { *out_row = request.row; *out_col = request.col; }
    return status;
}

cleartty_status cleartty_termio_service_clipboard(cleartty_termio *io, const cleartty_clipboard_port *port) {
    if (io == NULL || !cleartty_clipboard_port_valid(port)) return CLEARTTY_INVALID_ARGUMENT;
    worker_request take = {.kind = WORKER_CLIPBOARD_TAKE};
    cleartty_status status = worker_call(io, &take);
    if (status != CLEARTTY_OK || take.clipboard_message == NULL) return status;
    /* The actual port runs here on the controller, outside the worker and
     * gate. Its borrowed record remains pinned and charged until the ACK. */
    cleartty_owned_bytes reply = {0};
    status = clipboard_message_exchange(take.clipboard_message, io->allocator, port, &reply);
    if (status == CLEARTTY_OK && take.clipboard_message->query)
        status = cleartty_termio_enqueue_input(io, (const uint8_t *)reply.bytes.data, reply.bytes.len);
    cleartty_owned_bytes_destroy(&reply);
    worker_request finish = {.kind = WORKER_CLIPBOARD_FINISH, .clipboard_status = status};
    /* On failed wake the active record still belongs to the native owner;
     * retirement frees it only after the controller borrow has ended. */
    return worker_call(io, &finish);
}
cleartty_status cleartty_termio_notification(cleartty_termio *io, cleartty_notification *out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_NOTIFICATION, .notice = out};
    return worker_call(io, &request);
}

cleartty_status cleartty_termio_dimensions(cleartty_termio *io, uint32_t *rows, uint32_t *cols) {
    if (rows == NULL || cols == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_RENDER_DIMENSIONS};
    const cleartty_status status = worker_call(io, &request);
    if (status == CLEARTTY_OK) { *rows = request.rows; *cols = request.cols; }
    return status;
}
cleartty_status cleartty_termio_set_cell_metrics(cleartty_termio *io, uint32_t width, uint32_t height) {
    if (width == 0u || width > 4096u || height == 0u || height > 4096u)
        return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_RENDER_METRICS, .width = width, .height = height};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_end_synchronized_output(cleartty_termio *io) {
    worker_request request = {.kind = WORKER_RENDER_RELEASE};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_rebase_colors(cleartty_termio *io, const cleartty_terminal_colors *colors) {
    if (colors == NULL || !cleartty_terminal_colors_valid(*colors)) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_RENDER_REBASE, .colors = colors};
    return worker_call(io, &request);
}
cleartty_status cleartty_termio_poll_exit(cleartty_termio *io, uint32_t *out_code) {
    if (out_code == NULL) return CLEARTTY_INVALID_ARGUMENT;
    worker_request request = {.kind = WORKER_POLL_EXIT, .exit_code = out_code};
    return worker_call(io, &request);
}
cleartty_status cleartty_posix_termio_worker_wait_exit(cleartty_termio *worker,
    uint32_t *out_code) {
    if (worker == NULL || out_code == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    if (!worker->joined) return CLEARTTY_INVALID_STATE;
    return cleartty_posix_termio_wait(worker->io, out_code);
}

cleartty_status cleartty_termio_stop(cleartty_termio *worker) {
    if (worker == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->shutdown_failure != CLEARTTY_OK) return worker->shutdown_failure;
    worker_lock(worker);
    cleartty_status status = CLEARTTY_OK;
    if (!worker->finished) {
        lock_admission(worker->io);
        status = publish_stop_locked(worker->io);
        unlock_admission(worker->io);
    }
    worker_unlock(worker);
    if (status == CLEARTTY_OK) status = worker_join(worker);
    if (status == CLEARTTY_OK) status = cleartty_posix_termio_stop(worker->io);
    if (status != CLEARTTY_OK) worker->shutdown_failure = status;
    return status;
}
void cleartty_termio_destroy(cleartty_termio *worker) {
    if (worker == NULL) return;
    if (cleartty_termio_stop(worker) != CLEARTTY_OK) abort();
    cleartty_posix_termio_destroy(worker->io);
    release_fd(worker->event[0]);
    release_fd(worker->event[1]);
    cnd_destroy(&worker->changed);
    mtx_destroy(&worker->gate);
    stl_allocator allocator = worker->allocator;
    allocator.deallocate(allocator.context, worker, sizeof(*worker));
}
