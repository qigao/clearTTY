#ifndef CLEARTTY_SESSION_LINKS_H
#define CLEARTTY_SESSION_LINKS_H
#include <cleartty/hyperlink.h>
#include <cleartty/regex_transport.h>
#include <cmeta/interface.h>

typedef struct cleartty_termio cleartty_termio;
typedef struct cleartty_session cleartty_session;
/* data/capacity/row/col are synchronous borrowed inputs; length/generation are
 * outputs on OK/CAPACITY_EXCEEDED only. Backend preserves data on error and
 * writes NUL on OK; no pointer/request is retained. */
typedef struct cleartty_session_link_buffer {
    char *data;
    size_t capacity, length;
    uint64_t generation;
    uint32_t row, col;
} cleartty_session_link_buffer;
#define CLEARTTY_SESSION_LINKS_METHODS(X, I) \
    X(I, R2, cleartty_status, copy, cleartty_termio *, io, cleartty_session_link_buffer *, buffer) \
    X(I, R2, cleartty_status, snapshot, cleartty_termio *, io, cleartty_link_snapshot **, out) \
    X(I, R4, cleartty_status, current, cleartty_termio *, io, const cleartty_link_snapshot *, snapshot, size_t, index, bool *, out) \
    X(I, R2, cleartty_status, regex_capture, cleartty_termio *, io, cleartty_regex_capture_request *, request) \
    X(I, R2, cleartty_status, regex_current, cleartty_termio *, io, cleartty_regex_current_request *, request)
CMETA_INTERFACE(cleartty_session_links_backend, CLEARTTY_SESSION_LINKS_METHODS);
/* Required facet borrowed from the ORIGINAL Session provider before create.
 * All methods admit and self/vtable survive Session destroy. No independent
 * retain/destruction. Every non-NULL snapshot output transfers even on error,
 * fully initialized/destructible under hyperlink.h's existing bounds. */
cleartty_status cleartty_session_copy_hyperlink(cleartty_session *session, uint32_t row, uint32_t col,
    char *destination, size_t capacity, size_t *out_length, uint64_t *out_generation);
/* Sole GUI caller. Pending is an allowed URI's exclusive owner; opening
 * entirely zero. Re-read generation/exact URI; current moves pending to opening,
 * stale leaves both unchanged (OK/no claim), other errors preserve owners.
 * Caller ends native capture BEFORE passing the independent opening to an opener
 * that may pump messages. No opening, retry, substitute or allocation here. */
cleartty_status cleartty_session_link_take(cleartty_session *session, uint32_t row, uint32_t col,
    uint64_t generation, cleartty_link_uri *pending, cleartty_link_uri *opening);
/* Exclusive window-owned list, initially zero. Snapshot fields are read-only;
 * source is a borrow, never destruction authority. Reset BEFORE Session/topology
 * retirement and while no callback borrows the list. No live copies. */
typedef struct cleartty_session_link_list {
    cleartty_link_snapshot *snapshot;
    cleartty_session *source;
} cleartty_session_link_list;
/* Requires an empty list; success owns a bounded snapshot, even if count0.
 * Failure frees partial backend output and preserves list/original status. */
cleartty_status cleartty_session_links_capture(cleartty_session *session, cleartty_session_link_list *out);
/* Required copied allocator, current==list.source, valid index and empty opening.
 * Backend checks generation and exact target under one terminal lock. Stale
 * returns OK/empty; current returns a copied allowed URI. Errors preserve output.
 * Selected allocation refusal propagates. That owner survives list/session
 * destruction; allocator context/code must survive URI destroy. Close UI first.
 * No OS opener is invoked here. */
cleartty_status cleartty_session_links_prepare_open(stl_allocator allocator, const cleartty_session_link_list *list,
    cleartty_session *current, size_t index, cleartty_link_uri *opening);
void cleartty_session_links_reset(cleartty_session_link_list *list);

/* Exclusive zero-initialized GUI owner. Original Session/provider must survive
 * capture/current/take; reset before Session retirement. No live copies. */
typedef struct cleartty_session_regex_list {
    cleartty_regex_snapshot *snapshot;
    cleartty_session *source;
    uint64_t namespace_id;
} cleartty_session_regex_list;
/* Independent snapshot owner for one selected target; no Session borrow. Close
 * transient UI before a native callback and release after the callback. Original
 * allocator context must survive reset. Fields are read-only after transfer. */
typedef struct cleartty_regex_opening {
    cleartty_regex_snapshot *snapshot;
    size_t index;
    cleartty_regex_match match;
} cleartty_regex_opening;
/* Same bounded pattern/limits as regex_snapshot; locked CURRENT viewport.
 * Requires empty list. Success publishes original source + namespace + snapshot;
 * errors destroy partial provider output and preserve list. Syntax/source/
 * resource errors propagate. NULL/bad shape=>INVALID_ARGUMENT; nonempty=>
 * INVALID_STATE; successful incomplete provider output=>INVALID_DATA.
 * Example: capture(session,p,n,limits,&list); at(list.snapshot,0,&target). */
cleartty_status cleartty_session_regex_capture(cleartty_session *session, const uint32_t *pattern,
    size_t length, cleartty_regex_snapshot_limits limits, cleartty_session_regex_list *out);
/* Requires current==list.source, valid index and empty opening. Revalidate under
 * original native terminal lock. OK/current moves list.snapshot into opening,
 * empties list, and copies remapped coordinates. OK/stale leaves both unchanged.
 * Errors preserve both owners. No allocation, text copy, native action or retry.
 * Example: take(&list,active,i,&opening); close_ui(); at(opening.snapshot,i,&v). */
cleartty_status cleartty_session_regex_take(cleartty_session_regex_list *list, cleartty_session *current,
    size_t index, cleartty_regex_opening *opening);
void cleartty_session_regex_reset(cleartty_session_regex_list *list); /* NULL allowed. */
void cleartty_regex_opening_reset(cleartty_regex_opening *opening); /* NULL allowed. */
#endif
