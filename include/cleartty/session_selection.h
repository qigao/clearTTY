#ifndef CLEARTTY_SESSION_SELECTION_H
#define CLEARTTY_SESSION_SELECTION_H
#include <cleartty/screen.h>
#include <cleartty/browse.h>
#include <cmeta/interface.h>
#include <cleartty/owned_bytes.h>

typedef struct gty_termio gty_termio;
typedef struct gty_session gty_session;

typedef struct gty_session_drag_request {
    int64_t scroll_rows;
    uint32_t row, col;
    bool finish;
} gty_session_drag_request;
typedef struct gty_session_search_request {
    vstr text;
    bool regex, backwards, restart;
} gty_session_search_request;

#define GTY_SESSION_SELECTION_METHODS(X, I) \
    X(I, R4, gty_status, begin, gty_termio *, io, uint32_t, row, uint32_t, col, gty_selection_unit, unit) \
    X(I, R3, gty_status, drag, gty_termio *, io, const gty_session_drag_request *, request, bool *, out_dragging) \
    X(I, R1, gty_status, end, gty_termio *, io) \
    X(I, R2, gty_status, clear, gty_termio *, io, bool *, out_cleared) \
    X(I, R2, gty_status, get, gty_termio *, io, gty_selection *, out) \
    X(I, R3, gty_status, find, gty_termio *, io, const gty_session_search_request *, request, gty_search_match *, out) \
    X(I, R4, gty_status, copy, gty_termio *, io, char *, destination, size_t, capacity, size_t *, out_length) \
    X(I, R4, gty_status, shell, gty_termio *, io, bool, output, bool, backwards, bool *, out_changed) \
    X(I, R3, gty_status, browse, gty_termio *, io, const gty_browse_request *, request, gty_browse_state *, out)
CMETA_INTERFACE(gty_session_selection_backend, GTY_SESSION_SELECTION_METHODS);

/* Borrowed facet authorized by Session's original provider before create. Every
 * method must admit. Provider owns self/vtable through Session destroy; this
 * facet never closes IO or destroys/retains its provider. Requests/bytes borrow
 * synchronously only. Sole GUI caller; terminal owns validation, locks, logical
 * selection and search state. End all operation borrows before Session destroy. */

/* Begin at a viewport cell; CHARACTER/RECTANGLE activate on motion, WORD/LINE
 * immediately. Invalid unit rejects before callbacks; terminal validates cells
 * under its lock. A wake error may follow a committed change. */
gty_status gty_session_selection_begin_unit(gty_session *session, uint32_t row, uint32_t col, gty_selection_unit unit);
/* Atomic scroll (positive=older) then extension, optionally finishing. Output
 * changes only on OK. A parser-cancelled drag is OK/false; errors propagate even
 * if the native change committed. No retry or guessed rollback. */
gty_status gty_session_selection_drag(gty_session *session, const gty_session_drag_request *request, bool *out_dragging);
/* End at the last extent, preserving its logical selection after capture loss. */
gty_status gty_session_selection_end(gty_session *session);
/* Copies publish only on OK. Projection may be inactive when wholly offscreen,
 * while clipboard copy still exports the retained full logical selection. */
gty_status gty_session_selection_clear(gty_session *session, bool *out_cleared);
gty_status gty_session_selection_get(gty_session *session, gty_selection *out);
/* GUI owner, borrowed admitted facet. output=false jumps to a prompt row strictly
 * beyond the current viewport top in the requested direction, clamped to live
 * bottom. output=true selects previous/next explicitly marked command output,
 * continuing outside an existing selection or starting at the viewport edge.
 * No hit leaves viewport/selection unchanged. Publishes changed only on OK;
 * errors propagate, including wake failure after native commit. No shell
 * detection, query state, allocation or retry. Example: shell_action(s,true,
 * true,&changed); then copy_for_clipboard to export the selected output. */
gty_status gty_session_shell_action(gty_session *session, bool output, bool backwards, bool *out_changed);
/* GUI owner; original required facet, synchronous request/state copies. See
 * browse.h for operations. Invalid shape/pointers=>INVALID_ARGUMENT before
 * callback. Native active/geometry/token errors propagate; wake may fail after
 * commit. Publish out only on OK, never retry. No provider reacquisition, extra
 * selection/query owner or implicit shell input. Example: browse(s,&enter,&state).
 * This API alone does not intercept GUI keyboard/IME/text/paste input. */
gty_status gty_session_browse(gty_session *session, const gty_browse_request *request, gty_browse_state *out);
/* Selected range, otherwise viewport; joins soft continuations and preserves
 * hard/rectangle CRLF boundaries. Output is borrowed only through copy. Requires
 * out_length; capacity0/NULL counts. OK writes bytes/NUL and length; capacity
 * rejection writes required length only, other errors preserve it. No clipping,
 * retained view, damage consumption or OS clipboard access. */
gty_status gty_session_copy_for_clipboard(gty_session *session, char *destination, size_t capacity, size_t *out_length);

enum { GTY_SESSION_SEARCH_MAX_BYTES = GTY_SEARCH_MAX_CODEPOINTS * 4 };
/* Window-local Control owner, initially zero, never copied while owning query.
 * Holds no Session/terminal views. Reset only when no find callback borrows it. */
typedef struct gty_session_find_state {
    gty_owned_bytes query;
    bool regex;
} gty_session_find_state;
/* Caller owns a nonempty selected input owner distinct from state's prior query.
 * <=1024 UTF-8 bytes before callbacks; terminal validates its <=256 scalars and
 * requested regex syntax. Query/mode change restarts at the viewport edge;
 * unchanged query continues from the active selection. While browsing, the
 * current browse point is the origin instead (inclusive restart, exclusive
 * repeat), and a hit moves it while ending ongoing visual selection. No hit
 * preserves cursor/selection. Success (including no
 * hit) MOVES *query into state, zeros *query and publishes match. Errors
 * preserve both owners/state/match, even after a native wake failure following
 * a committed hit. No retry, extra allocation, UTF-8 parser or regex fallback.
 * Example: find_next(owner,&state,&converted,regex,backwards,&match); destroy any
 * remaining converted; reset state when changing active Session/closing window. */
gty_status gty_session_find_next(gty_session *session, gty_session_find_state *state,
    gty_owned_bytes *query, bool regex, bool backwards, gty_search_match *out);
void gty_session_find_reset(gty_session_find_state *state);
#endif
