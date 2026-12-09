#ifndef CLEARTTY_SESSION_IME_H
#define CLEARTTY_SESSION_IME_H
#include <cleartty/preedit.h>
#include <cmeta/interface.h>

typedef struct cleartty_termio cleartty_termio;
typedef struct cleartty_session cleartty_session;
typedef struct cleartty_session_preedit_request {
    vstr text;
    const uint8_t *attributes;
    size_t units, caret;
} cleartty_session_preedit_request;
#define CLEARTTY_SESSION_IME_METHODS(X, I) \
    X(I, R2, cleartty_status, preedit, cleartty_termio *, io, const cleartty_session_preedit_request *, request) \
    X(I, R3, cleartty_status, cursor, cleartty_termio *, io, uint32_t *, out_row, uint32_t *, out_col)
CMETA_INTERFACE(cleartty_session_ime_backend, CLEARTTY_SESSION_IME_METHODS);
/* Required borrowed facet; original provider owns self/vtable through Session
 * destruction. One GUI caller; requests/text/attributes borrow only through call,
 * backend copies into its bounded preedit workspaces before returning. */
/* Pointer/byte/unit/caret admission precedes callbacks. Native preedit validates
 * Unicode/attributes and publishes transactionally; wake failure can FOLLOW
 * commit and propagates unchanged, with no retry. Empty/NULL attributes,0,0
 * clears. A result must clear preedit before the caller's existing action-chain
 * dispatch; this API never enqueues input or changes global IME settings. */
cleartty_status cleartty_session_preedit(cleartty_session *session, vstr text, const uint8_t *attributes, size_t units, size_t caret);
/* Locked current preedit/live-cursor layout, copied with no allocation; publishes
 * both outputs only on OK. No native caret/candidate-window manipulation. */
cleartty_status cleartty_session_ime_cursor(cleartty_session *session, uint32_t *out_row, uint32_t *out_col);
#endif
