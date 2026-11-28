#ifndef CLEARTTY_REGEX_SNAPSHOT_H
#define CLEARTTY_REGEX_SNAPSHOT_H
#include <cleartty/regex_matches.h>
#include <cstl/allocator.h>
#include <core/vstr.h>

enum { GTY_REGEX_SNAPSHOT_MAX_TEXT = 1024 * 1024,
       GTY_REGEX_SNAPSHOT_MAX_STORAGE = 64 * 1024 * 1024 };
typedef struct gty_regex_snapshot_limits {
    size_t matches, work, text_bytes, storage_bytes;
} gty_regex_snapshot_limits;
typedef struct gty_regex_target {
    gty_regex_match match; /* Coordinates at capture time. */
    vstr text[GTY_REGEX_MAX_CAPTURES+1]; /* Empty for nonparticipating groups. */
} gty_regex_target;
typedef struct gty_regex_snapshot gty_regex_snapshot;
typedef struct gty_regex_target_state {
    bool current;
    gty_regex_match match; /* Remapped only when current; otherwise zero. */
} gty_regex_target_state;

/* Exclusive stable Screen/lock for the call. Same pattern/scope semantics as
 * regex_matches. limits: matches0..256, work1..GTY_REGEX_MAX_WORK, text_bytes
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
gty_status gty_screen_regex_snapshot(stl_allocator allocator, const gty_screen *screen,
    const uint32_t *pattern, size_t length, uint32_t first_row, uint32_t last_row,
    gty_regex_snapshot_limits limits, gty_regex_snapshot **out);
size_t gty_regex_snapshot_count(const gty_regex_snapshot *snapshot); /* NULL=>0. */
/* Borrow immutable target/text through snapshot destruction. Does not borrow
 * Screen or pattern; text remains usable after their destruction. Bad pointer/
 * index=>INVALID_ARGUMENT, output unchanged. */
gty_status gty_regex_snapshot_at(const gty_regex_snapshot *snapshot, size_t index,
    const gty_regex_target **out);
/* Synchronous stable access to the SAME Screen lifetime/row-token namespace.
 * Do not call after resize/copy/replacement; caller must close the list before
 * those transitions. Snapshot text itself may outlive Screen. Tracks unchanged whole
 * logical-line versions through scroll/history movement. Requires hard preceding
 * boundary and unchanged end context; overwrite/eviction/bank change=>OK/stale.
 * No rescan, substitute, allocation or mutation. Errors preserve out; success
 * publishes current+remapped match or stale+zero match. Caller rechecks under
 * the terminal lock before copying an independent action owner. Example:
 * current(s,list,i,&state); if(state.current) use state.match and target.text. */
gty_status gty_screen_regex_snapshot_current(const gty_screen *screen,
    const gty_regex_snapshot *snapshot, size_t index, gty_regex_target_state *out);
void gty_regex_snapshot_destroy(gty_regex_snapshot *snapshot); /* NULL allowed. */
#endif
