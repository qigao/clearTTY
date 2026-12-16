#include <cleartty/pty.h>
#include <cleartty/terminal.h>
#include <cleartty/transcript.h>
#include <cleartty/termio.h>
#include <cleartty/hyperlink.h>
#include "../link_current_internal.h"
#include "../termio_selection_internal.h"
#include "../../term/navigation_owner_internal.h"
#include "../../term/preedit_owner_internal.h"
#include "../../term/clipboard_owner_internal.h"
#include "../../term/notification_owner_internal.h"
#include "image_media_win32.h"
#include "../../common/owned_bytes_internal.h"

#include <stdlib.h>
#include <string.h>
#include <cstl/vec_alloc.h>
#include <queue/spsc_ring.h>
#include <windows.h>
#include <core/vstr.h>

/* Private valid handles: failure is an ownership invariant violation. */
static void termio_release_handle(HANDLE handle) {
    if (!CloseHandle(handle)) abort();
}
static bool termio_cancel_io(HANDLE thread) {
    /* No pending request is an explicit OS outcome, not cancellation failure.
     * Cancellation never replaces joining the thread before releasing storage. */
    return CancelSynchronousIo(thread) != 0 || GetLastError() == ERROR_NOT_FOUND;
}

enum {
    TERMIO_RUNNING = 1,
    TERMIO_STOPPING = 2,
    TERMIO_STOPPED = 3,
    TERMIO_READ_CAPACITY = 16384,
    TERMIO_INPUT_CAPACITY = 65536,
    TERMIO_RING_COUNT = 2,
    /* The Salts ring reserves one byte to distinguish full from empty. */
    TERMIO_INPUT_MAX_BYTES = TERMIO_INPUT_CAPACITY - 1
};
struct cleartty_termio {
    stl_allocator allocator; /* Immutable through reader/writer join and final free. */
    cleartty_pty *pty;
    cleartty_terminal terminal;
    uint64_t screen_namespace; /* terminal_lock; nonzero, replacement only, never wraps. */
    cleartty_preedit *preedit;
    CRITICAL_SECTION terminal_lock;
    CRITICAL_SECTION write_lock;
    HANDLE damage_event;
    HANDLE reader_thread;
    HANDLE writer_thread;
    HANDLE input_event;
    spsc_ring *input_ring;
    spsc_ring *reply_ring;
    notification_queue_owner notices; /* terminal_lock; enabled policy only. */
    clipboard_owner clipboard; /* terminal_lock; includes controller borrow. */
    vec_alloc_t *ring_controls; /* Frozen after both aligned elements initialize. */
    uint8_t input_storage[TERMIO_INPUT_CAPACITY];
    uint8_t reply_storage[TERMIO_INPUT_CAPACITY];
    volatile LONG input_mode;
    volatile LONG lifecycle;
    cleartty_status reader_status;
    selection_owner selected;
    vec_alloc_t *title;
    size_t title_length;
    uint64_t title_generation;
    struct {
        uint64_t fingerprint, until;
        uint32_t remaining;
        uint16_t wrap[CLEARTTY_MAX_SCREEN_ROWS];
        uint16_t prefix;
    } repaint;
};

/* ConPTY sometimes repaints a reflowed grid using absolute cursor positions.
 * That drops the soft breaks, even though the text is unchanged. Restore them
 * only on an exact grid fingerprint match, never replaying any PTY data. */
static uint64_t repaint_fingerprint(const cleartty_screen *screen) {
    uint64_t hash = UINT64_C(14695981039346656037);
    if (screen->history_count) {
        uint32_t slot = (screen->history_start + screen->history_count - 1u) % screen->history_capacity;
        const cleartty_cell *prefix = screen->history_cells + (size_t)slot * screen->cols;
        for (uint32_t i = 0; i < screen->cols; ++i)
            hash = (hash ^ prefix[i].codepoint) * UINT64_C(1099511628211);
    }
    for (size_t i = 0; i < (size_t)screen->rows * screen->cols; ++i)
        hash = (hash ^ screen->cells[i].codepoint) * UINT64_C(1099511628211);
    return hash;
}

static void remember_wraps(cleartty_termio *termio) {
    cleartty_screen *screen = &termio->terminal.screen;
    termio->repaint.until = 0;
    if (!screen->history_sink.append || screen->alternate_active) return;
    termio->repaint.prefix = 0;
    if (screen->history_count) {
        uint32_t slot = (screen->history_start + screen->history_count - 1u) % screen->history_capacity;
        termio->repaint.prefix = (uint16_t)screen->history_row_states[slot].wrap_at;
    }
    bool wrapped = termio->repaint.prefix != 0;
    for (uint32_t i = 0; i < screen->rows; ++i) {
        termio->repaint.wrap[i] = (uint16_t)screen->row_states[i].wrap_at;
        wrapped |= termio->repaint.wrap[i] != 0;
    }
    if (wrapped) {
        termio->repaint.fingerprint = repaint_fingerprint(screen);
        termio->repaint.remaining = 1u + 4000000u / (screen->rows * screen->cols);
        termio->repaint.until = GetTickCount64() + 500u;
    }
}

static void restore_wraps(cleartty_termio *termio) {
    cleartty_screen *screen = &termio->terminal.screen;
    if (!termio->repaint.until || screen->alternate_active) return;
    if (!termio->repaint.remaining || GetTickCount64() > termio->repaint.until) {
        termio->repaint.until = 0;
        return;
    }
    --termio->repaint.remaining;
    if (repaint_fingerprint(screen) != termio->repaint.fingerprint) return;
    if (screen->history_count && termio->repaint.prefix) {
        uint32_t slot = (screen->history_start + screen->history_count - 1u) % screen->history_capacity;
        // An erase can change the row token when it severs a soft wrap.
        if (!screen->history_row_states[slot].wrap_at && screen->history_row_states[slot].used >= termio->repaint.prefix)
            screen->history_row_states[slot].wrap_at = termio->repaint.prefix;
    }
    for (uint32_t i = 0; i < screen->rows; ++i)
        if (termio->repaint.wrap[i]) screen->row_states[i].wrap_at = termio->repaint.wrap[i];
    termio->repaint.until = 0;
}

/* Reader callback under terminal_lock. Storage is allocated before either I/O
 * thread starts; title publication never allocates or calls into the GUI. */
static cleartty_status termio_title(void *context, const uint8_t *bytes, size_t length) {
    cleartty_termio *termio = context;
    size_t previous;
    if (termio->title == NULL || length > CLEARTTY_VT_MAX_TITLE_BYTES) return CLEARTTY_INVALID_STATE;
    previous = termio->title_length;
    char *target=vec_alloc_at(termio->title,0u);
    if (termio->title_generation != 0u && previous == length &&
        memcmp(target, bytes, length) == 0) return CLEARTTY_OK;
    if (termio->title_generation == UINT64_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(target, bytes, length); target[length]='\0';
    termio->title_length=length;
    ++termio->title_generation;
    return CLEARTTY_OK;
}

/* Parser/reader is the sole reply producer. Callback runs under terminal_lock,
 * copies before returning, and never writes to the blocking pipe itself. */
static cleartty_status termio_reply(void *context, const uint8_t *bytes, size_t length) {
    cleartty_termio *termio = context;
    uint8_t *output;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != TERMIO_RUNNING)
        return CLEARTTY_INVALID_STATE;
    if (length > TERMIO_INPUT_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    output = spsc_ring_write_acquire(termio->reply_ring, length);
    if (output == NULL) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(output, bytes, length);
    spsc_ring_write_release(termio->reply_ring, length);
    return SetEvent(termio->input_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

/* Parser callback under terminal_lock. Native wake follows shared queue
 * publication; the GUI controller alone calls the clipboard port. */
static cleartty_status termio_clipboard(void *context, const cleartty_osc52_request *request) {
    cleartty_termio *io = context;
    const cleartty_status status = clipboard_owner_enqueue(&io->clipboard, io->allocator, request);
    if (status != CLEARTTY_OK) return status;
    return SetEvent(io->damage_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

/* Reader under terminal_lock. Copy one admitted value and publish the
 * native wake; no allocation or native notification UI runs here. */
static cleartty_status termio_notification_enqueue(void *context,const cleartty_notification *value) {
    cleartty_termio *io = context;
    const cleartty_status status = notification_owner_enqueue(&io->notices, value);
    if (status != CLEARTTY_OK) return status;
    return SetEvent(io->damage_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

static cleartty_status termio_send(cleartty_termio *termio, const uint8_t *bytes,
                                  size_t length, size_t *written) {
    cleartty_status status;
    /* Legacy synchronous input and the worker cannot write the same pipe
     * concurrently. Neither blocking path holds terminal_lock. */
    EnterCriticalSection(&termio->write_lock);
    status = cleartty_pty_write(termio->pty, bytes, length, written);
    LeaveCriticalSection(&termio->write_lock);
    return status;
}

static cleartty_status termio_send_ring(cleartty_termio *termio, spsc_ring *ring, bool *worked) {
    size_t available = 0u, written = 0u;
    uint8_t *bytes = spsc_ring_read_acquire(ring, &available);
    cleartty_status status;
    if (bytes == NULL || available == 0u) return CLEARTTY_OK;
    *worked = true;
    status = termio_send(termio, bytes, available, &written);
    spsc_ring_read_release(ring, available);
    return status == CLEARTTY_OK && written != available ? CLEARTTY_IO_ERROR : status;
}

static DWORD WINAPI termio_writer(void *context) {
    cleartty_termio *termio = (cleartty_termio *)context;
    while (InterlockedCompareExchange(&termio->lifecycle, 0, 0) ==
           TERMIO_RUNNING) {
        bool worked = false;
        /* At most one span per channel per turn: replies get the next boundary,
         * but a continuous query stream cannot starve admitted GUI input. */
        cleartty_status status = termio_send_ring(termio, termio->reply_ring, &worked);
        if (status == CLEARTTY_OK) status = termio_send_ring(termio, termio->input_ring, &worked);
        if (status != CLEARTTY_OK) {
            EnterCriticalSection(&termio->terminal_lock);
            if (termio->reader_status == CLEARTTY_OK &&
                InterlockedCompareExchange(&termio->lifecycle, 0, 0) ==
                    TERMIO_RUNNING) termio->reader_status = status;
            LeaveCriticalSection(&termio->terminal_lock);
            (void)SetEvent(termio->damage_event);
            break;
        }
        if (!worked && WaitForSingleObject(termio->input_event, INFINITE) != WAIT_OBJECT_0)
            break;
    }
    return 0u;
}

static DWORD WINAPI termio_reader(void *context) {
    cleartty_termio *termio = (cleartty_termio *)context;
    uint8_t buffer[TERMIO_READ_CAPACITY];
    BOOL parse_enabled = TRUE;

    for (;;) {
        size_t read_count = 0u;
        /* Older Windows versions can wait for this pipe to drain in
         * ClosePseudoConsole. Keep reading through STOPPING. */
        cleartty_status status = cleartty_pty_read(termio->pty, buffer, sizeof(buffer),
                                         &read_count);
        if (status != CLEARTTY_OK) {
            if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) ==
                TERMIO_STOPPING) {
                status = CLEARTTY_OK;
            }
            EnterCriticalSection(&termio->terminal_lock);
            cleartty_status release = cleartty_screen_set_synchronized_output(&termio->terminal.screen,false);
            if (release != CLEARTTY_OK) status = release;
            if (termio->reader_status == CLEARTTY_OK)
                termio->reader_status = status;
            LeaveCriticalSection(&termio->terminal_lock);
            (void)SetEvent(termio->damage_event);
            return 0u;
        }

        if (parse_enabled) {
            cleartty_status terminal_status;
            uint64_t generation;
            EnterCriticalSection(&termio->terminal_lock);
            if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
                TERMIO_RUNNING) {
                parse_enabled = FALSE;
                LeaveCriticalSection(&termio->terminal_lock);
                continue;
            }
            /* A failed native resize has already published its new geometry.
             * Keep draining until the lifecycle owner retires the session, but
             * never keep mutating a terminal whose first error is latched. */
            if (termio->reader_status != CLEARTTY_OK && termio->reader_status != CLEARTTY_CLOSED) {
                parse_enabled = FALSE;
                LeaveCriticalSection(&termio->terminal_lock);
                continue;
            }
            generation = termio->terminal.screen.generation;
            uint32_t image_delay;
            terminal_status = cleartty_terminal_advance_time(&termio->terminal, GetTickCount64(), &image_delay);
            if (terminal_status == CLEARTTY_OK) terminal_status = cleartty_terminal_feed(&termio->terminal, buffer,
                                                 read_count);
            restore_wraps(termio);
            if ((termio->selected.selection.active || termio->selected.selection_dragging) &&
                generation != termio->terminal.screen.generation) {
                selection_owner_revalidate(&termio->selected, &termio->terminal.screen);
            }
            if (terminal_status != CLEARTTY_OK) {
                cleartty_status release = cleartty_screen_set_synchronized_output(&termio->terminal.screen,false);
                if (release != CLEARTTY_OK) terminal_status = release;
                if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) == TERMIO_RUNNING &&
                    (termio->reader_status == CLEARTTY_OK || termio->reader_status == CLEARTTY_CLOSED))
                    termio->reader_status = terminal_status;
                parse_enabled = FALSE;
            }
            LeaveCriticalSection(&termio->terminal_lock);
            (void)SetEvent(termio->damage_event);
        }
    }
}

cleartty_status cleartty_termio_create(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
                             cleartty_termio **out_termio) {
    return cleartty_termio_create_with_history(allocator, cols, rows, command_line,
                                            CLEARTTY_HISTORY_DEFAULT_ROWS, out_termio);
}

static cleartty_status termio_construct(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
    vstr directory, uint32_t history_rows, uint32_t cell_width, uint32_t cell_height,
    vstr transcript, cleartty_cursor_style cursor_style, cleartty_terminal_colors colors, unsigned clipboard_permissions, bool keyboard_protocol,
    cleartty_notification_policy notifications, cleartty_history_sink history_sink,
    cleartty_termio **out_termio) {
    cleartty_termio *termio;
    cleartty_status status;
    if (out_termio == NULL || !allocator_valid(allocator) || cols == 0u || rows == 0u ||
        !vstr_is_valid(command_line) || command_line.len == 0u || !vstr_is_valid(directory) || !vstr_is_valid(transcript) ||
        cursor_style < CLEARTTY_CURSOR_BLINK_BLOCK || cursor_style > CLEARTTY_CURSOR_STEADY_BAR || !cleartty_terminal_colors_valid(colors) || !cleartty_notification_policy_valid(&notifications))
        return CLEARTTY_INVALID_ARGUMENT;
    *out_termio = NULL;

    void *storage = NULL; size_t bytes;
    status = array_allocate(allocator, 1u, sizeof(*termio), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    termio = storage; termio->allocator = allocator;
    if (!InitializeCriticalSectionAndSpinCount(&termio->terminal_lock, 64u)) {
        allocator.deallocate(allocator.context, termio, sizeof(*termio));
        return CLEARTTY_OUT_OF_MEMORY;
    }
    if (!InitializeCriticalSectionAndSpinCount(&termio->write_lock, 64u)) {
        DeleteCriticalSection(&termio->terminal_lock);
        allocator.deallocate(allocator.context, termio, sizeof(*termio));
        return CLEARTTY_OUT_OF_MEMORY;
    }
    termio->reader_status = CLEARTTY_OK;
    status = cleartty_terminal_init_transcript(allocator, &termio->terminal, (uint32_t)rows,
                                         (uint32_t)cols, history_rows, transcript, colors);
    if (status != CLEARTTY_OK) goto cleanup_lock;
    termio->terminal.screen.history_sink = history_sink;
    termio->screen_namespace = 1u;
    termio->terminal.screen.initial_cursor_style = cursor_style;
    termio->terminal.screen.cursor_style = cursor_style;
    termio->terminal.screen.cell_width = cell_width;
    termio->terminal.screen.cell_height = cell_height;
    status = cleartty_preedit_create(allocator, &termio->preedit);
    if (status != CLEARTTY_OK) goto cleanup_terminal;
    stl_status title_status=vec_alloc_new_bytes(1u,_Alignof(unsigned char),
        CLEARTTY_VT_MAX_TITLE_BYTES+1u,&allocator,&termio->title);
    if (title_status==STL_OK) title_status=vec_alloc_resize(termio->title,CLEARTTY_VT_MAX_TITLE_BYTES+1u);
    if (title_status!=STL_OK) { status=status_from_allocation(title_status); goto cleanup_terminal; }
    stl_status ring_status = vec_alloc_new_bytes(sizeof(spsc_ring), _Alignof(spsc_ring),
        TERMIO_RING_COUNT, &allocator, &termio->ring_controls);
    if (ring_status == STL_OK) ring_status = vec_alloc_resize(termio->ring_controls, TERMIO_RING_COUNT);
    if (ring_status != STL_OK) { status = status_from_allocation(ring_status); goto cleanup_event; }
    termio->input_ring = vec_alloc_at(termio->ring_controls, 0u);
    termio->reply_ring = vec_alloc_at(termio->ring_controls, 1u);
    if (termio->input_ring == NULL || termio->reply_ring == NULL) { status = CLEARTTY_INVALID_DATA; goto cleanup_event; }
    termio->damage_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    termio->input_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (termio->damage_event == NULL || termio->input_event == NULL) {
        status = CLEARTTY_DEPENDENCY_ERROR;
        goto cleanup_event;
    }
    if (!spsc_ring_init(termio->input_ring, termio->input_storage,
                         sizeof(termio->input_storage)) ||
        !spsc_ring_init(termio->reply_ring, termio->reply_storage, sizeof(termio->reply_storage))) {
        status = CLEARTTY_DEPENDENCY_ERROR;
        goto cleanup_event;
    }
    if (notifications.desktop || notifications.command_finished!=CLEARTTY_NOTIFICATION_NEVER) {
        status = notification_owner_init(&termio->notices, allocator);
        if (status != CLEARTTY_OK) goto cleanup_event;
    }
    const cleartty_pty_launch_options launch = {cols, rows, command_line, directory};
    status = cleartty_pty_launch(allocator, &launch, &termio->pty);
    if (status != CLEARTTY_OK) goto cleanup_event;
    status = cleartty_vt_parser_set_reply(&termio->terminal.parser, termio, termio_reply);
    if (status != CLEARTTY_OK) goto cleanup_event;
    if (keyboard_protocol) {
        status = cleartty_vt_parser_enable_keyboard(&termio->terminal.parser);
        if (status != CLEARTTY_OK) goto cleanup_event;
    }
    status = cleartty_vt_parser_set_title(&termio->terminal.parser, termio, termio_title);
    if (status != CLEARTTY_OK) goto cleanup_event;
    status = cleartty_vt_parser_set_clipboard(&termio->terminal.parser,clipboard_permissions,termio,termio_clipboard);
    if (status==CLEARTTY_OK) status=cleartty_vt_parser_set_notification(&termio->terminal.parser,notifications,termio,termio_notification_enqueue);
    if (status != CLEARTTY_OK) goto cleanup_event;
    status = cleartty_vt_parser_set_image_source(&termio->terminal.parser, NULL, win32_read_image_source);
    if (status != CLEARTTY_OK) goto cleanup_event;
    termio->lifecycle = TERMIO_RUNNING;
    termio->reader_thread = CreateThread(NULL, 0u, termio_reader, termio,
                                         0u, NULL);
    if (termio->reader_thread == NULL) {
        status = CLEARTTY_DEPENDENCY_ERROR;
        termio->lifecycle = TERMIO_STOPPING;
        goto cleanup_event;
    }
    termio->writer_thread = CreateThread(NULL, 0u, termio_writer, termio,
                                         0u, NULL);
    if (termio->writer_thread == NULL) {
        status = CLEARTTY_DEPENDENCY_ERROR;
        InterlockedExchange(&termio->lifecycle, TERMIO_STOPPING);
        if (cleartty_pty_close(termio->pty) != CLEARTTY_OK || !termio_cancel_io(termio->reader_thread) ||
            WaitForSingleObject(termio->reader_thread, INFINITE) != WAIT_OBJECT_0) abort();
        termio_release_handle(termio->reader_thread);
        goto cleanup_event;
    }
    *out_termio = termio;
    return CLEARTTY_OK;

cleanup_event:
    notification_owner_discard(&termio->notices, termio->allocator);
    clipboard_owner_discard(&termio->clipboard, termio->allocator);
    vec_alloc_destroy(termio->ring_controls);
    if (termio->input_event != NULL) termio_release_handle(termio->input_event);
    if (termio->damage_event != NULL) termio_release_handle(termio->damage_event);
    cleartty_pty_destroy(termio->pty);
cleanup_terminal:
    cleartty_preedit_destroy(termio->preedit);
    vec_alloc_destroy(termio->title);
    cleartty_terminal_destroy(&termio->terminal);
cleanup_lock:
    DeleteCriticalSection(&termio->write_lock);
    DeleteCriticalSection(&termio->terminal_lock);
    allocator.deallocate(allocator.context, termio, sizeof(*termio));
    return status;
}

cleartty_status cleartty_termio_write(cleartty_termio *termio, const uint8_t *bytes,
                            size_t length, size_t *out_written) {
    if (termio == NULL || out_written == NULL ||
        (length != 0u && bytes == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
        TERMIO_RUNNING) {
        *out_written = 0u;
        return CLEARTTY_INVALID_STATE;
    }
    if (InterlockedCompareExchange(&termio->input_mode, 1, 0) == 2)
        return CLEARTTY_INVALID_STATE;
    return termio_send(termio, bytes, length, out_written);
}

static cleartty_status termio_enqueue(cleartty_termio *termio, const uint8_t *bytes,
                                     size_t length, bool paste) {
    static const char prefix[] = "\x1b[200~", suffix[] = "\x1b[201~";
    uint8_t *output;
    cleartty_status status;
    size_t total = length;
    bool bracketed;
    if (termio == NULL || (length != 0u && bytes == NULL))
        return CLEARTTY_INVALID_ARGUMENT;
    if (length > TERMIO_INPUT_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
        TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    status = termio->reader_status;
    if (status != CLEARTTY_OK) goto cleanup;
    bracketed = paste && termio->terminal.screen.input_modes.bracketed_paste && length != 0u;
    if (bracketed) {
        size_t framing = sizeof(prefix) + sizeof(suffix) - 2u;
        if (length > TERMIO_INPUT_MAX_BYTES - framing) {
            status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup;
        }
        total += framing;
    }
    if (InterlockedCompareExchange(&termio->input_mode, 2, 0) == 1) {
        status = CLEARTTY_INVALID_STATE; goto cleanup;
    }
    if (length == 0u) goto cleanup;
    output = spsc_ring_write_acquire(termio->input_ring, total);
    if (output == NULL) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    if (bracketed) {
        memcpy(output, prefix, sizeof(prefix) - 1u);
        memcpy(output + sizeof(prefix) - 1u, bytes, length);
        memcpy(output + sizeof(prefix) - 1u + length, suffix, sizeof(suffix) - 1u);
    } else memcpy(output, bytes, length);
    spsc_ring_write_release(termio->input_ring, total);
cleanup:
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != CLEARTTY_OK || length == 0u) return status;
    return SetEvent(termio->input_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_termio_enqueue_input(cleartty_termio *termio, const uint8_t *bytes, size_t length) {
    return termio_enqueue(termio, bytes, length, false);
}

cleartty_status cleartty_termio_enqueue_paste(cleartty_termio *termio, const uint8_t *bytes, size_t length) {
    return termio_enqueue(termio, bytes, length, true);
}

cleartty_status cleartty_termio_service_clipboard(cleartty_termio *io, const cleartty_clipboard_port *port) {
    if (io == NULL || !cleartty_clipboard_port_valid(port)) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&io->lifecycle,0,0) != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&io->terminal_lock);
    cleartty_status status = io->reader_status;
    const clipboard_exchange_message *message = NULL;
    if (status == CLEARTTY_OK || status == CLEARTTY_CLOSED) message = clipboard_owner_take(&io->clipboard);
    LeaveCriticalSection(&io->terminal_lock);
    if (status != CLEARTTY_OK && status != CLEARTTY_CLOSED) return status;
    if (message == NULL) return CLEARTTY_OK;
    cleartty_owned_bytes reply = {0};
    if (status == CLEARTTY_CLOSED) status = CLEARTTY_OK; /* Peer EOF cancels native access. */
    else if (message->query && InterlockedCompareExchange(&io->input_mode,2,0) == 1)
        status = CLEARTTY_INVALID_STATE; /* Reject incompatible input before native read. */
    else {
        status = clipboard_message_exchange(message, io->allocator, port, &reply);
        if (status == CLEARTTY_OK && message->query)
            status = cleartty_termio_enqueue_input(io, (const uint8_t *)reply.bytes.data, reply.bytes.len);
    }
    cleartty_owned_bytes_destroy(&reply);
    EnterCriticalSection(&io->terminal_lock);
    clipboard_owner_finish(&io->clipboard, io->allocator);
    if (status != CLEARTTY_OK && io->reader_status == CLEARTTY_OK) io->reader_status = status;
    LeaveCriticalSection(&io->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_input_modes(cleartty_termio *termio, cleartty_vt_input_modes *out_modes) {
    if (termio == NULL || out_modes == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = cleartty_screen_input_modes(&termio->terminal.screen,out_modes);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_directory(cleartty_termio *termio, cleartty_shell_directory *out) {
    if (termio == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = termio->reader_status;
    if (status == CLEARTTY_CLOSED) status = CLEARTTY_OK; /* Normal EOF retains Session metadata. */
    if (status == CLEARTTY_OK) *out = termio->terminal.screen.shell_directory;
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_progress(cleartty_termio *termio, cleartty_progress *out) {
    if (termio == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = termio->reader_status;
    if (status == CLEARTTY_CLOSED) status = CLEARTTY_OK; /* Normal EOF retains Session metadata. */
    if (status == CLEARTTY_OK && !cleartty_progress_valid(&termio->terminal.screen.progress)) status = CLEARTTY_INVALID_STATE;
    if (status == CLEARTTY_OK) *out = termio->terminal.screen.progress;
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}
cleartty_status cleartty_termio_notification(cleartty_termio *io,cleartty_notification *out) {
    if (io==NULL || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&io->terminal_lock);
    cleartty_status status=io->reader_status;
    if (status==CLEARTTY_CLOSED) status=CLEARTTY_OK;
    if (status == CLEARTTY_OK) status = notification_owner_take(&io->notices, out);
    LeaveCriticalSection(&io->terminal_lock); return status;
}

cleartty_status cleartty_termio_copy_title(cleartty_termio *termio, char *destination, size_t capacity,
                                 size_t *out_length, uint64_t *out_generation) {
    size_t length;
    if (termio == NULL || destination == NULL || out_length == NULL || out_generation == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    length = termio->title_length;
    *out_length = length;
    *out_generation = termio->title_generation;
    if (capacity > length) memcpy(destination,vec_data_const(vec_alloc_view(termio->title)),length+1u);
    LeaveCriticalSection(&termio->terminal_lock);
    return capacity > length ? CLEARTTY_OK : CLEARTTY_CAPACITY_EXCEEDED;
}

cleartty_status cleartty_termio_copy_hyperlink(cleartty_termio *termio, uint32_t row, uint32_t col,
                                     char *destination, size_t capacity,
                                     size_t *out_length, uint64_t *out_generation) {
    cleartty_status status;
    if (termio == NULL || out_generation == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    status = cleartty_screen_copy_hyperlink(&termio->terminal.screen, row, col, destination, capacity, out_length);
    if (status == CLEARTTY_OK || status == CLEARTTY_CAPACITY_EXCEEDED)
        *out_generation = termio->terminal.screen.generation;
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_links_snapshot(cleartty_termio *termio, cleartty_link_snapshot **out) {
    if (termio == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = cleartty_screen_links_snapshot(&termio->terminal.screen, out);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_regex_capture(cleartty_termio *termio, cleartty_regex_capture_request *request) {
    if (termio == NULL || request == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (request->snapshot != NULL || request->namespace_id != 0u) return CLEARTTY_INVALID_STATE;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = termio->reader_status;
    if (status == CLEARTTY_OK || status == CLEARTTY_CLOSED)
        status = navigation_regex_capture(termio->allocator, &termio->terminal.screen,
            termio->screen_namespace, request);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}
cleartty_status cleartty_termio_regex_current(cleartty_termio *termio, cleartty_regex_current_request *request) {
    if (termio == NULL || request == NULL || request->snapshot == NULL || request->namespace_id == 0u ||
        request->index >= cleartty_regex_snapshot_count(request->snapshot)) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = termio->reader_status;
    if (status == CLEARTTY_OK || status == CLEARTTY_CLOSED)
        status = navigation_regex_current(&termio->terminal.screen, termio->screen_namespace, request);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_link_current(cleartty_termio *termio, const cleartty_link_snapshot *snapshot,
    size_t index, bool *out_current) {
    if (termio == NULL || snapshot == NULL || out_current == NULL ||
        snapshot->count > CLEARTTY_LINK_MAX_VISIBLE_TARGETS || index >= snapshot->count) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    const cleartty_status status = link_current_owner(&termio->terminal.screen, snapshot, index, out_current);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_wait_damage(cleartty_termio *termio, uint32_t timeout_ms) {
    DWORD result;
    if (termio == NULL || termio->damage_event == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    result = WaitForSingleObject(termio->damage_event, (DWORD)timeout_ms);
    if (result == WAIT_OBJECT_0) return CLEARTTY_OK;
    if (result == WAIT_TIMEOUT) return CLEARTTY_TIMEOUT;
    return CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_termio_wait_any_damage(cleartty_termio *const *sources, size_t count, uint32_t timeout_ms) {
    HANDLE events[MAXIMUM_WAIT_OBJECTS];
    size_t i, j;
    DWORD result;
    if (sources == NULL || count == 0u || count > MAXIMUM_WAIT_OBJECTS) return CLEARTTY_INVALID_ARGUMENT;
    for (i = 0u; i < count; ++i) {
        if (sources[i] == NULL || sources[i]->damage_event == NULL) return CLEARTTY_INVALID_ARGUMENT;
        for (j = 0u; j < i; ++j) if (sources[j] == sources[i]) return CLEARTTY_INVALID_ARGUMENT;
        events[i] = sources[i]->damage_event;
    }
    result = WaitForMultipleObjects((DWORD)count, events, FALSE, timeout_ms);
    if (result < WAIT_OBJECT_0 + count) return CLEARTTY_OK;
    return result == WAIT_TIMEOUT ? CLEARTTY_TIMEOUT : CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_termio_wake(cleartty_termio *termio) {
    if (termio == NULL || termio->damage_event == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
        TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    return SetEvent(termio->damage_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_termio_dimensions(cleartty_termio *termio, uint32_t *out_rows,
                                 uint32_t *out_cols) {
    if (termio == NULL || out_rows == NULL || out_cols == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    *out_rows = termio->terminal.screen.rows;
    *out_cols = termio->terminal.screen.cols;
    LeaveCriticalSection(&termio->terminal_lock);
    return CLEARTTY_OK;
}

cleartty_status cleartty_termio_create_with_history(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
    uint32_t history_rows, cleartty_termio **out_termio) {
    return termio_construct(allocator, cols, rows, command_line, (vstr){0}, history_rows, 0u, 0u, (vstr){0}, CLEARTTY_CURSOR_DEFAULT_STYLE, cleartty_terminal_colors_defaults(), 0u, false, (cleartty_notification_policy){0}, (cleartty_history_sink){0}, out_termio);
}
cleartty_status cleartty_termio_create_with_metrics(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
    uint32_t history_rows, uint32_t width, uint32_t height, cleartty_termio **out_termio) {
    if (width == 0u || height == 0u || width > 4096u || height > 4096u) return CLEARTTY_INVALID_ARGUMENT;
    return termio_construct(allocator, cols, rows, command_line, (vstr){0}, history_rows, width, height, (vstr){0}, CLEARTTY_CURSOR_DEFAULT_STYLE, cleartty_terminal_colors_defaults(), 0u, false, (cleartty_notification_policy){0}, (cleartty_history_sink){0}, out_termio);
}

cleartty_status cleartty_termio_launch(stl_allocator allocator, const cleartty_session_options *options, cleartty_termio **out_termio) {
    cleartty_status status = cleartty_session_options_validate(options);
    if (status != CLEARTTY_OK) return status;
    if (options->launch_kind != CLEARTTY_SESSION_LAUNCH_WIN32) return CLEARTTY_INVALID_ARGUMENT;
    return termio_construct(allocator, options->cols, options->rows, options->command_line, options->directory,
        options->history_rows, options->cell_width, options->cell_height, options->transcript, options->cursor_style, options->colors, options->clipboard_permissions, options->keyboard_protocol, options->notifications, options->history_sink, out_termio);
}
cleartty_status cleartty_termio_set_cell_metrics(cleartty_termio *termio, uint32_t width, uint32_t height) {
    if (termio == NULL || width == 0u || height == 0u || width > 4096u || height > 4096u) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = CLEARTTY_OK;
    if (termio->terminal.screen.cell_width != width || termio->terminal.screen.cell_height != height) {
        if (termio->terminal.screen.cell_width != 0u && termio->terminal.screen.cell_height != 0u)
            status = cleartty_screen_set_synchronized_output(&termio->terminal.screen,false);
        if (status == CLEARTTY_OK) {
            termio->terminal.screen.cell_width = width; termio->terminal.screen.cell_height = height;
            cleartty_screen_mark_all_dirty(&termio->terminal.screen);
        }
    }
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_end_synchronized_output(cleartty_termio *termio) {
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    bool held = cleartty_screen_synchronized_output(&termio->terminal.screen);
    cleartty_status status = cleartty_screen_set_synchronized_output(&termio->terminal.screen,false);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status == CLEARTTY_OK && held && !SetEvent(termio->damage_event)) status = CLEARTTY_DEPENDENCY_ERROR;
    return status;
}

cleartty_status cleartty_termio_rebase_colors(cleartty_termio *termio, const cleartty_terminal_colors *colors) {
    if (termio == NULL || colors == NULL || !cleartty_terminal_colors_valid(*colors)) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = termio->reader_status;
    if (status == CLEARTTY_OK || status == CLEARTTY_CLOSED) status = cleartty_screen_rebase_colors(&termio->terminal.screen,colors);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status == CLEARTTY_OK && !SetEvent(termio->damage_event)) status = CLEARTTY_DEPENDENCY_ERROR;
    return status;
}
cleartty_status cleartty_termio_resize(cleartty_termio *termio, uint16_t cols, uint16_t rows) {
    cleartty_screen candidate, previous;
    cleartty_status status;
    uint32_t history_rows;
    if (termio == NULL || cols == 0u || rows == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
        TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    status = termio->reader_status;
    if (status != CLEARTTY_OK && status != CLEARTTY_CLOSED) {
        LeaveCriticalSection(&termio->terminal_lock); return status;
    }
    if (termio->screen_namespace == 0u) {
        LeaveCriticalSection(&termio->terminal_lock); return CLEARTTY_INVALID_STATE;
    }
    if (termio->terminal.screen.cols == cols && termio->terminal.screen.rows == rows) {
        LeaveCriticalSection(&termio->terminal_lock); return CLEARTTY_OK;
    }
    if (termio->screen_namespace == UINT64_MAX) {
        LeaveCriticalSection(&termio->terminal_lock); return CLEARTTY_CAPACITY_EXCEEDED;
    }
    history_rows = termio->terminal.screen.history_capacity;
    LeaveCriticalSection(&termio->terminal_lock);
    status = cleartty_screen_init_with_history(termio->allocator, &candidate, rows, cols, history_rows);
    if (status != CLEARTTY_OK) return status;
    EnterCriticalSection(&termio->terminal_lock);
    status = termio->reader_status;
    if (status != CLEARTTY_OK && status != CLEARTTY_CLOSED) {
        LeaveCriticalSection(&termio->terminal_lock);
        cleartty_screen_destroy(&candidate); return status;
    }
    previous = termio->terminal.screen;
    candidate.history_sink = previous.history_sink;
    status = cleartty_screen_copy_reflowed(&previous, &candidate);
    if (status != CLEARTTY_OK) {
        LeaveCriticalSection(&termio->terminal_lock);
        cleartty_screen_destroy(&candidate); return status;
    }
    termio->terminal.screen = candidate;
    remember_wraps(termio);
    ++termio->screen_namespace;
    selection_owner_forget(&termio->selected);
    LeaveCriticalSection(&termio->terminal_lock);
    /* Publish the parser's grid before ConPTY can cause a new-size repaint.
     * The native call stays outside terminal_lock so its output keeps draining.
     * ConPTY provides no byte-stream resize ACK: already buffered output is
     * interpreted using the published grid, never replayed or parsed twice. */
    status = cleartty_pty_resize(termio->pty, cols, rows);
    cleartty_screen_destroy(&previous);
    EnterCriticalSection(&termio->terminal_lock);
    if (status != CLEARTTY_OK && (termio->reader_status == CLEARTTY_OK || termio->reader_status == CLEARTTY_CLOSED))
        termio->reader_status = status;
    if (termio->reader_status != CLEARTTY_OK && termio->reader_status != CLEARTTY_CLOSED)
        status = termio->reader_status;
    LeaveCriticalSection(&termio->terminal_lock);
    if (!SetEvent(termio->damage_event)) {
        EnterCriticalSection(&termio->terminal_lock);
        if (termio->reader_status == CLEARTTY_OK || termio->reader_status == CLEARTTY_CLOSED)
            termio->reader_status = CLEARTTY_DEPENDENCY_ERROR;
        status = termio->reader_status;
        LeaveCriticalSection(&termio->terminal_lock);
    }
    return status;
}

cleartty_status cleartty_termio_history_info(cleartty_termio *termio, cleartty_history_info *out_info) {
    const cleartty_screen *screen;
    if (termio == NULL || out_info == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    screen = &termio->terminal.screen;
    *out_info = screen->alternate_active ? (cleartty_history_info){0} :
        (cleartty_history_info){screen->history_count, screen->history_capacity, screen->view_offset};
    LeaveCriticalSection(&termio->terminal_lock);
    return CLEARTTY_OK;
}

cleartty_status cleartty_termio_scroll_view(cleartty_termio *termio, int64_t rows) {
    bool changed;
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != TERMIO_RUNNING)
        return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    changed = cleartty_screen_scroll_view(&termio->terminal.screen, rows);
    LeaveCriticalSection(&termio->terminal_lock);
    return !changed || SetEvent(termio->damage_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

static cleartty_status termio_find_mode(cleartty_termio *termio, vstr query, bool regex,
    bool backwards, bool restart, cleartty_search_match *out_match) {
    if (termio == NULL || out_match == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t scalars[CLEARTTY_SEARCH_MAX_CODEPOINTS];
    size_t length;
    cleartty_status status = navigation_decode(query, scalars, &length);
    if (status != CLEARTTY_OK) return status;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != TERMIO_RUNNING)
        return CLEARTTY_INVALID_STATE;
    cleartty_search_match match;
    EnterCriticalSection(&termio->terminal_lock);
    status = navigation_find(&termio->selected, &termio->terminal.screen,
        scalars, length, regex, backwards, restart, &match);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != CLEARTTY_OK) return status;
    *out_match = match;
    return !match.found || SetEvent(termio->damage_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_termio_find(cleartty_termio *termio, vstr query, bool backwards, bool restart,
    cleartty_search_match *out_match) {
    return termio_find_mode(termio, query, false, backwards, restart, out_match);
}

cleartty_status cleartty_termio_find_regex(cleartty_termio *termio, vstr pattern, bool backwards, bool restart,
    cleartty_search_match *out_match) {
    return termio_find_mode(termio, pattern, true, backwards, restart, out_match);
}

cleartty_status cleartty_termio_shell_action(cleartty_termio *termio, bool output, bool backwards, bool *out_changed) {
    if (termio == NULL || out_changed == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    bool changed;
    EnterCriticalSection(&termio->terminal_lock);
    const cleartty_status status = navigation_shell_action(&termio->selected,
        &termio->terminal.screen, output, backwards, &changed);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != CLEARTTY_OK) return status;
    if (changed && !SetEvent(termio->damage_event)) return CLEARTTY_DEPENDENCY_ERROR;
    *out_changed = changed;
    return CLEARTTY_OK;
}

cleartty_status cleartty_termio_browse(cleartty_termio *termio, const cleartty_browse_request *request, cleartty_browse_state *out) {
    if (termio == NULL || out == NULL || !cleartty_browse_request_valid(request)) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    cleartty_browse_state state;
    EnterCriticalSection(&termio->terminal_lock);
    uint64_t generation = termio->terminal.screen.generation;
    cleartty_status status = navigation_browse(&termio->selected, &termio->terminal.screen,request,&state);
    bool changed = generation != termio->terminal.screen.generation;
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != CLEARTTY_OK) return status;
    if (changed && !SetEvent(termio->damage_event)) return CLEARTTY_DEPENDENCY_ERROR;
    *out = state; return CLEARTTY_OK;
}

cleartty_status cleartty_termio_preedit(cleartty_termio *termio, vstr text, const uint8_t *attributes, size_t units, size_t caret) {
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = cleartty_preedit_update(termio->preedit, text, attributes, units, caret);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != CLEARTTY_OK) return status;
    return SetEvent(termio->damage_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_termio_ime_cursor(cleartty_termio *termio, uint32_t *out_row, uint32_t *out_col) {
    if (termio == NULL || out_row == NULL || out_col == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    const cleartty_status status = preedit_owner_cursor(termio->preedit, &termio->terminal.screen,
        out_row, out_col);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_copy_text(cleartty_termio *termio, char *destination,
                                size_t capacity, size_t *out_length) {
    cleartty_status status;
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    status = cleartty_screen_copy_text(&termio->terminal.screen, destination, capacity, out_length);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_copy_transcript(stl_allocator allocator,cleartty_termio *termio,size_t max_bytes,cleartty_owned_bytes *out_text) {
    if (!allocator_valid(allocator) || termio == NULL || out_text == NULL || max_bytes > CLEARTTY_TRANSCRIPT_MAX_BYTES) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out_text)) return CLEARTTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    cleartty_status status = termio->reader_status;
    cleartty_owned_bytes text={0}; size_t length = 0u;
    if (status == CLEARTTY_OK || status == CLEARTTY_CLOSED) {
        status = cleartty_screen_copy_transcript(&termio->terminal.screen, NULL, 0u, &length);
        if (status == CLEARTTY_CAPACITY_EXCEEDED) {
            status=owned_bytes_allocate(allocator,length,max_bytes,&text);
            if (status==CLEARTTY_OK) status=cleartty_screen_copy_transcript(&termio->terminal.screen,
                (char *)text.bytes.data,length+1u,&length);
        }
    }
    LeaveCriticalSection(&termio->terminal_lock);
    if (status == CLEARTTY_OK) *out_text = text;
    else cleartty_owned_bytes_destroy(&text);
    return status;
}

static cleartty_status termio_copy_selection_mode(cleartty_termio *termio, bool selection_only,
    char *destination, size_t capacity, size_t *out_length) {
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    const cleartty_status status = selection_owner_copy(&termio->selected, &termio->terminal.screen,
        selection_only, destination, capacity, out_length);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_copy_for_clipboard(cleartty_termio *termio, char *destination,
    size_t capacity, size_t *out_length) {
    return termio_copy_selection_mode(termio, false, destination, capacity, out_length);
}

cleartty_status termio_copy_selection(cleartty_termio *termio, char *destination,
    size_t capacity, size_t *out_length) {
    return termio_copy_selection_mode(termio, true, destination, capacity, out_length);
}

cleartty_status cleartty_termio_selection_get(cleartty_termio *termio, cleartty_selection *out_selection) {
    if (termio == NULL || out_selection == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    *out_selection = selection_owner_projection(&termio->selected, &termio->terminal.screen);
    LeaveCriticalSection(&termio->terminal_lock);
    return CLEARTTY_OK;
}

cleartty_status cleartty_termio_selection_end(cleartty_termio *termio) {
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    const cleartty_status status = selection_owner_end(&termio->selected, &termio->terminal.screen);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_selection_clear(cleartty_termio *termio, bool *out_cleared) {
    if (termio == NULL || out_cleared == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    const bool repaint = selection_owner_clear(&termio->selected, &termio->terminal.screen, out_cleared);
    LeaveCriticalSection(&termio->terminal_lock);
    return !repaint || SetEvent(termio->damage_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

cleartty_status cleartty_termio_selection_begin(cleartty_termio *termio, uint32_t row, uint32_t col) {
    return cleartty_termio_selection_begin_unit(termio, row, col, CLEARTTY_SELECT_CHARACTER);
}

cleartty_status cleartty_termio_selection_begin_unit(cleartty_termio *termio, uint32_t row, uint32_t col,
                                          cleartty_selection_unit unit) {
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != TERMIO_RUNNING)
        return CLEARTTY_INVALID_STATE;
    bool repaint;
    EnterCriticalSection(&termio->terminal_lock);
    const cleartty_status status = selection_owner_begin(&termio->selected, &termio->terminal.screen,
        row, col, unit, &repaint);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != CLEARTTY_OK) return status;
    return !repaint || SetEvent(termio->damage_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}

static cleartty_status termio_selection_extend(cleartty_termio *termio, int64_t scroll_rows,
    uint32_t row, uint32_t col, bool finish, bool strict, bool *out_dragging) {
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != TERMIO_RUNNING)
        return CLEARTTY_INVALID_STATE;
    bool repaint, dragging;
    EnterCriticalSection(&termio->terminal_lock);
    const cleartty_status status = selection_owner_extend(&termio->selected, &termio->terminal.screen,
        scroll_rows, row, col, finish, strict, &dragging, &repaint);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != CLEARTTY_OK) return status;
    if (repaint && !SetEvent(termio->damage_event)) return CLEARTTY_DEPENDENCY_ERROR;
    *out_dragging = dragging;
    return CLEARTTY_OK;
}

cleartty_status cleartty_termio_selection_update(cleartty_termio *termio, uint32_t row, uint32_t col, bool finish) {
    bool dragging;
    return termio_selection_extend(termio, 0, row, col, finish, true, &dragging);
}

cleartty_status cleartty_termio_selection_drag(cleartty_termio *termio, int64_t scroll_rows,
    uint32_t row, uint32_t col, bool finish, bool *out_dragging) {
    if (out_dragging == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return termio_selection_extend(termio, scroll_rows, row, col, finish, false, out_dragging);
}

cleartty_status cleartty_termio_cursor(cleartty_termio *termio, uint32_t *out_row, uint32_t *out_col) {
    const cleartty_screen *screen;
    if (termio == NULL || out_row == NULL || out_col == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    screen = &termio->terminal.screen;
    *out_row = screen->cursor_row;
    *out_col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
    LeaveCriticalSection(&termio->terminal_lock);
    return CLEARTTY_OK;
}

cleartty_status cleartty_termio_sync_render_state(cleartty_termio *termio,
                                        cleartty_render_state *render_state,
                                        size_t *out_rows_copied) {
    cleartty_status status;
    if (termio == NULL || render_state == NULL || out_rows_copied == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    uint32_t delay;
    status = cleartty_terminal_advance_time(&termio->terminal, GetTickCount64(), &delay);
    if (status == CLEARTTY_OK) status = cleartty_render_state_sync(render_state, &termio->terminal.screen,
                                   out_rows_copied);
    bool held = cleartty_screen_synchronized_output(&termio->terminal.screen);
    if (status == CLEARTTY_OK && !held)
        selection_owner_overlay(&termio->selected, &termio->terminal.screen, render_state);
    if (status == CLEARTTY_OK)
        status = preedit_owner_overlay(termio->preedit, &termio->terminal.screen,
            render_state, out_rows_copied);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_last_status(cleartty_termio *termio) {
    cleartty_status status;
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    status = termio->reader_status;
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

cleartty_status cleartty_termio_poll_exit(cleartty_termio *termio, uint32_t *out_exit_code) {
    if (termio == NULL || out_exit_code == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_pty_wait(termio->pty, 0u, out_exit_code);
}

cleartty_status cleartty_termio_stop(cleartty_termio *termio) {
    LONG previous;
    DWORD wait_result;
    if (termio == NULL) return CLEARTTY_INVALID_ARGUMENT;
    previous = InterlockedCompareExchange(&termio->lifecycle,
                                           TERMIO_STOPPING,
                                           TERMIO_RUNNING);
    if (previous == TERMIO_STOPPED) return CLEARTTY_OK;
    if (previous != TERMIO_RUNNING) return CLEARTTY_INVALID_STATE;

    EnterCriticalSection(&termio->terminal_lock);
    bool held = cleartty_screen_synchronized_output(&termio->terminal.screen);
    cleartty_status status = cleartty_screen_set_synchronized_output(&termio->terminal.screen,false);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != CLEARTTY_OK) return status;
    if (held && !SetEvent(termio->damage_event)) return CLEARTTY_DEPENDENCY_ERROR;
    status = cleartty_pty_close(termio->pty);
    if (status != CLEARTTY_OK) return status;
    if (!SetEvent(termio->input_event) || !termio_cancel_io(termio->writer_thread) ||
        !termio_cancel_io(termio->reader_thread)) return CLEARTTY_DEPENDENCY_ERROR;
    wait_result = WaitForSingleObject(termio->writer_thread, INFINITE);
    if (wait_result != WAIT_OBJECT_0) return CLEARTTY_DEPENDENCY_ERROR;
    status = cleartty_pty_close_input(termio->pty);
    if (status != CLEARTTY_OK) return status;
    wait_result = WaitForSingleObject(termio->reader_thread, INFINITE);
    if (wait_result != WAIT_OBJECT_0) return CLEARTTY_DEPENDENCY_ERROR;
    termio_release_handle(termio->reader_thread);
    termio_release_handle(termio->writer_thread);
    termio->reader_thread = termio->writer_thread = NULL;
    InterlockedExchange(&termio->lifecycle, TERMIO_STOPPED);
    return CLEARTTY_OK;
}

void cleartty_termio_destroy(cleartty_termio *termio) {
    if (termio == NULL) return;
    /* A failed join cannot authorize freeing storage still borrowed by IO. */
    if (cleartty_termio_stop(termio) != CLEARTTY_OK) abort();
    cleartty_screen_archive_tail(&termio->terminal.screen);
    clipboard_owner_discard(&termio->clipboard, termio->allocator);
    notification_owner_discard(&termio->notices, termio->allocator);
    cleartty_pty_destroy(termio->pty);
    cleartty_terminal_destroy(&termio->terminal);
    cleartty_preedit_destroy(termio->preedit);
    termio_release_handle(termio->damage_event);
    termio_release_handle(termio->input_event);
    vec_alloc_destroy(termio->ring_controls);
    DeleteCriticalSection(&termio->write_lock);
    DeleteCriticalSection(&termio->terminal_lock);
    vec_alloc_destroy(termio->title);
    stl_allocator allocator = termio->allocator;
    allocator.deallocate(allocator.context, termio, sizeof(*termio));
}
