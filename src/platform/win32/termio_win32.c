#include <cleartty/pty.h>
#include <cleartty/terminal.h>
#include <cleartty/transcript.h>
#include <cleartty/termio.h>
#include <cleartty/hyperlink.h>
#include "image_media_win32.h"
#include "../../common/owned_bytes_internal.h"

#include <stdlib.h>
#include <string.h>
#include <cstl/vec_alloc.h>
#include <queue/ring_buffer_spsc.h>
#include <windows.h>
#include <core/vstr.h>

/* Private valid handles: failure is an ownership invariant violation. */
static void gty_termio_release_handle(HANDLE handle) {
    if (!CloseHandle(handle)) abort();
}
static bool gty_termio_cancel_io(HANDLE thread) {
    /* No pending request is an explicit OS outcome, not cancellation failure.
     * Cancellation never replaces joining the thread before releasing storage. */
    return CancelSynchronousIo(thread) != 0 || GetLastError() == ERROR_NOT_FOUND;
}

enum {
    GTY_TERMIO_RUNNING = 1,
    GTY_TERMIO_STOPPING = 2,
    GTY_TERMIO_STOPPED = 3,
    GTY_TERMIO_READ_CAPACITY = 16384,
    GTY_TERMIO_INPUT_CAPACITY = 65536,
    GTY_TERMIO_RING_COUNT = 4,
    GTY_TERMIO_CLIPBOARD_STORAGE = 32 * sizeof(void *),
    GTY_TERMIO_CLIPBOARD_BYTES = 65536,
    /* Salts byte ring requires a power-of-two capacity. Fixed2048-byte slots
     * preserve record boundaries and leave31 usable entries in64KiB. */
    GTY_TERMIO_NOTIFICATION_SLOT_BYTES = 2048,
    GTY_TERMIO_NOTIFICATION_BYTES = GTY_NOTIFICATION_QUEUE_SLOTS*GTY_TERMIO_NOTIFICATION_SLOT_BYTES,
    /* The Salts ring reserves one byte to distinguish full from empty. */
    GTY_TERMIO_INPUT_MAX_BYTES = GTY_TERMIO_INPUT_CAPACITY - 1
};
_Static_assert(sizeof(gty_notification)<=GTY_TERMIO_NOTIFICATION_SLOT_BYTES,"Notification record fits one fixed ring slot");
typedef struct gty_termio_clipboard_message {
    size_t bytes, length;
    char selection;
    bool query;
    /* UTF-8 payload immediately follows this fixed header in the same block. */
} gty_termio_clipboard_message;

struct gty_termio {
    stl_allocator allocator; /* Immutable through reader/writer join and final free. */
    gty_pty *pty;
    gty_terminal terminal;
    uint64_t screen_namespace; /* terminal_lock; nonzero, replacement only, never wraps. */
    gty_preedit *preedit;
    CRITICAL_SECTION terminal_lock;
    CRITICAL_SECTION write_lock;
    HANDLE damage_event;
    HANDLE reader_thread;
    HANDLE writer_thread;
    HANDLE input_event;
    ring_spsc_t *input_ring;
    ring_spsc_t *reply_ring;
    ring_spsc_t *clipboard_ring;
    ring_spsc_t *notification_ring;
    uint8_t *notification_storage; /* One selected-allocator block; enabled policy only. */
    bool notification_ready;
    uint8_t clipboard_storage[GTY_TERMIO_CLIPBOARD_STORAGE];
    size_t clipboard_bytes; /* terminal_lock; includes a GUI-owned active message. */
    bool clipboard_ready;
    vec_alloc_t *ring_controls; /* Frozen after both aligned elements initialize. */
    uint8_t input_storage[GTY_TERMIO_INPUT_CAPACITY];
    uint8_t reply_storage[GTY_TERMIO_INPUT_CAPACITY];
    volatile LONG input_mode;
    volatile LONG lifecycle;
    gty_status reader_status;
    gty_selection selection;
    uint32_t selection_anchor_row, selection_anchor_col;
    bool selection_dragging, selection_moved;
    bool selection_browsing; /* Existing anchor/unit/range; mode truth is Screen. */
    gty_selection_unit selection_unit;
    /* Snapshot of every selected row, never just the endpoints. terminal_lock
     * owns this cache along with selection; no reader/GUI operation allocates. */
    uint64_t selection_row_tokens[GTY_HISTORY_MAX_ROWS + GTY_MAX_SCREEN_ROWS];
    uint32_t selection_row_count;
    bool selection_alternate;
    vec_alloc_t *title;
    size_t title_length;
    uint64_t title_generation;
};

static uint32_t gty_termio_view_top(const gty_screen *screen) {
    return screen->alternate_active ? 0u : screen->history_count - screen->view_offset;
}

static void gty_termio_forget_selection(gty_termio *termio) {
    termio->selection = (gty_selection){0};
    termio->selection_dragging = termio->selection_moved = termio->selection_browsing = false;
    termio->selection_row_count = 0u;
}

static gty_selection gty_termio_selection_projection(const gty_termio *termio) {
    const gty_screen *screen = &termio->terminal.screen;
    gty_selection result = termio->selection;
    uint32_t top = gty_termio_view_top(screen), end = top + screen->rows;
    if (!result.active || result.last_row < top || result.first_row >= end) return (gty_selection){0};
    if (result.first_row < top) {
        result.first_row = top;
        if (!result.rectangular) result.first_col = 0u;
    }
    if (result.last_row >= end) {
        result.last_row = end - 1u;
        if (!result.rectangular) result.last_col = screen->cols - 1u;
    }
    result.first_row -= top; result.last_row -= top;
    return result;
}

static gty_status gty_termio_remember_selection(gty_termio *termio) {
    const gty_screen *screen = &termio->terminal.screen;
    uint32_t index;
    termio->selection_row_count = 0u;
    if (!termio->selection.active) return GTY_OK;
    termio->selection_alternate = screen->alternate_active;
    for (index = termio->selection.first_row; index <= termio->selection.last_row; ++index) {
        uint64_t token = gty_screen_logical_row_token(screen, index);
        if (token == 0u) return GTY_CAPACITY_EXCEEDED;
        termio->selection_row_tokens[termio->selection_row_count++] = token;
    }
    return GTY_OK;
}

/* Called once per changed parser batch under terminal_lock. A completed range
 * follows unchanged contiguous logical rows, including offscreen history.
 * Drags retain the original cancel-on-output rule. */
static void gty_termio_revalidate_selection(gty_termio *termio) {
    gty_screen *screen = &termio->terminal.screen;
    uint32_t row, index;
    uint32_t total = screen->rows + (screen->alternate_active ? 0u : screen->history_count);
    if (!termio->selection_dragging && termio->selection.active &&
        termio->selection_row_count != 0u &&
        termio->selection_alternate == screen->alternate_active) {
        for (row = 0u; row < total; ++row)
            if (gty_screen_logical_row_token(screen, row) == termio->selection_row_tokens[0]) break;
        if (termio->selection_row_count <= total - row) {
            for (index = 1u; index < termio->selection_row_count; ++index)
                if (gty_screen_logical_row_token(screen, row + index) != termio->selection_row_tokens[index]) break;
            if (index == termio->selection_row_count) {
                if (row != termio->selection.first_row) {
                    if (termio->selection_browsing)
                        termio->selection_anchor_row = row+(termio->selection_anchor_row-termio->selection.first_row);
                    termio->selection.first_row = row;
                    termio->selection.last_row = row + termio->selection_row_count - 1u;
                    gty_screen_mark_all_dirty(screen);
                }
                return;
            }
        }
    }
    gty_termio_forget_selection(termio);
    gty_screen_mark_all_dirty(screen);
}

/* Reader callback under terminal_lock. Storage is allocated before either I/O
 * thread starts; title publication never allocates or calls into the GUI. */
static gty_status gty_termio_title(void *context, const uint8_t *bytes, size_t length) {
    gty_termio *termio = context;
    size_t previous;
    if (termio->title == NULL || length > GTY_VT_MAX_TITLE_BYTES) return GTY_INVALID_STATE;
    previous = termio->title_length;
    char *target=vec_alloc_at(termio->title,0u);
    if (termio->title_generation != 0u && previous == length &&
        memcmp(target, bytes, length) == 0) return GTY_OK;
    if (termio->title_generation == UINT64_MAX) return GTY_CAPACITY_EXCEEDED;
    memcpy(target, bytes, length); target[length]='\0';
    termio->title_length=length;
    ++termio->title_generation;
    return GTY_OK;
}

/* Parser/reader is the sole reply producer. Callback runs under terminal_lock,
 * copies before returning, and never writes to the blocking pipe itself. */
static gty_status gty_termio_reply(void *context, const uint8_t *bytes, size_t length) {
    gty_termio *termio = context;
    uint8_t *output;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != GTY_TERMIO_RUNNING)
        return GTY_INVALID_STATE;
    if (length > GTY_TERMIO_INPUT_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
    output = ring_spsc_write_acquire(termio->reply_ring, length);
    if (output == NULL) return GTY_CAPACITY_EXCEEDED;
    memcpy(output, bytes, length);
    ring_spsc_write_release(termio->reply_ring, length);
    return SetEvent(termio->input_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

/* Parser callback owns terminal_lock; copies one selected bounded record and
 * publishes its pointer to the sole GUI consumer. No native/GUI calls here. */
static gty_status gty_termio_clipboard(void *context, const gty_osc52_request *request) {
    gty_termio *io = context;
    size_t bytes = sizeof(gty_termio_clipboard_message)+request->text.len;
    if (bytes > GTY_TERMIO_CLIPBOARD_BYTES-io->clipboard_bytes) return GTY_CAPACITY_EXCEEDED;
    void *storage = NULL; size_t extent;
    gty_status status = gty_array_allocate(io->allocator,bytes,1u,&storage,&extent);
    if (status != GTY_OK) return status;
    gty_termio_clipboard_message *message = storage;
    uint8_t *slot = ring_spsc_write_acquire(io->clipboard_ring,sizeof(message));
    if (slot == NULL) { io->allocator.deallocate(io->allocator.context,message,extent); return GTY_CAPACITY_EXCEEDED; }
    message->bytes = extent; message->length = request->text.len;
    message->query = request->query; message->selection = request->selection;
    if (request->text.len != 0u) memcpy(message+1,request->text.data,request->text.len);
    io->clipboard_bytes += extent;
    memcpy(slot,&message,sizeof(message)); ring_spsc_write_release(io->clipboard_ring,sizeof(message));
    return SetEvent(io->damage_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}
static gty_termio_clipboard_message *gty_termio_clipboard_take(gty_termio *io) {
    size_t available; uint8_t *slot = ring_spsc_read_acquire(io->clipboard_ring,&available);
    if (slot == NULL || available == 0u) return NULL;
    if (available < sizeof(gty_termio_clipboard_message *)) abort(); /* Private queue invariant. */
    gty_termio_clipboard_message *message;
    memcpy(&message,slot,sizeof(message)); ring_spsc_read_release(io->clipboard_ring,sizeof(message));
    return message;
}
/* Exclusive cleanup after producer join (or before either thread was started). */
static void gty_termio_clipboard_discard(gty_termio *io) {
    if (!io->clipboard_ready) return;
    gty_termio_clipboard_message *message;
    while ((message = gty_termio_clipboard_take(io)) != NULL) {
        io->clipboard_bytes -= message->bytes;
        io->allocator.deallocate(io->allocator.context,message,message->bytes);
    }
}

/* Before child/reader creation, without terminal_lock. No per-message allocation. */
static gty_status gty_termio_notification_initialize(gty_termio *io) {
    if (io->notification_ready || io->notification_storage!=NULL || io->notification_ring==NULL) return GTY_INVALID_STATE;
    void *storage=NULL; size_t extent;
    gty_status status=gty_array_allocate(io->allocator,GTY_TERMIO_NOTIFICATION_BYTES,1u,&storage,&extent);
    if (status!=GTY_OK) return status;
    if (!ring_spsc_init(io->notification_ring,storage,extent)) {
        io->allocator.deallocate(io->allocator.context,storage,extent); return GTY_DEPENDENCY_ERROR;
    }
    io->notification_storage=storage; io->notification_ready=true; return GTY_OK;
}
/* Reader under terminal_lock. Claim/copy/commit only, no allocation/native GUI. */
static gty_status gty_termio_notification_enqueue(void *context,const gty_notification *value) {
    gty_termio *io=context;
    if (!gty_notification_valid(value)) return GTY_INVALID_DATA;
    if (!io->notification_ready) return GTY_INVALID_STATE;
    uint8_t *slot=ring_spsc_write_acquire(io->notification_ring,GTY_TERMIO_NOTIFICATION_SLOT_BYTES);
    if (slot==NULL) return GTY_CAPACITY_EXCEEDED;
    memcpy(slot,value,sizeof(*value)); ring_spsc_write_release(io->notification_ring,GTY_TERMIO_NOTIFICATION_SLOT_BYTES);
    return SetEvent(io->damage_event)?GTY_OK:GTY_DEPENDENCY_ERROR;
}
static bool gty_termio_notification_take(gty_termio *io,gty_notification *out) {
    if (!io->notification_ready) return false; /* Disabled channel is empty. */
    size_t available=0u; uint8_t *slot=ring_spsc_read_acquire(io->notification_ring,&available);
    if (slot==NULL || available==0u) return false;
    if (available<GTY_TERMIO_NOTIFICATION_SLOT_BYTES) abort();
    memcpy(out,slot,sizeof(*out)); ring_spsc_read_release(io->notification_ring,GTY_TERMIO_NOTIFICATION_SLOT_BYTES); return true;
}
static void gty_termio_notification_discard(gty_termio *io) {
    /* Producer joined, no slot borrow retained; fixed records own no pointers. */
    if (io->notification_storage!=NULL)
        io->allocator.deallocate(io->allocator.context,io->notification_storage,GTY_TERMIO_NOTIFICATION_BYTES);
    io->notification_storage=NULL; io->notification_ready=false;
}

static gty_status gty_termio_send(gty_termio *termio, const uint8_t *bytes,
                                  size_t length, size_t *written) {
    gty_status status;
    /* Legacy synchronous input and the worker cannot write the same pipe
     * concurrently. Neither blocking path holds terminal_lock. */
    EnterCriticalSection(&termio->write_lock);
    status = gty_pty_write(termio->pty, bytes, length, written);
    LeaveCriticalSection(&termio->write_lock);
    return status;
}

static gty_status gty_termio_send_ring(gty_termio *termio, ring_spsc_t *ring, bool *worked) {
    size_t available = 0u, written = 0u;
    uint8_t *bytes = ring_spsc_read_acquire(ring, &available);
    gty_status status;
    if (bytes == NULL || available == 0u) return GTY_OK;
    *worked = true;
    status = gty_termio_send(termio, bytes, available, &written);
    ring_spsc_read_release(ring, available);
    return status == GTY_OK && written != available ? GTY_IO_ERROR : status;
}

static DWORD WINAPI gty_termio_writer(void *context) {
    gty_termio *termio = (gty_termio *)context;
    while (InterlockedCompareExchange(&termio->lifecycle, 0, 0) ==
           GTY_TERMIO_RUNNING) {
        bool worked = false;
        /* At most one span per channel per turn: replies get the next boundary,
         * but a continuous query stream cannot starve admitted GUI input. */
        gty_status status = gty_termio_send_ring(termio, termio->reply_ring, &worked);
        if (status == GTY_OK) status = gty_termio_send_ring(termio, termio->input_ring, &worked);
        if (status != GTY_OK) {
            EnterCriticalSection(&termio->terminal_lock);
            if (termio->reader_status == GTY_OK &&
                InterlockedCompareExchange(&termio->lifecycle, 0, 0) ==
                    GTY_TERMIO_RUNNING) termio->reader_status = status;
            LeaveCriticalSection(&termio->terminal_lock);
            (void)SetEvent(termio->damage_event);
            break;
        }
        if (!worked && WaitForSingleObject(termio->input_event, INFINITE) != WAIT_OBJECT_0)
            break;
    }
    return 0u;
}

static DWORD WINAPI gty_termio_reader(void *context) {
    gty_termio *termio = (gty_termio *)context;
    uint8_t buffer[GTY_TERMIO_READ_CAPACITY];
    BOOL parse_enabled = TRUE;

    for (;;) {
        size_t read_count = 0u;
        if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
            GTY_TERMIO_RUNNING) return 0u;
        gty_status status = gty_pty_read(termio->pty, buffer, sizeof(buffer),
                                         &read_count);
        if (status != GTY_OK) {
            if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) ==
                GTY_TERMIO_STOPPING) {
                status = GTY_OK;
            }
            EnterCriticalSection(&termio->terminal_lock);
            gty_status release = gty_screen_set_synchronized_output(&termio->terminal.screen,false);
            if (release != GTY_OK) status = release;
            if (termio->reader_status == GTY_OK)
                termio->reader_status = status;
            LeaveCriticalSection(&termio->terminal_lock);
            (void)SetEvent(termio->damage_event);
            return 0u;
        }

        if (parse_enabled) {
            gty_status terminal_status;
            uint64_t generation;
            EnterCriticalSection(&termio->terminal_lock);
            /* A failed native resize has already published its new geometry.
             * Keep draining until the lifecycle owner retires the session, but
             * never keep mutating a terminal whose first error is latched. */
            if (termio->reader_status != GTY_OK && termio->reader_status != GTY_CLOSED) {
                parse_enabled = FALSE;
                LeaveCriticalSection(&termio->terminal_lock);
                continue;
            }
            generation = termio->terminal.screen.generation;
            uint32_t image_delay;
            terminal_status = gty_terminal_advance_time(&termio->terminal, GetTickCount64(), &image_delay);
            if (terminal_status == GTY_OK) terminal_status = gty_terminal_feed(&termio->terminal, buffer,
                                                 read_count);
            if ((termio->selection.active || termio->selection_dragging) &&
                generation != termio->terminal.screen.generation) {
                gty_termio_revalidate_selection(termio);
            }
            if (terminal_status != GTY_OK) {
                gty_status release = gty_screen_set_synchronized_output(&termio->terminal.screen,false);
                if (release != GTY_OK) terminal_status = release;
                if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) == GTY_TERMIO_RUNNING &&
                    (termio->reader_status == GTY_OK || termio->reader_status == GTY_CLOSED))
                    termio->reader_status = terminal_status;
                parse_enabled = FALSE;
            }
            LeaveCriticalSection(&termio->terminal_lock);
            (void)SetEvent(termio->damage_event);
        }
    }
}

gty_status gty_termio_create(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
                             gty_termio **out_termio) {
    return gty_termio_create_with_history(allocator, cols, rows, command_line,
                                            GTY_HISTORY_DEFAULT_ROWS, out_termio);
}

static gty_status gty_termio_construct(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
    vstr directory, uint32_t history_rows, uint32_t cell_width, uint32_t cell_height,
    vstr transcript, gty_cursor_style cursor_style, gty_terminal_colors colors, unsigned clipboard_permissions, bool keyboard_protocol,
    gty_notification_policy notifications,
    gty_termio **out_termio) {
    gty_termio *termio;
    gty_status status;
    if (out_termio == NULL || !gty_allocator_valid(allocator) || cols == 0u || rows == 0u ||
        !vstr_is_valid(command_line) || command_line.len == 0u || !vstr_is_valid(directory) || !vstr_is_valid(transcript) ||
        cursor_style < GTY_CURSOR_BLINK_BLOCK || cursor_style > GTY_CURSOR_STEADY_BAR || !gty_terminal_colors_valid(colors) || !gty_notification_policy_valid(&notifications))
        return GTY_INVALID_ARGUMENT;
    *out_termio = NULL;

    void *storage = NULL; size_t bytes;
    status = gty_array_allocate(allocator, 1u, sizeof(*termio), &storage, &bytes);
    if (status != GTY_OK) return status;
    termio = storage; termio->allocator = allocator;
    if (!InitializeCriticalSectionAndSpinCount(&termio->terminal_lock, 64u)) {
        allocator.deallocate(allocator.context, termio, sizeof(*termio));
        return GTY_OUT_OF_MEMORY;
    }
    if (!InitializeCriticalSectionAndSpinCount(&termio->write_lock, 64u)) {
        DeleteCriticalSection(&termio->terminal_lock);
        allocator.deallocate(allocator.context, termio, sizeof(*termio));
        return GTY_OUT_OF_MEMORY;
    }
    termio->reader_status = GTY_OK;
    status = gty_terminal_init_transcript(allocator, &termio->terminal, (uint32_t)rows,
                                         (uint32_t)cols, history_rows, transcript, colors);
    if (status != GTY_OK) goto cleanup_lock;
    termio->screen_namespace = 1u;
    termio->terminal.screen.initial_cursor_style = cursor_style;
    termio->terminal.screen.cursor_style = cursor_style;
    termio->terminal.screen.cell_width = cell_width;
    termio->terminal.screen.cell_height = cell_height;
    status = gty_preedit_create(allocator, &termio->preedit);
    if (status != GTY_OK) goto cleanup_terminal;
    stl_status title_status=vec_alloc_new_bytes(1u,_Alignof(unsigned char),
        GTY_VT_MAX_TITLE_BYTES+1u,&allocator,&termio->title);
    if (title_status==STL_OK) title_status=vec_alloc_resize(termio->title,GTY_VT_MAX_TITLE_BYTES+1u);
    if (title_status!=STL_OK) { status=gty_allocation_status(title_status); goto cleanup_terminal; }
    stl_status ring_status = vec_alloc_new_bytes(sizeof(ring_spsc_t), _Alignof(ring_spsc_t),
        GTY_TERMIO_RING_COUNT, &allocator, &termio->ring_controls);
    if (ring_status == STL_OK) ring_status = vec_alloc_resize(termio->ring_controls, GTY_TERMIO_RING_COUNT);
    if (ring_status != STL_OK) { status = gty_allocation_status(ring_status); goto cleanup_event; }
    termio->input_ring = vec_alloc_at(termio->ring_controls, 0u);
    termio->reply_ring = vec_alloc_at(termio->ring_controls, 1u);
    termio->clipboard_ring = vec_alloc_at(termio->ring_controls, 2u);
    termio->notification_ring = vec_alloc_at(termio->ring_controls, 3u);
    if (termio->input_ring == NULL || termio->reply_ring == NULL || termio->clipboard_ring == NULL) { status = GTY_INVALID_DATA; goto cleanup_event; }
    if (termio->notification_ring == NULL) { status=GTY_INVALID_DATA; goto cleanup_event; }
    termio->damage_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    termio->input_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (termio->damage_event == NULL || termio->input_event == NULL) {
        status = GTY_DEPENDENCY_ERROR;
        goto cleanup_event;
    }
    if (!ring_spsc_init(termio->input_ring, termio->input_storage,
                         sizeof(termio->input_storage)) ||
        !ring_spsc_init(termio->reply_ring, termio->reply_storage, sizeof(termio->reply_storage)) ||
        !ring_spsc_init(termio->clipboard_ring,termio->clipboard_storage,sizeof(termio->clipboard_storage))) {
        status = GTY_DEPENDENCY_ERROR;
        goto cleanup_event;
    }
    termio->clipboard_ready = true;
    if (notifications.desktop || notifications.command_finished!=GTY_NOTIFICATION_NEVER) {
        status=gty_termio_notification_initialize(termio); if (status!=GTY_OK) goto cleanup_event;
    }
    const gty_pty_launch_options launch = {cols, rows, command_line, directory};
    status = gty_pty_launch(allocator, &launch, &termio->pty);
    if (status != GTY_OK) goto cleanup_event;
    status = gty_vt_parser_set_reply(&termio->terminal.parser, termio, gty_termio_reply);
    if (status != GTY_OK) goto cleanup_event;
    if (keyboard_protocol) {
        status = gty_vt_parser_enable_keyboard(&termio->terminal.parser);
        if (status != GTY_OK) goto cleanup_event;
    }
    status = gty_vt_parser_set_title(&termio->terminal.parser, termio, gty_termio_title);
    if (status != GTY_OK) goto cleanup_event;
    status = gty_vt_parser_set_clipboard(&termio->terminal.parser,clipboard_permissions,termio,gty_termio_clipboard);
    if (status==GTY_OK) status=gty_vt_parser_set_notification(&termio->terminal.parser,notifications,termio,gty_termio_notification_enqueue);
    if (status != GTY_OK) goto cleanup_event;
    status = gty_vt_parser_set_image_source(&termio->terminal.parser, NULL, gty_win32_read_image_source);
    if (status != GTY_OK) goto cleanup_event;
    termio->lifecycle = GTY_TERMIO_RUNNING;
    termio->reader_thread = CreateThread(NULL, 0u, gty_termio_reader, termio,
                                         0u, NULL);
    if (termio->reader_thread == NULL) {
        status = GTY_DEPENDENCY_ERROR;
        termio->lifecycle = GTY_TERMIO_STOPPING;
        goto cleanup_event;
    }
    termio->writer_thread = CreateThread(NULL, 0u, gty_termio_writer, termio,
                                         0u, NULL);
    if (termio->writer_thread == NULL) {
        status = GTY_DEPENDENCY_ERROR;
        InterlockedExchange(&termio->lifecycle, GTY_TERMIO_STOPPING);
        if (gty_pty_close(termio->pty) != GTY_OK || !gty_termio_cancel_io(termio->reader_thread) ||
            WaitForSingleObject(termio->reader_thread, INFINITE) != WAIT_OBJECT_0) abort();
        gty_termio_release_handle(termio->reader_thread);
        goto cleanup_event;
    }
    *out_termio = termio;
    return GTY_OK;

cleanup_event:
    gty_termio_notification_discard(termio);
    gty_termio_clipboard_discard(termio);
    vec_alloc_destroy(termio->ring_controls);
    if (termio->input_event != NULL) gty_termio_release_handle(termio->input_event);
    if (termio->damage_event != NULL) gty_termio_release_handle(termio->damage_event);
    gty_pty_destroy(termio->pty);
cleanup_terminal:
    gty_preedit_destroy(termio->preedit);
    vec_alloc_destroy(termio->title);
    gty_terminal_destroy(&termio->terminal);
cleanup_lock:
    DeleteCriticalSection(&termio->write_lock);
    DeleteCriticalSection(&termio->terminal_lock);
    allocator.deallocate(allocator.context, termio, sizeof(*termio));
    return status;
}

gty_status gty_termio_write(gty_termio *termio, const uint8_t *bytes,
                            size_t length, size_t *out_written) {
    if (termio == NULL || out_written == NULL ||
        (length != 0u && bytes == NULL)) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
        GTY_TERMIO_RUNNING) {
        *out_written = 0u;
        return GTY_INVALID_STATE;
    }
    if (InterlockedCompareExchange(&termio->input_mode, 1, 0) == 2)
        return GTY_INVALID_STATE;
    return gty_termio_send(termio, bytes, length, out_written);
}

static gty_status gty_termio_enqueue(gty_termio *termio, const uint8_t *bytes,
                                     size_t length, bool paste) {
    static const char prefix[] = "\x1b[200~", suffix[] = "\x1b[201~";
    uint8_t *output;
    gty_status status;
    size_t total = length;
    bool bracketed;
    if (termio == NULL || (length != 0u && bytes == NULL))
        return GTY_INVALID_ARGUMENT;
    if (length > GTY_TERMIO_INPUT_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
        GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    status = termio->reader_status;
    if (status != GTY_OK) goto cleanup;
    bracketed = paste && termio->terminal.screen.input_modes.bracketed_paste && length != 0u;
    if (bracketed) {
        size_t framing = sizeof(prefix) + sizeof(suffix) - 2u;
        if (length > GTY_TERMIO_INPUT_MAX_BYTES - framing) {
            status = GTY_CAPACITY_EXCEEDED; goto cleanup;
        }
        total += framing;
    }
    if (InterlockedCompareExchange(&termio->input_mode, 2, 0) == 1) {
        status = GTY_INVALID_STATE; goto cleanup;
    }
    if (length == 0u) goto cleanup;
    output = ring_spsc_write_acquire(termio->input_ring, total);
    if (output == NULL) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; }
    if (bracketed) {
        memcpy(output, prefix, sizeof(prefix) - 1u);
        memcpy(output + sizeof(prefix) - 1u, bytes, length);
        memcpy(output + sizeof(prefix) - 1u + length, suffix, sizeof(suffix) - 1u);
    } else memcpy(output, bytes, length);
    ring_spsc_write_release(termio->input_ring, total);
cleanup:
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != GTY_OK || length == 0u) return status;
    return SetEvent(termio->input_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

gty_status gty_termio_enqueue_input(gty_termio *termio, const uint8_t *bytes, size_t length) {
    return gty_termio_enqueue(termio, bytes, length, false);
}

gty_status gty_termio_enqueue_paste(gty_termio *termio, const uint8_t *bytes, size_t length) {
    return gty_termio_enqueue(termio, bytes, length, true);
}

gty_status gty_termio_service_clipboard(gty_termio *io, const gty_clipboard_port *port) {
    if (io == NULL || !gty_clipboard_port_valid(port)) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&io->lifecycle,0,0) != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    EnterCriticalSection(&io->terminal_lock);
    gty_status status = io->reader_status;
    gty_termio_clipboard_message *message = NULL;
    if (status == GTY_OK || status == GTY_CLOSED) message = gty_termio_clipboard_take(io);
    LeaveCriticalSection(&io->terminal_lock);
    if (status != GTY_OK && status != GTY_CLOSED) return status;
    if (message == NULL) return GTY_OK;
    gty_clipboard_port selected = *port; /* Mutable generated view, original stays borrowed/const. */
    gty_owned_bytes text = {0},reply = {0};
    if (status == GTY_CLOSED) status = GTY_OK; /* Peer EOF cancels native access. */
    else if (message->query) {
        /* Bind the GUI queued-input producer before any native read; a caller
         * that selected synchronous input cannot accept this protocol reply. */
        if (InterlockedCompareExchange(&io->input_mode,2,0) == 1) status = GTY_INVALID_STATE;
        else status = gty_clipboard_port_read(&selected,io->allocator,GTY_OSC52_MAX_TEXT_BYTES,&text);
        if (status == GTY_OK && (text.bytes.data == NULL || !gty_owned_bytes_matches(&text,io->allocator))) status = GTY_INVALID_DATA;
        if (status == GTY_OK) status = gty_osc52_reply(io->allocator,message->selection,text.bytes,&reply);
        if (status == GTY_OK) status = gty_termio_enqueue_input(io,(const uint8_t *)reply.bytes.data,reply.bytes.len);
    } else status = gty_clipboard_port_write(&selected,vstr_from_buf((const char *)(message+1),message->length));
    gty_owned_bytes_destroy(&text); gty_owned_bytes_destroy(&reply);
    size_t extent = message->bytes;
    io->allocator.deallocate(io->allocator.context,message,extent);
    EnterCriticalSection(&io->terminal_lock);
    io->clipboard_bytes -= extent;
    if (status != GTY_OK && io->reader_status == GTY_OK) io->reader_status = status;
    LeaveCriticalSection(&io->terminal_lock);
    return status;
}

gty_status gty_termio_input_modes(gty_termio *termio, gty_vt_input_modes *out_modes) {
    if (termio == NULL || out_modes == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    gty_status status = gty_screen_input_modes(&termio->terminal.screen,out_modes);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_directory(gty_termio *termio, gty_shell_directory *out) {
    if (termio == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    gty_status status = termio->reader_status;
    if (status == GTY_CLOSED) status = GTY_OK; /* Normal EOF retains Session metadata. */
    if (status == GTY_OK) *out = termio->terminal.screen.shell_directory;
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_progress(gty_termio *termio, gty_progress *out) {
    if (termio == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    gty_status status = termio->reader_status;
    if (status == GTY_CLOSED) status = GTY_OK; /* Normal EOF retains Session metadata. */
    if (status == GTY_OK && !gty_progress_valid(&termio->terminal.screen.progress)) status = GTY_INVALID_STATE;
    if (status == GTY_OK) *out = termio->terminal.screen.progress;
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}
gty_status gty_termio_notification(gty_termio *io,gty_notification *out) {
    if (io==NULL || out==NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&io->terminal_lock);
    gty_status status=io->reader_status;
    if (status==GTY_CLOSED) status=GTY_OK;
    if (status==GTY_OK) {
        gty_notification value;
        if (!gty_termio_notification_take(io,&value)) status=GTY_TIMEOUT;
        else {
            if (!gty_notification_valid(&value)) status=GTY_INVALID_DATA;
            else *out=value;
        }
    }
    LeaveCriticalSection(&io->terminal_lock); return status;
}

gty_status gty_termio_copy_title(gty_termio *termio, char *destination, size_t capacity,
                                 size_t *out_length, uint64_t *out_generation) {
    size_t length;
    if (termio == NULL || destination == NULL || out_length == NULL || out_generation == NULL)
        return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    length = termio->title_length;
    *out_length = length;
    *out_generation = termio->title_generation;
    if (capacity > length) memcpy(destination,vec_data_const(vec_alloc_view(termio->title)),length+1u);
    LeaveCriticalSection(&termio->terminal_lock);
    return capacity > length ? GTY_OK : GTY_CAPACITY_EXCEEDED;
}

gty_status gty_termio_copy_hyperlink(gty_termio *termio, uint32_t row, uint32_t col,
                                     char *destination, size_t capacity,
                                     size_t *out_length, uint64_t *out_generation) {
    gty_status status;
    if (termio == NULL || out_generation == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    status = gty_screen_copy_hyperlink(&termio->terminal.screen, row, col, destination, capacity, out_length);
    if (status == GTY_OK || status == GTY_CAPACITY_EXCEEDED)
        *out_generation = termio->terminal.screen.generation;
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_links_snapshot(gty_termio *termio, gty_link_snapshot **out) {
    if (termio == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    gty_status status = gty_screen_links_snapshot(&termio->terminal.screen, out);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_regex_capture(gty_termio *termio, gty_regex_capture_request *request) {
    if (termio == NULL || request == NULL) return GTY_INVALID_ARGUMENT;
    if (request->snapshot != NULL || request->namespace_id != 0u) return GTY_INVALID_STATE;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    const gty_screen *screen = &termio->terminal.screen;
    gty_status status = termio->reader_status;
    gty_regex_snapshot *snapshot = NULL;
    if (status == GTY_OK || status == GTY_CLOSED) {
        status = GTY_INVALID_STATE;
        if (termio->screen_namespace != 0u && screen->rows != 0u && screen->view_offset <= screen->history_count) {
            uint32_t top = gty_termio_view_top(screen);
            status = gty_screen_regex_snapshot(termio->allocator,screen,request->pattern,request->length,
                top,top+screen->rows-1u,request->limits,&snapshot);
            if (status == GTY_OK) { request->snapshot = snapshot; request->namespace_id = termio->screen_namespace; }
        }
    }
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}
gty_status gty_termio_regex_current(gty_termio *termio, gty_regex_current_request *request) {
    if (termio == NULL || request == NULL || request->snapshot == NULL || request->namespace_id == 0u ||
        request->index >= gty_regex_snapshot_count(request->snapshot)) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    gty_regex_target_state state = {0}; gty_status status = GTY_OK;
    EnterCriticalSection(&termio->terminal_lock);
    status = termio->reader_status;
    if (status == GTY_OK || status == GTY_CLOSED) {
        status = GTY_OK;
        if (termio->screen_namespace == 0u) status = GTY_INVALID_STATE;
        else if (termio->screen_namespace == request->namespace_id)
            status = gty_screen_regex_snapshot_current(&termio->terminal.screen,request->snapshot,request->index,&state);
    }
    LeaveCriticalSection(&termio->terminal_lock);
    if (status == GTY_OK) request->state = state;
    return status;
}

gty_status gty_termio_link_current(gty_termio *termio, const gty_link_snapshot *snapshot,
    size_t index, bool *out_current) {
    if (termio == NULL || snapshot == NULL || out_current == NULL ||
        snapshot->count > GTY_LINK_MAX_VISIBLE_TARGETS || index >= snapshot->count) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    char uri[GTY_LINK_MAX_BYTES + 1u]; size_t length;
    bool current = false;
    gty_status status = GTY_OK;
    EnterCriticalSection(&termio->terminal_lock);
    if (termio->terminal.screen.generation == snapshot->generation) {
        const gty_link_target *target = &snapshot->targets[index];
        status = gty_screen_copy_hyperlink(&termio->terminal.screen, target->row, target->col, uri, sizeof(uri), &length);
        if (status == GTY_OK) current = vstr_eq(vstr_from_buf(uri, length), target->uri);
    }
    LeaveCriticalSection(&termio->terminal_lock);
    if (status == GTY_OK) *out_current = current;
    return status;
}

gty_status gty_termio_wait_damage(gty_termio *termio, uint32_t timeout_ms) {
    DWORD result;
    if (termio == NULL || termio->damage_event == NULL)
        return GTY_INVALID_ARGUMENT;
    result = WaitForSingleObject(termio->damage_event, (DWORD)timeout_ms);
    if (result == WAIT_OBJECT_0) return GTY_OK;
    if (result == WAIT_TIMEOUT) return GTY_TIMEOUT;
    return GTY_DEPENDENCY_ERROR;
}

gty_status gty_termio_wait_any_damage(gty_termio *const *sources, size_t count, uint32_t timeout_ms) {
    HANDLE events[MAXIMUM_WAIT_OBJECTS];
    size_t i, j;
    DWORD result;
    if (sources == NULL || count == 0u || count > MAXIMUM_WAIT_OBJECTS) return GTY_INVALID_ARGUMENT;
    for (i = 0u; i < count; ++i) {
        if (sources[i] == NULL || sources[i]->damage_event == NULL) return GTY_INVALID_ARGUMENT;
        for (j = 0u; j < i; ++j) if (sources[j] == sources[i]) return GTY_INVALID_ARGUMENT;
        events[i] = sources[i]->damage_event;
    }
    result = WaitForMultipleObjects((DWORD)count, events, FALSE, timeout_ms);
    if (result < WAIT_OBJECT_0 + count) return GTY_OK;
    return result == WAIT_TIMEOUT ? GTY_TIMEOUT : GTY_DEPENDENCY_ERROR;
}

gty_status gty_termio_wake(gty_termio *termio) {
    if (termio == NULL || termio->damage_event == NULL)
        return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
        GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    return SetEvent(termio->damage_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

gty_status gty_termio_dimensions(gty_termio *termio, uint32_t *out_rows,
                                 uint32_t *out_cols) {
    if (termio == NULL || out_rows == NULL || out_cols == NULL)
        return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    *out_rows = termio->terminal.screen.rows;
    *out_cols = termio->terminal.screen.cols;
    LeaveCriticalSection(&termio->terminal_lock);
    return GTY_OK;
}

gty_status gty_termio_create_with_history(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
    uint32_t history_rows, gty_termio **out_termio) {
    return gty_termio_construct(allocator, cols, rows, command_line, (vstr){0}, history_rows, 0u, 0u, (vstr){0}, GTY_CURSOR_DEFAULT_STYLE, gty_terminal_colors_defaults(), 0u, false, (gty_notification_policy){0}, out_termio);
}
gty_status gty_termio_create_with_metrics(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
    uint32_t history_rows, uint32_t width, uint32_t height, gty_termio **out_termio) {
    if (width == 0u || height == 0u || width > 4096u || height > 4096u) return GTY_INVALID_ARGUMENT;
    return gty_termio_construct(allocator, cols, rows, command_line, (vstr){0}, history_rows, width, height, (vstr){0}, GTY_CURSOR_DEFAULT_STYLE, gty_terminal_colors_defaults(), 0u, false, (gty_notification_policy){0}, out_termio);
}

gty_status gty_termio_launch(stl_allocator allocator, const gty_session_options *options, gty_termio **out_termio) {
    gty_status status = gty_session_options_validate(options);
    if (status != GTY_OK) return status;
    if (options->launch_kind != GTY_SESSION_LAUNCH_WIN32) return GTY_INVALID_ARGUMENT;
    return gty_termio_construct(allocator, options->cols, options->rows, options->command_line, options->directory,
        options->history_rows, options->cell_width, options->cell_height, options->transcript, options->cursor_style, options->colors, options->clipboard_permissions, options->keyboard_protocol, options->notifications, out_termio);
}
gty_status gty_termio_set_cell_metrics(gty_termio *termio, uint32_t width, uint32_t height) {
    if (termio == NULL || width == 0u || height == 0u || width > 4096u || height > 4096u) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    gty_status status = GTY_OK;
    if (termio->terminal.screen.cell_width != width || termio->terminal.screen.cell_height != height) {
        if (termio->terminal.screen.cell_width != 0u && termio->terminal.screen.cell_height != 0u)
            status = gty_screen_set_synchronized_output(&termio->terminal.screen,false);
        if (status == GTY_OK) {
            termio->terminal.screen.cell_width = width; termio->terminal.screen.cell_height = height;
            gty_screen_mark_all_dirty(&termio->terminal.screen);
        }
    }
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_end_synchronized_output(gty_termio *termio) {
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    bool held = gty_screen_synchronized_output(&termio->terminal.screen);
    gty_status status = gty_screen_set_synchronized_output(&termio->terminal.screen,false);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status == GTY_OK && held && !SetEvent(termio->damage_event)) status = GTY_DEPENDENCY_ERROR;
    return status;
}

gty_status gty_termio_rebase_colors(gty_termio *termio, const gty_terminal_colors *colors) {
    if (termio == NULL || colors == NULL || !gty_terminal_colors_valid(*colors)) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    gty_status status = termio->reader_status;
    if (status == GTY_OK || status == GTY_CLOSED) status = gty_screen_rebase_colors(&termio->terminal.screen,colors);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status == GTY_OK && !SetEvent(termio->damage_event)) status = GTY_DEPENDENCY_ERROR;
    return status;
}
gty_status gty_termio_resize(gty_termio *termio, uint16_t cols, uint16_t rows) {
    gty_screen candidate, previous;
    gty_status status;
    uint32_t history_rows;
    if (termio == NULL || cols == 0u || rows == 0u) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) !=
        GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    status = termio->reader_status;
    if (status != GTY_OK && status != GTY_CLOSED) {
        LeaveCriticalSection(&termio->terminal_lock); return status;
    }
    if (termio->screen_namespace == 0u) {
        LeaveCriticalSection(&termio->terminal_lock); return GTY_INVALID_STATE;
    }
    if (termio->terminal.screen.cols == cols && termio->terminal.screen.rows == rows) {
        LeaveCriticalSection(&termio->terminal_lock); return GTY_OK;
    }
    if (termio->screen_namespace == UINT64_MAX) {
        LeaveCriticalSection(&termio->terminal_lock); return GTY_CAPACITY_EXCEEDED;
    }
    history_rows = termio->terminal.screen.history_capacity;
    LeaveCriticalSection(&termio->terminal_lock);
    status = gty_screen_init_with_history(termio->allocator, &candidate, rows, cols, history_rows);
    if (status != GTY_OK) return status;
    EnterCriticalSection(&termio->terminal_lock);
    status = termio->reader_status;
    if (status != GTY_OK && status != GTY_CLOSED) {
        LeaveCriticalSection(&termio->terminal_lock);
        gty_screen_destroy(&candidate); return status;
    }
    previous = termio->terminal.screen;
    status = gty_screen_copy_reflowed(&previous, &candidate);
    if (status != GTY_OK) {
        LeaveCriticalSection(&termio->terminal_lock);
        gty_screen_destroy(&candidate); return status;
    }
    termio->terminal.screen = candidate;
    ++termio->screen_namespace;
    gty_termio_forget_selection(termio);
    LeaveCriticalSection(&termio->terminal_lock);
    /* Publish the parser's grid before ConPTY can cause a new-size repaint.
     * The native call stays outside terminal_lock so its output keeps draining.
     * ConPTY provides no byte-stream resize ACK: already buffered output is
     * interpreted using the published grid, never replayed or parsed twice. */
    status = gty_pty_resize(termio->pty, cols, rows);
    gty_screen_destroy(&previous);
    EnterCriticalSection(&termio->terminal_lock);
    if (status != GTY_OK && (termio->reader_status == GTY_OK || termio->reader_status == GTY_CLOSED))
        termio->reader_status = status;
    if (termio->reader_status != GTY_OK && termio->reader_status != GTY_CLOSED)
        status = termio->reader_status;
    LeaveCriticalSection(&termio->terminal_lock);
    if (!SetEvent(termio->damage_event)) {
        EnterCriticalSection(&termio->terminal_lock);
        if (termio->reader_status == GTY_OK || termio->reader_status == GTY_CLOSED)
            termio->reader_status = GTY_DEPENDENCY_ERROR;
        status = termio->reader_status;
        LeaveCriticalSection(&termio->terminal_lock);
    }
    return status;
}

gty_status gty_termio_history_info(gty_termio *termio, gty_history_info *out_info) {
    const gty_screen *screen;
    if (termio == NULL || out_info == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    screen = &termio->terminal.screen;
    *out_info = screen->alternate_active ? (gty_history_info){0} :
        (gty_history_info){screen->history_count, screen->history_capacity, screen->view_offset};
    LeaveCriticalSection(&termio->terminal_lock);
    return GTY_OK;
}

gty_status gty_termio_scroll_view(gty_termio *termio, int64_t rows) {
    bool changed;
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != GTY_TERMIO_RUNNING)
        return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    changed = gty_screen_scroll_view(&termio->terminal.screen, rows);
    LeaveCriticalSection(&termio->terminal_lock);
    return !changed || SetEvent(termio->damage_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

static gty_status gty_termio_find_mode(gty_termio *termio, vstr query, bool regex,
    bool backwards, bool restart, gty_search_match *out_match) {
    uint32_t scalars[GTY_SEARCH_MAX_CODEPOINTS];
    size_t length = 0u;
    gty_search_match match;
    gty_search_origin origin;
    gty_status status;
    gty_screen *screen;
    uint32_t history, top;
    if (termio == NULL || out_match == NULL || !vstr_is_valid(query) || query.len == 0u)
        return GTY_INVALID_ARGUMENT;
    if (query.len > GTY_SEARCH_MAX_CODEPOINTS * 4u) return GTY_CAPACITY_EXCEEDED;
    if (!vstr_utf8_valid(query)) return GTY_INVALID_DATA;
    while (query.len != 0u) {
        if (length == GTY_SEARCH_MAX_CODEPOINTS) return GTY_CAPACITY_EXCEEDED;
        if (!vstr_utf8_next(&query, &scalars[length++])) return GTY_INVALID_DATA;
    }
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != GTY_TERMIO_RUNNING)
        return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    screen = &termio->terminal.screen;
    history = screen->alternate_active ? 0u : screen->history_count;
    top = history - screen->view_offset;
    gty_browse_cursor browse;
    status = gty_screen_browse_get(screen,&browse);
    if (status != GTY_OK) { LeaveCriticalSection(&termio->terminal_lock); return status; }
    if (browse.active) {
        origin = (gty_search_origin){browse.point.row,browse.point.col,!restart};
    } else if (!restart && termio->selection.active) {
        origin = (gty_search_origin){termio->selection.first_row, termio->selection.first_col, true};
    } else {
        origin = backwards ? (gty_search_origin){top + screen->rows - 1u, screen->cols - 1u, false} :
            (gty_search_origin){top, 0u, false};
    }
    status = regex ? gty_screen_find_regex(screen, scalars, length, origin, backwards, &match) :
        gty_screen_find(screen, scalars, length, origin, backwards, &match);
    if (status == GTY_OK && match.found) {
        if (browse.active) {
            status = gty_screen_browse_seek(screen,(gty_text_point){match.row,match.first_col});
            if (status != GTY_OK) { LeaveCriticalSection(&termio->terminal_lock); return status; }
        }
        uint32_t next_top = match.row < history ? match.row : history;
        screen->view_offset = history - next_top;
        termio->selection = (gty_selection){match.row, match.first_col,
            match.last_row, match.last_col, true, false};
        termio->selection_dragging = false;
        termio->selection_moved = false;
        termio->selection_browsing = false;
        status = gty_termio_remember_selection(termio);
        gty_screen_mark_all_dirty(screen);
    }
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != GTY_OK) return status;
    *out_match = match;
    return !match.found || SetEvent(termio->damage_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

gty_status gty_termio_find(gty_termio *termio, vstr query, bool backwards, bool restart,
    gty_search_match *out_match) {
    return gty_termio_find_mode(termio, query, false, backwards, restart, out_match);
}

gty_status gty_termio_find_regex(gty_termio *termio, vstr pattern, bool backwards, bool restart,
    gty_search_match *out_match) {
    return gty_termio_find_mode(termio, pattern, true, backwards, restart, out_match);
}

gty_status gty_termio_shell_action(gty_termio *termio, bool output, bool backwards, bool *out_changed) {
    if (termio == NULL || out_changed == NULL) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    bool changed = false;
    gty_status status;
    EnterCriticalSection(&termio->terminal_lock);
    gty_screen *screen = &termio->terminal.screen;
    uint32_t history = screen->alternate_active ? 0u : screen->history_count;
    if (screen->view_offset > history) {
        LeaveCriticalSection(&termio->terminal_lock); return GTY_INVALID_STATE;
    }
    uint32_t top = history-screen->view_offset;
    if (output) {
        gty_search_origin origin;
        if (termio->selection.active) origin = backwards ?
            (gty_search_origin){termio->selection.first_row,termio->selection.first_col,true} :
            (gty_search_origin){termio->selection.last_row,termio->selection.last_col,true};
        else origin = backwards ? (gty_search_origin){top+screen->rows-1u,screen->cols,false} :
            (gty_search_origin){top,0u,false};
        gty_selection selection;
        status = gty_screen_command_output(screen,origin,backwards,&selection);
        if (status == GTY_OK && selection.active) {
            termio->selection = selection;
            termio->selection_dragging = termio->selection_moved = false;
            termio->selection_browsing = false;
            status = gty_termio_remember_selection(termio);
            if (status == GTY_OK) {
                screen->view_offset = history-(selection.first_row < history ? selection.first_row : history);
                changed = true;
            }
        }
    } else {
        gty_semantic_position position;
        gty_search_origin origin = {top,backwards ? 0u : screen->cols,false};
        status = gty_screen_prompt(screen,origin,backwards,&position);
        if (status == GTY_OK && position.found) {
            uint32_t offset = history-(position.row < history ? position.row : history);
            changed = offset != screen->view_offset;
            screen->view_offset = offset;
        }
    }
    if (changed) gty_screen_mark_all_dirty(screen);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != GTY_OK) return status;
    if (changed && !SetEvent(termio->damage_event)) return GTY_DEPENDENCY_ERROR;
    *out_changed = changed; return GTY_OK;
}

static gty_status gty_termio_browse_state(const gty_termio *termio, gty_browse_state *out) {
    gty_browse_cursor cursor;
    gty_status status = gty_screen_browse_get(&termio->terminal.screen,&cursor);
    if (status != GTY_OK) return status;
    if (termio->selection_browsing && (!cursor.active || !termio->selection.active || termio->selection_dragging ||
        (unsigned)termio->selection_unit > GTY_SELECT_RECTANGLE ||
        termio->selection_anchor_row < termio->selection.first_row || termio->selection_anchor_row > termio->selection.last_row))
        return GTY_INVALID_STATE;
    *out = (gty_browse_state){cursor,termio->selection_browsing,
        termio->selection_browsing ? termio->selection_unit : GTY_SELECT_CHARACTER};
    return GTY_OK;
}

/* Verify admission before a cursor mutation. The same locked rows are consumed
 * by remember_selection after commit; no second cache or allocation is needed. */
static gty_status gty_termio_browse_admit_selection(const gty_screen *screen, const gty_selection *selection) {
    for (uint32_t row = selection->first_row; row <= selection->last_row; ++row)
        if (gty_screen_logical_row_token(screen,row) == 0u) return GTY_CAPACITY_EXCEEDED;
    return GTY_OK;
}

static gty_status gty_termio_browse_locked(gty_termio *termio, const gty_browse_request *request, gty_browse_state *out) {
    gty_screen *screen = &termio->terminal.screen;
    gty_browse_state before;
    gty_status status = gty_termio_browse_state(termio,&before);
    if (status != GTY_OK) return status;
    if (request->operation == GTY_BROWSE_GET) { *out = before; return GTY_OK; }
    if (request->operation == GTY_BROWSE_ENTER || request->operation == GTY_BROWSE_LEAVE) {
        bool enter = request->operation == GTY_BROWSE_ENTER;
        status = gty_screen_browse_set(screen,enter);
        if (status != GTY_OK) return status;
        if (before.cursor.active != enter) gty_termio_forget_selection(termio);
        return gty_termio_browse_state(termio,out);
    }
    if (!before.cursor.active) return GTY_INVALID_STATE;
    if (request->operation == GTY_BROWSE_CLEAR) {
        bool changed = termio->selection.active || termio->selection_dragging || termio->selection_browsing;
        gty_termio_forget_selection(termio);
        if (changed) {
            (void)gty_screen_set_synchronized_output(screen,false);
            gty_screen_mark_all_dirty(screen);
        }
        return gty_termio_browse_state(termio,out);
    }
    gty_text_point next = before.cursor.point;
    bool selecting = request->operation == GTY_BROWSE_SELECT || before.selecting;
    gty_selection_unit unit = request->operation == GTY_BROWSE_SELECT ? request->unit : before.unit;
    gty_text_point anchor = request->operation == GTY_BROWSE_SELECT ? next :
        (gty_text_point){termio->selection_anchor_row,termio->selection_anchor_col};
    if (request->operation == GTY_BROWSE_MOVE) {
        status = gty_screen_text_move(screen,next,request->motion,request->count,before.cursor.preferred_col,&next);
    } else if (request->operation == GTY_BROWSE_SEEK) {
        gty_selection normalized;
        status = gty_screen_text_select(screen,request->point,request->point,GTY_SELECT_CHARACTER,&normalized);
        if (status != GTY_OK) return status;
        next = (gty_text_point){normalized.first_row,normalized.first_col};
    }
    if (status != GTY_OK) return status;
    if (selecting) {
        gty_selection candidate;
        status = gty_screen_text_select(screen,anchor,next,unit,&candidate);
        if (status != GTY_OK) return status;
        status = gty_termio_browse_admit_selection(screen,&candidate);
        if (status != GTY_OK) return status;
        if (request->operation == GTY_BROWSE_MOVE) status = gty_screen_browse_move(screen,request->motion,request->count);
        else if (request->operation == GTY_BROWSE_SEEK) status = gty_screen_browse_seek(screen,request->point);
        if (status != GTY_OK) return status;
        termio->selection = candidate;
        termio->selection_anchor_row = anchor.row; termio->selection_anchor_col = anchor.col;
        termio->selection_unit = unit;
        termio->selection_dragging = termio->selection_moved = false; termio->selection_browsing = true;
        status = gty_termio_remember_selection(termio);
        if (status != GTY_OK) return status;
        (void)gty_screen_set_synchronized_output(screen,false);
        gty_screen_mark_all_dirty(screen);
        return gty_termio_browse_state(termio,out);
    }
    if (request->operation == GTY_BROWSE_MOVE) status = gty_screen_browse_move(screen,request->motion,request->count);
    else if (request->operation == GTY_BROWSE_SEEK) status = gty_screen_browse_seek(screen,request->point);
    if (status != GTY_OK) return status;
    gty_termio_forget_selection(termio);
    return gty_termio_browse_state(termio,out);
}

gty_status gty_termio_browse(gty_termio *termio, const gty_browse_request *request, gty_browse_state *out) {
    if (termio == NULL || out == NULL || !gty_browse_request_valid(request)) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle,0,0) != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    gty_browse_state state;
    EnterCriticalSection(&termio->terminal_lock);
    uint64_t generation = termio->terminal.screen.generation;
    gty_status status = gty_termio_browse_locked(termio,request,&state);
    bool changed = generation != termio->terminal.screen.generation;
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != GTY_OK) return status;
    if (changed && !SetEvent(termio->damage_event)) return GTY_DEPENDENCY_ERROR;
    *out = state; return GTY_OK;
}

gty_status gty_termio_preedit(gty_termio *termio, vstr text, const uint8_t *attributes, size_t units, size_t caret) {
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    gty_status status = gty_preedit_update(termio->preedit, text, attributes, units, caret);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != GTY_OK) return status;
    return SetEvent(termio->damage_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

gty_status gty_termio_ime_cursor(gty_termio *termio, uint32_t *out_row, uint32_t *out_col) {
    if (termio == NULL || out_row == NULL || out_col == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    const gty_screen *s = &termio->terminal.screen;
    uint32_t row = s->cursor_row, col = s->cursor_col < s->cols ? s->cursor_col : s->cols - 1u;
    const gty_cell *cell = gty_screen_view_cell(s, s->view_offset == 0u ? row : 0u, col);
    if (s->view_offset == 0u && gty_cell_is_continuation(cell) && col != 0u) --col;
    gty_status status = s->view_offset != 0u ? GTY_OK :
        gty_preedit_cursor(termio->preedit, s->rows, s->cols, row, col, &row, &col);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status == GTY_OK) { *out_row = row; *out_col = col; }
    return status;
}

gty_status gty_termio_copy_text(gty_termio *termio, char *destination,
                                size_t capacity, size_t *out_length) {
    gty_status status;
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    status = gty_screen_copy_text(&termio->terminal.screen, destination, capacity, out_length);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_copy_transcript(stl_allocator allocator,gty_termio *termio,size_t max_bytes,gty_owned_bytes *out_text) {
    if (!gty_allocator_valid(allocator) || termio == NULL || out_text == NULL || max_bytes > GTY_TRANSCRIPT_MAX_BYTES) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out_text)) return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    gty_status status = termio->reader_status;
    gty_owned_bytes text={0}; size_t length = 0u;
    if (status == GTY_OK || status == GTY_CLOSED) {
        status = gty_screen_copy_transcript(&termio->terminal.screen, NULL, 0u, &length);
        if (status == GTY_CAPACITY_EXCEEDED) {
            status=gty_owned_bytes_allocate(allocator,length,max_bytes,&text);
            if (status==GTY_OK) status=gty_screen_copy_transcript(&termio->terminal.screen,
                (char *)text.bytes.data,length+1u,&length);
        }
    }
    LeaveCriticalSection(&termio->terminal_lock);
    if (status == GTY_OK) *out_text = text;
    else gty_owned_bytes_destroy(&text);
    return status;
}

gty_status gty_termio_copy_for_clipboard(gty_termio *termio, char *destination,
                                        size_t capacity, size_t *out_length) {
    gty_status status;
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    status = gty_screen_copy_logical_lines(&termio->terminal.screen,
        termio->selection.active ? &termio->selection : NULL, destination, capacity, out_length);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_selection_get(gty_termio *termio, gty_selection *out_selection) {
    if (termio == NULL || out_selection == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    *out_selection = gty_termio_selection_projection(termio);
    LeaveCriticalSection(&termio->terminal_lock);
    return GTY_OK;
}

gty_status gty_termio_selection_end(gty_termio *termio) {
    gty_status status;
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    termio->selection_dragging = false;
    status = gty_termio_remember_selection(termio);
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_selection_clear(gty_termio *termio, bool *out_cleared) {
    bool repaint;
    if (termio == NULL || out_cleared == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    repaint = termio->selection.active;
    *out_cleared = repaint || termio->selection_dragging;
    gty_termio_forget_selection(termio);
    if (repaint) gty_screen_mark_all_dirty(&termio->terminal.screen);
    LeaveCriticalSection(&termio->terminal_lock);
    return !repaint || SetEvent(termio->damage_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

gty_status gty_termio_selection_begin(gty_termio *termio, uint32_t row, uint32_t col) {
    return gty_termio_selection_begin_unit(termio, row, col, GTY_SELECT_CHARACTER);
}

gty_status gty_termio_selection_begin_unit(gty_termio *termio, uint32_t row, uint32_t col,
                                          gty_selection_unit unit) {
    bool repaint;
    gty_selection candidate;
    gty_status status;
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != GTY_TERMIO_RUNNING)
        return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    gty_screen *screen = &termio->terminal.screen;
    if (row >= screen->rows) { LeaveCriticalSection(&termio->terminal_lock); return GTY_INVALID_ARGUMENT; }
    uint32_t anchor = gty_termio_view_top(screen) + row;
    status = gty_selection_set_logical_unit(&candidate, screen, anchor, col, anchor, col, unit);
    if (status != GTY_OK) { LeaveCriticalSection(&termio->terminal_lock); return status; }
    bool immediate = unit == GTY_SELECT_WORD || unit == GTY_SELECT_LINE;
    if (!immediate) candidate = (gty_selection){0};
    repaint = termio->selection.active || candidate.active;
    termio->selection = candidate;
    termio->selection_anchor_row = anchor;
    termio->selection_anchor_col = col;
    termio->selection_dragging = true;
    termio->selection_browsing = false;
    termio->selection_moved = immediate;
    termio->selection_unit = unit;
    termio->selection_row_count = 0u;
    if (repaint) gty_screen_mark_all_dirty(&termio->terminal.screen);
    LeaveCriticalSection(&termio->terminal_lock);
    return !repaint || SetEvent(termio->damage_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}

static gty_status gty_termio_selection_extend(gty_termio *termio, int64_t scroll_rows,
    uint32_t row, uint32_t col, bool finish, bool strict, bool *out_dragging) {
    gty_selection candidate;
    gty_status status;
    bool moved, repaint = false;
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&termio->lifecycle, 0, 0) != GTY_TERMIO_RUNNING)
        return GTY_INVALID_STATE;
    EnterCriticalSection(&termio->terminal_lock);
    gty_screen *screen = &termio->terminal.screen;
    if (row >= screen->rows || col >= screen->cols) {
        LeaveCriticalSection(&termio->terminal_lock); return GTY_INVALID_ARGUMENT;
    }
    if (!termio->selection_dragging) {
        LeaveCriticalSection(&termio->terminal_lock);
        if (strict) return GTY_INVALID_STATE;
        *out_dragging = false; return GTY_OK;
    }
    repaint = gty_screen_scroll_view(screen, scroll_rows);
    uint32_t logical_row = gty_termio_view_top(screen) + row;
    status = gty_selection_set_logical_unit(&candidate, screen,
        termio->selection_anchor_row, termio->selection_anchor_col, logical_row, col, termio->selection_unit);
    if (status == GTY_OK) {
        moved = termio->selection_moved || logical_row != termio->selection_anchor_row ||
            col != termio->selection_anchor_col;
        if (moved) {
            const gty_selection *old = &termio->selection;
            repaint = repaint || !old->active || old->first_row != candidate.first_row ||
                old->first_col != candidate.first_col || old->last_row != candidate.last_row ||
                old->last_col != candidate.last_col;
            termio->selection = candidate;
        }
        termio->selection_moved = moved;
        if (finish) {
            termio->selection_dragging = false;
            status = gty_termio_remember_selection(termio);
        }
        if (repaint) gty_screen_mark_all_dirty(&termio->terminal.screen);
    }
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != GTY_OK) return status;
    if (repaint && !SetEvent(termio->damage_event)) return GTY_DEPENDENCY_ERROR;
    *out_dragging = !finish;
    return GTY_OK;
}

gty_status gty_termio_selection_update(gty_termio *termio, uint32_t row, uint32_t col, bool finish) {
    bool dragging;
    return gty_termio_selection_extend(termio, 0, row, col, finish, true, &dragging);
}

gty_status gty_termio_selection_drag(gty_termio *termio, int64_t scroll_rows,
    uint32_t row, uint32_t col, bool finish, bool *out_dragging) {
    if (out_dragging == NULL) return GTY_INVALID_ARGUMENT;
    return gty_termio_selection_extend(termio, scroll_rows, row, col, finish, false, out_dragging);
}

gty_status gty_termio_cursor(gty_termio *termio, uint32_t *out_row, uint32_t *out_col) {
    const gty_screen *screen;
    if (termio == NULL || out_row == NULL || out_col == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    screen = &termio->terminal.screen;
    *out_row = screen->cursor_row;
    *out_col = screen->cursor_col < screen->cols ? screen->cursor_col : screen->cols - 1u;
    LeaveCriticalSection(&termio->terminal_lock);
    return GTY_OK;
}

gty_status gty_termio_sync_render_state(gty_termio *termio,
                                        gty_render_state *render_state,
                                        size_t *out_rows_copied) {
    gty_status status;
    if (termio == NULL || render_state == NULL || out_rows_copied == NULL)
        return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    uint32_t delay;
    status = gty_terminal_advance_time(&termio->terminal, GetTickCount64(), &delay);
    if (status == GTY_OK) status = gty_render_state_sync(render_state, &termio->terminal.screen,
                                   out_rows_copied);
    bool held = gty_screen_synchronized_output(&termio->terminal.screen);
    if (status == GTY_OK && !held && termio->selection.active) {
        gty_selection visible = gty_termio_selection_projection(termio);
        uint32_t row, col;
        /* Overlay is idempotent and touches only the consumer's snapshot. All
         * selection transitions mark the source dirty so old overlays vanish. */
        for (row = visible.first_row; visible.active && row <= visible.last_row; ++row) {
            uint32_t first = visible.rectangular || row == visible.first_row ? visible.first_col : 0u;
            uint32_t last = visible.rectangular || row == visible.last_row ? visible.last_col :
                render_state->cols - 1u;
            const gty_cell *cells = gty_screen_view_cell(&termio->terminal.screen, row, 0u);
            if (first != 0u && gty_cell_is_continuation(&cells[first])) --first;
            if (last + 1u < render_state->cols && cells[last].width == 2u) ++last;
            for (col = first; col <= last; ++col) {
                gty_cell *cell = &render_state->cells[(size_t)row * render_state->cols + col];
                cell->foreground = termio->terminal.screen.colors.selection_foreground;
                cell->background = termio->terminal.screen.colors.selection_background;
                cell->attrs = (uint16_t)((cell->attrs & (uint16_t)~GTY_ATTR_INVERSE) | GTY_ATTR_BACKGROUND_SET);
            }
        }
    }
    if (status == GTY_OK && !held && termio->terminal.screen.view_offset == 0u && !termio->terminal.screen._browse.active) {
        size_t touched;
        status = gty_preedit_apply(termio->preedit, render_state, &touched);
        if (status == GTY_OK && *out_rows_copied == 0u) *out_rows_copied = touched;
    }
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_last_status(gty_termio *termio) {
    gty_status status;
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    EnterCriticalSection(&termio->terminal_lock);
    status = termio->reader_status;
    LeaveCriticalSection(&termio->terminal_lock);
    return status;
}

gty_status gty_termio_poll_exit(gty_termio *termio, uint32_t *out_exit_code) {
    if (termio == NULL || out_exit_code == NULL) return GTY_INVALID_ARGUMENT;
    return gty_pty_wait(termio->pty, 0u, out_exit_code);
}

gty_status gty_termio_stop(gty_termio *termio) {
    LONG previous;
    DWORD wait_result;
    if (termio == NULL) return GTY_INVALID_ARGUMENT;
    previous = InterlockedCompareExchange(&termio->lifecycle,
                                           GTY_TERMIO_STOPPING,
                                           GTY_TERMIO_RUNNING);
    if (previous == GTY_TERMIO_STOPPED) return GTY_OK;
    if (previous != GTY_TERMIO_RUNNING) return GTY_INVALID_STATE;

    EnterCriticalSection(&termio->terminal_lock);
    bool held = gty_screen_synchronized_output(&termio->terminal.screen);
    gty_status status = gty_screen_set_synchronized_output(&termio->terminal.screen,false);
    LeaveCriticalSection(&termio->terminal_lock);
    if (status != GTY_OK) return status;
    if (held && !SetEvent(termio->damage_event)) return GTY_DEPENDENCY_ERROR;
    status = gty_pty_close(termio->pty);
    if (status != GTY_OK) return status;
    if (!SetEvent(termio->input_event) || !gty_termio_cancel_io(termio->writer_thread) ||
        !gty_termio_cancel_io(termio->reader_thread)) return GTY_DEPENDENCY_ERROR;
    wait_result = WaitForSingleObject(termio->writer_thread, INFINITE);
    if (wait_result != WAIT_OBJECT_0) return GTY_DEPENDENCY_ERROR;
    status = gty_pty_close_input(termio->pty);
    if (status != GTY_OK) return status;
    wait_result = WaitForSingleObject(termio->reader_thread, INFINITE);
    if (wait_result != WAIT_OBJECT_0) return GTY_DEPENDENCY_ERROR;
    gty_termio_release_handle(termio->reader_thread);
    gty_termio_release_handle(termio->writer_thread);
    termio->reader_thread = termio->writer_thread = NULL;
    InterlockedExchange(&termio->lifecycle, GTY_TERMIO_STOPPED);
    return GTY_OK;
}

void gty_termio_destroy(gty_termio *termio) {
    if (termio == NULL) return;
    /* A failed join cannot authorize freeing storage still borrowed by IO. */
    if (gty_termio_stop(termio) != GTY_OK) abort();
    gty_termio_clipboard_discard(termio);
    gty_termio_notification_discard(termio);
    gty_pty_destroy(termio->pty);
    gty_terminal_destroy(&termio->terminal);
    gty_preedit_destroy(termio->preedit);
    gty_termio_release_handle(termio->damage_event);
    gty_termio_release_handle(termio->input_event);
    vec_alloc_destroy(termio->ring_controls);
    DeleteCriticalSection(&termio->write_lock);
    DeleteCriticalSection(&termio->terminal_lock);
    vec_alloc_destroy(termio->title);
    stl_allocator allocator = termio->allocator;
    allocator.deallocate(allocator.context, termio, sizeof(*termio));
}
