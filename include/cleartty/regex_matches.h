#ifndef CLEARTTY_REGEX_MATCHES_H
#define CLEARTTY_REGEX_MATCHES_H
#include <cleartty/screen.h>
#include <cleartty/allocation.h>

enum { CLEARTTY_REGEX_MAX_CAPTURES = 8, CLEARTTY_REGEX_MAX_MATCHES = 256,
       CLEARTTY_REGEX_MAX_WORK = 8 * 1024 * 1024 };
typedef struct cleartty_regex_capture {
    cleartty_text_point first, last; /* Inclusive whole owners; last.col includes wide tail. */
    bool matched; /* Empty/unmatched groups have no cell range. */
} cleartty_regex_capture;
typedef struct cleartty_regex_match {
    size_t capture_count; /* Explicit groups; capture[0] is the whole match. */
    cleartty_regex_capture captures[CLEARTTY_REGEX_MAX_CAPTURES+1];
} cleartty_regex_match;
typedef struct cleartty_regex_scan {
    size_t matches, work_used;
} cleartty_regex_scan;
typedef cleartty_status (*cleartty_regex_visitor)(void *context, const cleartty_regex_match *match);

/* Synchronous POSIX ERE admission, <=256 Unicode scalars/4096 expansion as find.
 * Captures0..8; no backrefs/approximation/contextual word extensions. Compiles
 * and frees TRE before return, retaining no pattern/engine owner. NULL/empty =>
 * INVALID_ARGUMENT, syntax/Unicode=>INVALID_DATA, bounds=>CAPACITY_EXCEEDED,
 * required allocator owns all temporary engine work; its context/code survive
 * this synchronous call. Exact admission CAP/OUT_OF_MEMORY propagates. Output
 * capture count publishes only on OK. No default allocator.
 * Example: pattern_validate(allocator,pattern,n,&groups) during INI admission. */
cleartty_status cleartty_regex_pattern_validate(stl_allocator allocator,const uint32_t *pattern, size_t length, size_t *out_captures);

/* Exclusive stable Screen/lock for the entire call and callbacks. A visitor may
 * synchronously read/copy from that Screen but must not mutate/destroy/reenter
 * this scan, retain match pointers or change borrowed inputs. No Screen/cursor/
 * damage mutation. Pattern and context borrow only through return. TRE engine work
 * uses the Screen allocator through compile/match/free before return; exact
 * allocation refusal propagates. No retained text/cache or new worker.
 * Scope is inclusive chronological rows; alternate domain excludes primary
 * history. Whole soft-linked lines intersecting scope are scanned, emitting only
 * whole matches intersecting the original scope. Hard lines never join. Captures
 * project onto whole grapheme owners. Empty whole matches do not emit; progress
 * skips an entire owner and subsequent matches cannot overlap expanded owners.
 * max_matches0..256 (0 admits only no-match); max_work1..8388608 charges row reads
 * and all engine/replay unit requests. Exceeding either fails, never truncates.
 * Bad pointer/scope/limit=>INVALID_ARGUMENT, broken Screen=>INVALID_STATE,
 * malformed visited data=>INVALID_DATA, visitor/engine errors propagate.
 * out publishes only on OK; prior visitor calls are NOT rolled back on failure.
 * A collector discards its partial candidate on failure. Coordinates expire on
 * mutation; a retained hint owner must copy text and revalidate row versions.
 * Example: matches(&s,p,n,top,bottom,64,65536,collect,&candidate,&scan). */
cleartty_status cleartty_screen_regex_matches(const cleartty_screen *screen, const uint32_t *pattern, size_t length,
    uint32_t first_row, uint32_t last_row, size_t max_matches, size_t max_work,
    cleartty_regex_visitor visitor, void *context, cleartty_regex_scan *out);
#endif
