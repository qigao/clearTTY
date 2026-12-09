#ifndef CLEARTTY_REGEX_SNAPSHOT_H
#define CLEARTTY_REGEX_SNAPSHOT_H
#include <cleartty/regex_matches.h>
#include <cstl/allocator.h>
#include <core/vstr.h>

enum { CLEARTTY_REGEX_SNAPSHOT_MAX_TEXT = 1024 * 1024,
       CLEARTTY_REGEX_SNAPSHOT_MAX_STORAGE = 64 * 1024 * 1024 };
typedef struct cleartty_regex_snapshot_limits {
    size_t matches, work, text_bytes, storage_bytes;
} cleartty_regex_snapshot_limits;
typedef struct cleartty_regex_target {
    cleartty_regex_match match; /* Coordinates at capture time. */
    vstr text[CLEARTTY_REGEX_MAX_CAPTURES+1]; /* Empty for nonparticipating groups. */
} cleartty_regex_target;
typedef struct cleartty_regex_snapshot cleartty_regex_snapshot;
typedef struct cleartty_regex_target_state {
    bool current;
    cleartty_regex_match match; /* Remapped only when current; otherwise zero. */
} cleartty_regex_target_state;

/* Exclusive stable Screen/lock for the call. Same pattern/scope semantics as
 * regex_matches. limits: matches0..256, work1..CLEARTTY_REGEX_MAX_WORK, text_bytes
 * 0..1MiB (aggregate UTF8 bytes INCLUDING each participating capture's NUL),
 * storage_bytes1..64MiB (all selected requested bytes including metadata and
 * context row versions). Work charges regex stream operations; context metadata
 * work is separately bounded by Screen's retained-row geometry per match. No text-sized
 * temporary buffer. Exact selected allocations own metadata/payload; allocator
 * context must survive destroy. TRE's temporary engine retains its own allocator.
 * out initially NULL; success publishes an immutable independent owner, even if
 * no matches. Invalid arguments=>INVALID_ARGUMENT; budget/token exhaustion=>
 * CAPACITY_EXCEEDED; allocator/source/engine errors propagate. Failure destroys
 * all candidate storage and preserves out. No IO, worker or native action.
 * Example: snapshot(a,s,p,n,top,bottom,limits,&list); at(list,0,&target). */
cleartty_status cleartty_screen_regex_snapshot(stl_allocator allocator, const cleartty_screen *screen,
    const uint32_t *pattern, size_t length, uint32_t first_row, uint32_t last_row,
    cleartty_regex_snapshot_limits limits, cleartty_regex_snapshot **out);
size_t cleartty_regex_snapshot_count(const cleartty_regex_snapshot *snapshot); /* NULL=>0. */
/* Borrow immutable target/text through snapshot destruction. Does not borrow
 * Screen or pattern; text remains usable after their destruction. Bad pointer/
 * index=>INVALID_ARGUMENT, output unchanged. */
cleartty_status cleartty_regex_snapshot_at(const cleartty_regex_snapshot *snapshot, size_t index,
    const cleartty_regex_target **out);
/* Synchronous stable access to the SAME Screen lifetime/row-token namespace.
 * Do not call after resize/copy/replacement; caller must close the list before
 * those transitions. Snapshot text itself may outlive Screen. Tracks unchanged whole
 * logical-line versions through scroll/history movement. Requires hard preceding
 * boundary and unchanged end context; overwrite/eviction/bank change=>OK/stale.
 * No rescan, substitute, allocation or mutation. Errors preserve out; success
 * publishes current+remapped match or stale+zero match. Caller rechecks under
 * the terminal lock before copying an independent action owner. Example:
 * current(s,list,i,&state); if(state.current) use state.match and target.text. */
cleartty_status cleartty_screen_regex_snapshot_current(const cleartty_screen *screen,
    const cleartty_regex_snapshot *snapshot, size_t index, cleartty_regex_target_state *out);
void cleartty_regex_snapshot_destroy(cleartty_regex_snapshot *snapshot); /* NULL allowed. */
#endif
