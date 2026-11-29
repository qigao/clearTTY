#ifndef CLEARTTY_TERMIO_H
#define CLEARTTY_TERMIO_H
#include <cleartty/owned_bytes.h>

#include <cleartty/render_state.h>
#include <cleartty/terminal.h>
#include <cleartty/status.h>
#include <cleartty/hyperlink.h>
#include <cleartty/preedit.h>
#include <cleartty/transcript.h>
#include <cleartty/session_options.h>
#include <cleartty/clipboard.h>
#include <cleartty/browse.h>
#include <cleartty/regex_transport.h>
#include <stddef.h>
#include <stdint.h>
#include <core/vstr.h>
#include <core/tstr.h>

typedef struct gty_termio gty_termio;
/* End mode2026 under the terminal lock and wake damage if released. Synchronous
 * controller/render-owner action; no retained borrow or allocation. NULL =>
 * INVALID_ARGUMENT; setter/event errors propagate. Does not stop parser/input.
 * The initialized IO outlives the call. Example: end_synchronized_output(io)
 * before replacing its presentation cache. */
gty_status gty_termio_end_synchronized_output(gty_termio *termio);
/* Serialized presentation-owner action. RUNNING IO; parser errors propagate,
 * normal EOF still permits recoloring retained text. Copies a validated opaque
 * baseline under terminal_lock using screen_rebase_colors; no allocation/views
 * escape. Invalid input leaves state intact. OS damage-wake failure can occur
 * after commit and returns DEPENDENCY_ERROR, never success/rollback/retry.
 * Lifecycle owner keeps IO alive and excludes independent resize/destruction.
 * Example: rebase_colors(io,&theme.colors) on the render worker before a frame. */
gty_status gty_termio_rebase_colors(gty_termio *termio, const gty_terminal_colors *colors);
/* Immutable native worker demand: Windows reader/parser plus writer; POSIX
 * one worker owns native reads, writes, parser and control requests. Session
 * reserves the actual platform demand before launch, releases it after join. */
#if defined(_WIN32)
enum { GTY_TERMIO_RUNTIME_THREADS = 2 };
#else
enum { GTY_TERMIO_RUNTIME_THREADS = 1 };
#endif

/*
 * Creates a terminal and starts its sole parser/ConPTY reader thread. The
 * command line is borrowed only during this call. The object owns all runtime
 * state until gty_termio_destroy.
 * Required allocator is copied for TermIO metadata/embedded buffers, terminal
 * Screen/grapheme storage, transcript scratch and preedit storage. Its context/
 * code survive reader/writer join AND destroy. Resize keeps old+candidate charged.
 * Native PTY metadata/launch scratch and aligned ring controls use it too.
 * Title/URI/staging strings, codec scratch and OS/vendor-private resources
 * remain separate. No allocator substitution or retry. Shared contexts must
 * synchronize across independent owners. Example:
 * create(gty_heap_allocator(),80,24,command,&io); destroy(io).
 */
gty_status gty_termio_create(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
                             gty_termio **out_termio);
/* Same lifecycle; history rows are bounded by gty_screen_init_with_history.
 * The original create uses GTY_HISTORY_DEFAULT_ROWS. 0 explicitly disables it. */
gty_status gty_termio_create_with_history(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
                                          uint32_t history_rows, gty_termio **out_termio);
/* Same constructor with explicit font-derived pixel metrics installed before
 * the parser thread starts. Zero/oversized metrics fail; no font is selected. */
gty_status gty_termio_create_with_metrics(stl_allocator allocator, uint16_t cols, uint16_t rows, vstr command_line,
    uint32_t history_rows, uint32_t cell_width, uint32_t cell_height, gty_termio **out_termio);
/* Canonical native managed launch. Explicit Windows command line or POSIX
 * executable/argv/envp as selected by session_options.h; native boundary
 * rejects the other representation. Options/views borrow only through return;
 * empty directory inherits parent, with no parent cwd mutation. The native
 * provider admits only implemented capabilities before child creation. POSIX
 * supports OSC52 through the managed controller port, bounded notification
 * delivery and opt-in Kitty negotiation. A host must supply the complete
 * normalized keyboard input contract before opting in on either platform.
 * Pixel metrics1..4096, cursor_style1..6, shared shape/budget
 * admission precedes output mutation. Admitted failures clear out and retire
 * partial owners. Restore the bounded plain transcript to primary history
 * before child creation, with capacity=max(history_rows,archival rows).
 * No VT replay, fallback or implicit shell. POSIX publishes only after its
 * single worker is created; Windows starts the reader and writer. */
gty_status gty_termio_launch(stl_allocator allocator, const gty_session_options *options, gty_termio **out_termio);
/* Owning plain-text archive of primary history/live plus active alternate text,
 * following screen_copy_transcript. Sole GUI/lifecycle owner, synchronous:
 * terminal lock covers count/allocation/copy; no terminal views escape.
 * Explicit max_bytes <= GTY_TRANSCRIPT_MAX_BYTES (64MiB); count is checked
 * before allocation. Zero permits only an empty archive. No clipping.
 * Required explicit destination allocator; output is entirely empty. Its
 * callbacks/context survive owned_bytes_destroy and must not reenter this
 * TermIO. One exact length+1 selected block; even empty text owns a NUL byte.
 * Selected refusal propagates without retry or another allocator. Nonempty
 * output => INVALID_STATE before capture; invalid allocator => INVALID_ARGUMENT.
 * Output changes only on success. Parser/IO failures propagate, normal CLOSED
 * still permits capture. Does not consume damage or alter selection/viewport.
 * Example: copy_transcript(allocator,io,GTY_TRANSCRIPT_MAX_BYTES,&text);
 * use text.bytes; owned_bytes_destroy(&text). */
gty_status gty_termio_copy_transcript(stl_allocator allocator,gty_termio *termio,size_t max_bytes,gty_owned_bytes *out_text);
/* Serialized update for DPI/font changes. Retains image pixels and placements. */
gty_status gty_termio_set_cell_metrics(gty_termio *termio, uint32_t width, uint32_t height);
/* Copies integer metadata under the terminal lock; retains no storage.
 * Alternate screen reports all zeros; primary history remains retained. */
gty_status gty_termio_history_info(gty_termio *termio, gty_history_info *out_info);
/* Sole GUI/lifecycle caller; copies OSC7 value under terminal_lock. No borrowed
 * text, allocation, DNS/filesystem access or damage mutation. Empty report is
 * successful, including in the alternate bank. Native failure propagates;
 * NULL pointers => INVALID_ARGUMENT; output unchanged on failure. */
gty_status gty_termio_directory(gty_termio *termio, gty_shell_directory *out);
/* GUI consumer, locked value copy of Session OSC9;4 state. Normal EOF retains
 * the last value; a reader error propagates. No allocation/OS call/borrowed
 * pointer. Invalid arguments or state/error preserve out. */
gty_status gty_termio_progress(gty_termio *termio, gty_progress *out);
/* Sole GUI consumer: copy and release one FIFO notification under the native
 * terminal owner (Windows lock or POSIX request/ACK).
 * TIMEOUT means empty; other reader errors propagate, normal EOF permits drain.
 * Errors preserve out. No callback, retained view or allocation. Shutdown joins
 * the producer before discarding pending records. Never retry a successful take. */
gty_status gty_termio_notification(gty_termio *termio,gty_notification *out);
/* GUI owner: older is positive, newer negative; clamped. View changes preserve
 * the retained logical selection and wake rendering. INT64_MIN is live bottom. */
gty_status gty_termio_scroll_view(gty_termio *termio, int64_t rows);
/* GUI owner: exact, case-sensitive UTF-8 search with at most 256 code points /
 * 1024 bytes; malformed/control text is rejected. Borrows query only during
 * this call and allocates nothing. restart starts at the current viewport edge
 * in the chosen direction; otherwise an active selection's first cell is the
 * exclusive origin. A hit atomically scrolls it into view and selects its whole
 * span, then wakes rendering. No hit leaves viewport/selection unchanged.
 * Output follows gty_screen_find and is unchanged on validation/search failure;
 * a wake failure can occur after committing a hit. Output retains hits only while
 * all selected rows remain unchanged in the same bank, including offscreen.
 * Resize or invalidated hits clear the next-search origin. */
/* While browsing, the browse cursor supplies the origin (inclusive restart,
 * exclusive repeat) and moves to a hit. A hit ends ongoing visual selection;
 * its retained search range still supports copy. No hit preserves both. */
gty_status gty_termio_find(gty_termio *termio, vstr query, bool backwards, bool restart,
                           gty_search_match *out_match);
/* Same commit/retention/restart contract as find, with UTF-8 regex text and
 * gty_screen_find_regex matching/errors. TRE allocates temporary engine storage;
 * all storage is released synchronously, with no retained terminal text.
 * Example: vstr_from_cstr("match-[0-9]+"), false, true starts at viewport top. */
gty_status gty_termio_find_regex(gty_termio *termio, vstr pattern, bool backwards, bool restart,
                                 gty_search_match *out_match);
/* GUI owner, RUNNING IO. Explicit OSC133 actions; same query/selection rules as
 * session_shell_action. Locks the Screen, commits viewport/selection, unlocks,
 * wakes once if changed. No hit is OK/false. Invalid args=>INVALID_ARGUMENT,
 * stopped=>INVALID_STATE, Screen failures propagate, wake=>DEPENDENCY_ERROR
 * after commit. out_changed publishes only on OK. No allocation or shell IO. */
gty_status gty_termio_shell_action(gty_termio *termio, bool output, bool backwards, bool *out_changed);
/* GUI/lifecycle owner, RUNNING IO. Locked Screen browse and existing selection
 * owner; browse.h defines request fields and transitions. No allocation, raw
 * shell write, OS clipboard access or retained borrow. Selection candidates and
 * all row versions admit before cursor commit. Output invalidation cancels only
 * selection; mode survives. NULL/bad shape=>INVALID_ARGUMENT, stopped/inactive/
 * corrupt state=>INVALID_STATE; Screen/capacity errors propagate. A wake failure
 * returns DEPENDENCY_ERROR after commit. All errors preserve *out. Example:
 * browse(io,&(gty_browse_request){.operation=GTY_BROWSE_ENTER},&state). */
gty_status gty_termio_browse(gty_termio *termio, const gty_browse_request *request, gty_browse_state *out);
/* GUI owner only: copies a bounded preedit update under terminal_lock, then
 * wakes rendering. See preedit_update for input/transactional error semantics;
 * wake failure may follow commit. Empty clears. No terminal/history mutation. */
gty_status gty_termio_preedit(gty_termio *termio, vstr text, const uint8_t *attributes,
    size_t units, size_t caret);
/* Locked live cursor with the current composition caret/whole-owner placement.
 * Empty composition or historical viewport uses the ordinary live cursor.
 * Invalid geometry leaves outputs intact; nothing is allocated or mutated. */
gty_status gty_termio_ime_cursor(gty_termio *termio, uint32_t *out_row, uint32_t *out_col);

/*
 * Input is a synchronous borrow. Calls from one producer are serialized by
 * contract; the lifecycle owner must quiesce that producer before stop. Its pipe
 * writes are serialized with terminal query replies; it still excludes queued
 * GUI input on the same session. Neither blocking write holds the terminal lock.
 */
gty_status gty_termio_write(gty_termio *termio, const uint8_t *bytes,
                            size_t length, size_t *out_written);
/*
 * Copies input into a fixed 64 KiB SPSC ring (65,535 usable bytes) for the writer. Exactly
 * one producer thread; a termio instance chooses this or synchronous write,
 * never both. Full input is rejected atomically with GTY_CAPACITY_EXCEEDED.
 */
gty_status gty_termio_enqueue_input(gty_termio *termio, const uint8_t *bytes,
                                    size_t length);
/* Same sole-GUI-producer/copy protocol as enqueue_input. Snapshots bracketed
 * paste mode under the terminal lock and publishes prefix + payload + suffix
 * as one ring claim. The 65,535-byte usable limit includes 12 framing bytes when enabled.
 * Full/oversized input rejects the whole paste; empty input publishes nothing.
 * Caller supplies already converted UTF-8/newlines; this does not convert text. */
gty_status gty_termio_enqueue_paste(gty_termio *termio, const uint8_t *bytes,
                                    size_t length);
/* Sole GUI/lifecycle owner: consume at most one OSC52 request. Port borrows
 * through return; no native callback under terminal_lock. Empty/denied input
 * succeeds without access. Native/queue failures propagate and latch; no retry.
 * Query replies use raw queued input (no paste framing/scroll); a previously
 * selected synchronous producer rejects before native clipboard access. EOF cancels
 * unserviced requests; stop joins producers before freeing all pending storage.
 * Queue:31 pending entries and64KiB selected storage including the active
 * controller borrow. POSIX takes/completes the record via its owner ACK;
 * only the serialized controller invokes the port, never the worker.
 * Example: service_clipboard(io,&window_clipboard_port) from the GUI poll. */
gty_status gty_termio_service_clipboard(gty_termio *termio, const gty_clipboard_port *port);
/* Locked mode snapshot, including coherent keyboard flags; no retained storage.
 * Invalid input/state leaves output unchanged; Screen cache errors propagate.
 * Navigation encoding may use this snapshot through its synchronous dispatch. */
gty_status gty_termio_input_modes(gty_termio *termio, gty_vt_input_modes *out_modes);
/* Locked UTF-8 OSC 0/2 title snapshot. Generation 0 means no accepted title;
 * later generations coalesce to the latest value. Native storage is preallocated
 * for GTY_VT_MAX_TITLE_BYTES; resize/soft reset/RIS retain it. No borrowed output.
 * Requires capacity > length for NUL. Length and generation are set even on
 * CAPACITY_EXCEEDED; destination stays intact. Invalid arguments change nothing. */
gty_status gty_termio_copy_title(gty_termio *termio, char *destination, size_t capacity,
                                 size_t *out_length, uint64_t *out_generation);
/* Locked viewport URI copy, follows gty_screen_copy_hyperlink buffer contract.
 * Generation addresses the source screen at this read, including viewport changes;
 * use it to cancel a pending click if the screen changes. No borrowed output. */
gty_status gty_termio_copy_hyperlink(gty_termio *termio, uint32_t row, uint32_t col,
                                     char *destination, size_t capacity,
                                     size_t *out_length, uint64_t *out_generation);
/* Locked capture with gty_screen_links_snapshot ownership/error contract. */
gty_status gty_termio_links_snapshot(gty_termio *termio, gty_link_snapshot **out);
/* Sole GUI/lifecycle owner, RUNNING IO. Both methods hold terminal_lock; no
 * request/input borrow escapes. Capture uses original allocator and current
 * viewport; a successful Screen replacement expires older namespace carriers.
 * Reader errors propagate; normal CLOSED still permits retained-text queries.
 * Invalid shape=>INVALID_ARGUMENT, nonempty capture=>INVALID_STATE; core and
 * selected allocation errors propagate, all outputs preserved on failure. */
gty_status gty_termio_regex_capture(gty_termio *termio, gty_regex_capture_request *request);
gty_status gty_termio_regex_current(gty_termio *termio, gty_regex_current_request *request);
/* Synchronous snapshot borrow from this same, still-live TermIO lifetime.
 * Checks generation before coordinates under one
 * lock, then the exact target. A changed screen yields OK/current=false; errors
 * preserve output. Does not open, mutate the terminal or consume damage. */
gty_status gty_termio_link_current(gty_termio *termio, const gty_link_snapshot *snapshot,
    size_t index, bool *out_current);

/* Waits for parser damage or a terminal I/O fault. UINT32_MAX means forever. */
gty_status gty_termio_wait_damage(gty_termio *termio, uint32_t timeout_ms);
/* One render consumer, borrowed live sources throughout wait; no other damage
 * waiter/consumer. Wait-any for 1..64 unique sources, no polling. UINT32_MAX
 * means forever. Invalid sources/count return INVALID_ARGUMENT; timeout and
 * OS failure follow wait_damage. Wake any source to interrupt a control wait. */
gty_status gty_termio_wait_any_damage(gty_termio *const *sources, size_t count, uint32_t timeout_ms);
/* Wakes the sole damage consumer without mutating terminal state. */
gty_status gty_termio_wake(gty_termio *termio);
gty_status gty_termio_dimensions(gty_termio *termio, uint32_t *out_rows,
                                 uint32_t *out_cols);
/* Locked, non-destructive reads; never consume renderer damage. Text follows
 * gty_screen_copy_text, including the current history viewport. Cursor always
 * reports live coordinates, clamped to a cell at pending wrap. */
gty_status gty_termio_copy_text(gty_termio *termio, char *destination,
                                size_t capacity, size_t *out_length);
/* GUI/lifecycle-owner selection operations. Coordinates are viewport cells.
 * Begin clears the prior selection. Update requires a live drag; finish ends
 * it, keeping its selected text. A click without movement leaves no selection.
 * Output content changes cancel active drags. Completed selections follow unchanged
 * logical history/live rows even offscreen in the same bank. Edits to any
 * selected row, removal/eviction or resize cancel selection. Highlight
 * is projected only into render snapshots; terminal cell styles stay intact. */
gty_status gty_termio_selection_begin(gty_termio *termio, uint32_t row, uint32_t col);
/* Same GUI/lifecycle-owner protocol as begin; WORD/LINE immediately select the
 * hit unit and subsequent updates extend by whole units. CHARACTER preserves
 * click-without-motion behavior. Unit policy follows gty_selection_set_unit.
 * RECTANGLE, like CHARACTER, activates after motion. Invalid coordinates/unit
 * leave the existing selection/drag untouched. */
gty_status gty_termio_selection_begin_unit(gty_termio *termio, uint32_t row, uint32_t col,
                                          gty_selection_unit unit);
gty_status gty_termio_selection_update(gty_termio *termio, uint32_t row, uint32_t col,
                                       bool finish);
/* Atomic GUI drag tick: scroll (positive=older, bounded by history), then extend
 * to a viewport cell. Valid coordinates and out_dragging are required. A drag
 * cancelled by parser output returns OK with false, allowing capture release;
 * operation errors propagate. Finish retains the full logical selection.
 * No allocation. Example: (1,0,col,false,&dragging) extends into older history.
 * Errors leave out_dragging unchanged; an OS wake error may follow a commit. */
gty_status gty_termio_selection_drag(gty_termio *termio, int64_t scroll_rows,
    uint32_t row, uint32_t col, bool finish, bool *out_dragging);
/* Capture/focus loss ends a drag at its last extent, preserving the selection. */
gty_status gty_termio_selection_end(gty_termio *termio);
gty_status gty_termio_selection_clear(gty_termio *termio, bool *out_cleared);
/* Returns the clipped viewport projection, inactive when entirely offscreen.
 * Copy still uses the full retained logical selection in that case. */
gty_status gty_termio_selection_get(gty_termio *termio, gty_selection *out_selection);
/* One locked decision: export the selected range, or the whole viewport if
 * none is active, using copy_logical_lines. Joins soft continuations; hard breaks
 * and rectangles retain CRLF rows. Same capacity contract as copy_text. */
gty_status gty_termio_copy_for_clipboard(gty_termio *termio, char *destination,
                                        size_t capacity, size_t *out_length);
gty_status gty_termio_cursor(gty_termio *termio, uint32_t *out_row,
                             uint32_t *out_col);
/*
 * Lifecycle-owner resize; stop the render consumer first. Preserves the
 * primary text/history with width-change soft-wrap reflow; alternate remains a
 * clipped grid. Height-only changes preserve whole primary rows via history.
 * Maps visible/saved primary cursors, clamps hidden/alternate cursors, returns to live bottom
 * and marks all rows dirty. Selection expires. See screen_copy_reflowed limits.
 * Identical dimensions are a no-op: no allocation/native request, selection or
 * pending-wrap change, synchronized-output release, namespace change or wake.
 * Preparation failure leaves the previous screen and native dimensions intact.
 * The complete new Screen publishes before notifying ConPTY, with no terminal
 * lock held during the native call. Subsequent bytes, including any old output
 * already buffered by ConPTY, use that published grid; no exact native output
 * frame boundary or replay is promised. A native/wake failure after publication
 * latches the first error and leaves the new grid committed. The caller must
 * retire the failed session; there is no geometry rollback or retry. Existing
 * reader errors reject before preparation; normal EOF permits retained text.
 */
gty_status gty_termio_resize(gty_termio *termio, uint16_t cols, uint16_t rows);

/* Copies terminal rows (full on first snapshot sync, then dirty rows) while
 * holding the terminal state lock. */
gty_status gty_termio_sync_render_state(gty_termio *termio,
                                        gty_render_state *render_state,
                                        size_t *out_rows_copied);

/* Returns the first reader/parser failure, or GTY_OK if none occurred. */
gty_status gty_termio_last_status(gty_termio *termio);
/* Lifecycle owner polls root-process exit without waiting for child termination.
 * POSIX serializes the non-consuming observation through the worker ACK (or
 * the transferred owner after join); it does not reap or close the PTY.
 * Worker completion, EOF, root exit and retirement are distinct. TIMEOUT
 * leaves out_exit_code unchanged. A parser error does not erase exit status. */
gty_status gty_termio_poll_exit(gty_termio *termio, uint32_t *out_exit_code);

/* Idempotent stop and destroy by the sole lifecycle owner. POSIX fences
 * admission, wakes and joins its worker, then retires the transferred PTY
 * owner; normal worker completion alone does not imply root exit. Stop
 * reports retirement status, not parser execution status. Failed wake/join/
 * retirement never permits freeing borrowed storage. Destroy terminates on
 * failed retirement. All renderer/notification descriptor borrows end first. */
gty_status gty_termio_stop(gty_termio *termio);
void gty_termio_destroy(gty_termio *termio);

#endif
