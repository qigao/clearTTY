#ifndef CLEARTTY_SESSION_H
#define CLEARTTY_SESSION_H
#include <cleartty/session_options.h>
#include <cleartty/count_budget.h>
#include <cleartty/session_registry.h>
#include <cleartty/session_selection.h>
#include <cleartty/session_links.h>
#include <cleartty/session_ime.h>
#include <cleartty/clipboard.h>
#include <cleartty/transcript.h>
#include <cleartty/owned_bytes.h>
#include <cmeta/interface.h>
#include <core/tstr.h>

typedef struct cleartty_termio cleartty_termio;
typedef struct cleartty_session cleartty_session;

/* Synchronous title-copy carrier, never retained. data/capacity are inputs;
 * length/generation publish on OK or CAPACITY_EXCEEDED. The backend preserves
 * data on capacity/error, writes a NUL on success, and fills both scalar outputs
 * on either admitted result. It never owns the caller's buffer. */
typedef struct cleartty_session_title_buffer {
    char *data;
    size_t capacity, length;
    uint64_t generation;
} cleartty_session_title_buffer;

#define CLEARTTY_SESSION_BACKEND_METHODS(X, I) \
    X(I, R1, cleartty_status, runtime_threads, uint64_t *, out_count) \
    X(I, R3, cleartty_status, create, stl_allocator, allocator, const cleartty_session_options *, options, cleartty_termio **, out) \
    X(I, V1, void, close, cleartty_termio *, io) \
    X(I, R2, cleartty_status, poll_exit, cleartty_termio *, io, uint32_t *, out_code) \
    X(I, R2, cleartty_status, input_modes, cleartty_termio *, io, cleartty_vt_input_modes *, out) \
    X(I, R2, cleartty_status, scroll_view, cleartty_termio *, io, int64_t, rows) \
    X(I, R2, cleartty_status, enqueue_input, cleartty_termio *, io, vstr, bytes) \
    X(I, R2, cleartty_status, enqueue_paste, cleartty_termio *, io, vstr, bytes) \
    X(I, R2, cleartty_status, copy_title, cleartty_termio *, io, cleartty_session_title_buffer *, buffer) \
    X(I, R2, cleartty_status, history_info, cleartty_termio *, io, cleartty_history_info *, out) \
    X(I, R3, cleartty_status, dimensions, cleartty_termio *, io, uint32_t *, out_rows, uint32_t *, out_cols) \
    X(I, R4, cleartty_status, copy_transcript, cleartty_termio *, io, stl_allocator, allocator, size_t, maximum, cleartty_owned_bytes *, out) \
    X(I, R1, cleartty_status, selection, cleartty_session_selection_backend *, out) \
    X(I, R1, cleartty_status, links, cleartty_session_links_backend *, out) \
    X(I, R1, cleartty_status, ime, cleartty_session_ime_backend *, out) \
    X(I, R2, cleartty_status, service_clipboard, cleartty_termio *, io, const cleartty_clipboard_port *, port) \
    X(I, R2, cleartty_status, directory, cleartty_termio *, io, cleartty_shell_directory *, out) \
    X(I, R2, cleartty_status, progress, cleartty_termio *, io, cleartty_progress *, out) \
    X(I, R2, cleartty_status, notification, cleartty_termio *, io, cleartty_notification *, out)
CMETA_INTERFACE(cleartty_session_backend, CLEARTTY_SESSION_BACKEND_METHODS);

/* Single exclusive GUI lifecycle owner. Backend self/vtable MUST survive until
 * destroy, including after a Session moves between windows. All backend methods
 * admit before create, including selection/links/IME facets lent by required
 * getters. Getter error propagates; successful invalid facet is INVALID_DATA.
 * Each facet's self/vtable is owned by this same provider and survives through
 * destroy; it is borrowed, never independently destroyed. No child starts until
 * all facet methods admit. Every non-NULL create output transfers even on error;
 * Control closes it once on failure. close is synchronous/no-fail and joins all
 * backend activity. The provider context is borrowed and never destroyed here.
 * The explicit allocator is copied into Session metadata and passed by value
 * to backend create. Its context/code survive destroy, including backend close/
 * joins. Providers use it for their admitted storage, never substitute another
 * allocator; caller-shared contexts must support all backend/controller threads.
 * Options/views borrow only through create; backend copies retained data and
 * validates platform strings/archive content before starting a child. Scalar
 * options admission is shared with the native launch entry. No retained options.
 * Requires a nonempty unique reservation and the registry attached to its SAME
 * Session budget. Registry/budget survive destroy. Invalid input/facet or allocation
 * failure before owner construction preserves its units. After construction
 * begins one unit transfers, even on backend failure; cleanup releases it only
 * after synchronous close. Unused group units remain with the caller.
 * out initially NULL. Success publishes a unique owner; failure preserves out
 * and the original backend status. Success without IO is INVALID_DATA.
 * Registry metadata admits before child construction. A pending/closing owner
 * cannot be looked up. Publication happens only after complete construction.
 * Backend runtime_threads is a required immutable demand query; zero explicitly
 * means no backend worker. All reported workers must fit worker_reservation
 * before allocation/child creation; never pass the Session budget as workers.
 * Their unique lease releases only after backend close/join. Both budgets survive
 * destroy. Example: create(allocator,index,&group,&workers,backend,&options,&owner); end all
 * borrows at worker ACK/stop, then destroy(owner). No implicit retain/retry. */
cleartty_status cleartty_session_create(stl_allocator allocator, cleartty_session_registry *registry, cleartty_count_reservation *reservation,
    cleartty_count_reservation *worker_reservation,
    cleartty_session_backend backend, const cleartty_session_options *options, cleartty_session **out);
/* Copies process-scoped identity; NULL gives an empty token. Stable through
 * window/tab transfer, never persisted or reused. Token borrows its registry;
 * lookup rejects after Session destroy while that registry remains alive. */
cleartty_session_token cleartty_session_identity(const cleartty_session *session);
/* NULL denotes an empty slot and returns NULL. Otherwise the borrowed IO is
 * stable until destroy; using it never grants native destruction authority. */
cleartty_termio *cleartty_session_io(const cleartty_session *session);
/* Immutable exact directory supplied to create, owned in Session's original
 * allocator block. The host resolves platform-relative/parent directory policy
 * before create if it needs an absolute startup snapshot. GUI/lifecycle owner;
 * no IO/allocation/lock or retained provider. The returned vstr borrows through
 * Session destroy, including normal child exit and synchronous backend close.
 * NULL pointers => INVALID_ARGUMENT, output unchanged. No OSC7/config mutation
 * changes it. Example: launch_directory(session,&path); copy before destroying. */
cleartty_status cleartty_session_launch_directory(const cleartty_session *session, vstr *out);
/* Sole GUI caller; OK publishes code, timeout/error preserves out_code.
 * Backend may still permit transcript capture after normal process exit. */
cleartty_status cleartty_session_poll_exit(cleartty_session *session, uint32_t *out_code);
/* GUI/lifecycle owner, at most one pending OSC52 operation. Port is a synchronous
 * borrow owned by the current window, never retained across detach. No input
 * action dispatch, paste framing or viewport change. Same lifecycle/error and
 * bounded-queue contract as termio_service_clipboard; no retry on native error. */
cleartty_status cleartty_session_service_clipboard(cleartty_session *session, const cleartty_clipboard_port *port);
/* All following operations are synchronous sole-GUI-producer borrows. Session
 * and its original backend survive the call. No callback retains request views.
 * Native terminal state remains authoritative; no cached mode/title/history.
 * Invalid pointers/views reject before callbacks. All errors propagate.
 * Input is already encoded bytes (including control/protocol bytes), not a new
 * UTF-8 parser. Backend copies complete admitted packets into its bounded queue;
 * capacity rejection accepts nothing. A wake error may follow a queue commit.
 * Never retry such a result as an uncommitted input. */
cleartty_status cleartty_session_enqueue_input(cleartty_session *session, vstr bytes);
/* Same copied-input protocol; backend snapshots bracketed mode and admits
 * framing+payload atomically. Text/newlines are already converted by the caller.
 * This method preserves viewport/capture; GUI paste scrolls/refreshes first. */
cleartty_status cleartty_session_enqueue_paste(cleartty_session *session, vstr bytes);
/* Return to live before input admission, including on a later full queue.
 * Scroll failure prevents enqueue. Example: send_text(session,key_sequence). */
cleartty_status cleartty_session_send_text(cleartty_session *session, vstr bytes);
/* Copies modes; success publishes output, error preserves it. */
cleartty_status cleartty_session_input_modes(cleartty_session *session, cleartty_vt_input_modes *out);
/* Send CSI I/O only when negotiated focus_events is enabled; preserves viewport.
 * Query failure prevents enqueue, disabled mode succeeds without a packet. */
cleartty_status cleartty_session_focus(cleartty_session *session, bool focused);
/* Older is positive, newer negative, INT64_MIN is live; terminal clamps to its
 * retained rows. A wake failure may follow a committed viewport change. */
cleartty_status cleartty_session_scroll_view(cleartty_session *session, int64_t rows);
/* Locked backend copy, without retaining storage. OK publishes bytes/NUL and
 * length/generation. CAPACITY_EXCEEDED publishes required length/generation only.
 * Requires a non-NULL destination even for capacity0; other errors preserve
 * scalar outputs. Session itself performs no allocation or title caching. */
cleartty_status cleartty_session_copy_title(cleartty_session *session, char *destination, size_t capacity,
    size_t *out_length, uint64_t *out_generation);
/* Copied snapshots publish only on success; no views escape the backend lock. */
cleartty_status cleartty_session_history_info(cleartty_session *session, cleartty_history_info *out);
/* Copy current OSC7 metadata through the required native backend. GUI owner,
 * synchronous, no retained views/allocation. Empty report is a successful value.
 * Invalid pointers => INVALID_ARGUMENT; invalid provider value => INVALID_DATA;
 * native errors propagate. Output unchanged on failure. Never performs IO/DNS
 * or infers locality. Example: directory(session,&value); inspect path_length. */
cleartty_status cleartty_session_directory(cleartty_session *session, cleartty_shell_directory *out);
/* GUI owner; copies current originating Session OSC9;4 metadata under the
 * backend's terminal lock. No HWND/config/event ownership, queue or allocation.
 * Survives tab/window transfers; never persisted. Missing/invalid argument =>
 * INVALID_ARGUMENT; malformed backend value => INVALID_DATA. Backend errors
 * propagate. All errors preserve out. Example: progress(session,&snapshot). */
cleartty_status cleartty_session_progress(cleartty_session *session, cleartty_progress *out);
/* Sole GUI consumer; consumes one copied bounded notice from this Session,
 * independent of its current window/tab/pane. TIMEOUT is empty. Errors and
 * malformed provider output preserve out; successful take is never retried.
 * Same owner/provider lifetime as other Session calls; no callbacks retained. */
cleartty_status cleartty_session_notification(cleartty_session *session,cleartty_notification *out);
cleartty_status cleartty_session_dimensions(cleartty_session *session, uint32_t *out_rows, uint32_t *out_cols);
/* Required copied destination allocator and entirely empty output. Its context/
 * code survive owned_bytes_destroy. maximum<=global transcript byte bound.
 * Every backend output transfers, even on error; each owner must be fully
 * initialized/destructible. Partial
 * results close once without changing the failure or publishing out. Success
 * without an owner/with foreign allocator is INVALID_DATA; oversized output is
 * CAPACITY_EXCEEDED. Selected allocation refusal propagates without substitution.
 * Backend validates/counts/copies under its terminal lock before allocation.
 * Normal process exit may still permit capture. No selection/damage mutation.
 * Example: copy_transcript(allocator,session,limit,&text); use text.bytes;
 * owned_bytes_destroy(&text). */
cleartty_status cleartty_session_copy_transcript(stl_allocator allocator,cleartty_session *session,size_t maximum,cleartty_owned_bytes *out);
/* NULL accepts an empty owner. End render/input borrows before this call;
 * lookup is unpublished before backend close; synchronous close precedes removing
 * registration, releasing its budget unit and freeing the Session. Registry and
 * budget must still be alive. No live copies. */
void cleartty_session_destroy(cleartty_session *session);
#endif
