#ifndef CLEARTTY_REGEX_TRANSPORT_H
#define CLEARTTY_REGEX_TRANSPORT_H
#include <cleartty/regex_snapshot.h>

/* Sole GUI/lifecycle caller. Inputs borrow through the synchronous call;
 * capture uses the locked current viewport and original TermIO allocator.
 * snapshot initially NULL, namespace_id initially0. Both publish on OK only.
 * Every non-NULL backend snapshot transfers even on error and is destructible.
 * namespace_id is nonzero and belongs only to the original native IO lifetime. */
typedef struct cleartty_regex_capture_request {
    const uint32_t *pattern;
    size_t length;
    cleartty_regex_snapshot_limits limits;
    cleartty_regex_snapshot *snapshot;
    uint64_t namespace_id;
} cleartty_regex_capture_request;
/* snapshot is a synchronous immutable borrow from the SAME original IO.
 * A replaced Screen namespace is OK/stale before any row-token comparison.
 * state publishes on OK only. Neither native method retains this carrier. */
typedef struct cleartty_regex_current_request {
    const cleartty_regex_snapshot *snapshot;
    uint64_t namespace_id;
    size_t index;
    cleartty_regex_target_state state;
} cleartty_regex_current_request;
#endif
