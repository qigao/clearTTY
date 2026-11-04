#ifndef CLEARTTY_SESSION_IME_H
#define CLEARTTY_SESSION_IME_H
#include <cleartty/preedit.h>
#include <cmeta/interface.h>

typedef struct gty_termio gty_termio;
typedef struct gty_session gty_session;
typedef struct gty_session_preedit_request {
    vstr text;
    const uint8_t *attributes;
    size_t units, caret;
} gty_session_preedit_request;
#define GTY_SESSION_IME_METHODS(X, I) \
    X(I, R2, gty_status, preedit, gty_termio *, io, const gty_session_preedit_request *, request) \
    X(I, R3, gty_status, cursor, gty_termio *, io, uint32_t *, out_row, uint32_t *, out_col)
CMETA_INTERFACE(gty_session_ime_backend, GTY_SESSION_IME_METHODS);
/* Required borrowed facet; original provider owns self/vtable through Session
 * destruction. One GUI caller; requests/text/attributes borrow only through call,
 * backend copies into its bounded preedit workspaces before returning. */
/* Pointer/byte/unit/caret admission precedes callbacks. Native preedit validates
 * Unicode/attributes and publishes transactionally; wake failure can FOLLOW
 * commit and propagates unchanged, with no retry. Empty/NULL attributes,0,0
 * clears. A result must clear preedit before the caller's existing action-chain
 * dispatch; this API never enqueues input or changes global IME settings. */
gty_status gty_session_preedit(gty_session *session, vstr text, const uint8_t *attributes, size_t units, size_t caret);
/* Locked current preedit/live-cursor layout, copied with no allocation; publishes
 * both outputs only on OK. No native caret/candidate-window manipulation. */
gty_status gty_session_ime_cursor(gty_session *session, uint32_t *out_row, uint32_t *out_col);
#endif
