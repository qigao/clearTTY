#ifndef CLEARTTY_HYPERLINK_H
#define CLEARTTY_HYPERLINK_H

#include <cleartty/screen.h>
#include <core/vstr.h>

enum { CLEARTTY_LINK_MAX_BYTES = 1024, CLEARTTY_LINK_MAX_PARAMS = 256,
       CLEARTTY_LINK_MAX_SLOTS = 4095, CLEARTTY_LINK_MAX_VISIBLE_TARGETS = 64 };

/* Exclusive immutable URI; fields are read-only except whole-owner moves that
 * clear the source. Context/code survive destroy, including native callbacks
 * after Session retirement. No live copies or separate free of uri.data. */
typedef struct cleartty_link_uri { vstr uri; stl_allocator allocator; } cleartty_link_uri;
/* Required allocator and entirely zero output. Copies1..1024 UTF-8 bytes plus
 * NUL in one exact allocation. Nonempty output => INVALID_STATE; invalid
 * arguments => INVALID_ARGUMENT; empty,
 * controls/invalid UTF-8 => INVALID_DATA; oversize => CAPACITY_EXCEEDED.
 * Selected OUT_OF_MEMORY/CAPACITY_EXCEEDED propagate; errors preserve output.
 * Retention does not authorize opening; uri_allowed still applies separately.
 * Example: copy(alloc,target,&pending); use pending.uri; destroy(&pending). */
cleartty_status cleartty_link_uri_copy(stl_allocator allocator, vstr uri, cleartty_link_uri *out);
void cleartty_link_uri_destroy(cleartty_link_uri *uri); /* NULL/empty allowed; clears owner. */

typedef struct cleartty_link_target { vstr uri; uint32_t row, col; } cleartty_link_target;
typedef struct cleartty_link_snapshot {
    uint64_t generation;
    size_t count;
    cleartty_link_target targets[CLEARTTY_LINK_MAX_VISIBLE_TARGETS];
} cleartty_link_snapshot;
/* Exclusive stable screen access. Captures byte-exact unique allowed targets in visible
 * reading order, with first visible whole-owner coordinates. Uses the existing
 * OSC/plain lookup including retained soft continuations outside the viewport.
 * Metadata and packed URI storage select the Screen allocator, whose context
 * must outlive the snapshot. URI views borrow that snapshot, never the Screen;
 * their bytes are immutable and must not be freed separately. Caller owns success
 * and treats all fields as read-only until destroy; no screen borrow.
 * Empty is a successful owned snapshot. Full returns CAPACITY_EXCEEDED, allocation
 * failure OUT_OF_MEMORY/CAPACITY_EXCEEDED; invalid screen/data propagates. Errors preserve *out;
 * success assigns a new allocation, without releasing any previous *out value.
 * Example: snapshot(s,&links); use targets[i].uri; snapshot_destroy(links). */
cleartty_status cleartty_screen_links_snapshot(const cleartty_screen *screen, cleartty_link_snapshot **out);
/* Independent producer: copy0..64 allowed URI views (each1..1024 bytes) and
 * coordinates, preserving first occurrences on duplicates. NULL targets is valid
 * only for count0. All inputs borrow through return; success owns independent
 * metadata/bytes through the mandatory copied allocator. Its context/code must
 * outlive destroy. Invalid arguments -> INVALID_ARGUMENT, disallowed/malformed
 * URI -> INVALID_DATA, input count/length or allocation refusal -> CAPACITY_EXCEEDED
 * or OUT_OF_MEMORY. Errors preserve *out; success assigns without releasing any
 * previous output. Construct only via this factory or Screen capture, not a
 * caller-allocated struct. Example: create(allocator,items,n,generation,&links). */
cleartty_status cleartty_link_snapshot_create(stl_allocator allocator,const cleartty_link_target *targets,
    size_t count,uint64_t generation,cleartty_link_snapshot **out);
void cleartty_link_snapshot_destroy(cleartty_link_snapshot *snapshot); /* NULL allowed. */

/* Exclusive access to initialized screen required. UTF-8 URI is copied;
 * empty closes the link. Controls/invalid UTF-8 return INVALID_DATA, oversized
 * input/full live table CAPACITY_EXCEEDED; allocator refusal preserves its
 * OUT_OF_MEMORY/CAPACITY_EXCEEDED. Metadata and exact immutable URI byte copies
 * select the Screen allocator, whose context must survive destroy. Errors leave
 * active link and table intact. When full, prepare new bytes before reclaiming
 * unreferenced slots; old+candidate overlap must fit, without retry/replacement.
 * Painted cells (including explicit spaces) retain links through edits/history/
 * bank switches; erase/insert/padding blanks do not. SGR does not close a link;
 * soft reset does, preserving painted cells. RIS releases all URL storage.
 * Example: set_hyperlink(s, vstr_from_cstr("https://example.org")); put(s,'x'). */
cleartty_status cleartty_screen_set_hyperlink(cleartty_screen *screen, vstr uri);
/* Copies the viewport cell's target (empty if absent), including wide halves.
 * Explicit OSC 8 takes priority, including non-openable schemes. Otherwise
 * detects a complete HTTP/HTTPS token across recorded soft continuations,
 * including offscreen retained rows, <=1024 UTF-8 bytes, obeying uri_allowed.
 * Hard boundaries and OSC spans stop plain matching; bare www is not recognized.
 * A full hard right edge without a delimiter is unresolved. Candidate walks
 * cover at most4096 whole cells; larger tokens are absent, never partial targets.
 * Whitespace/quotes/angle brackets delimit; prose punctuation and unmatched
 * enclosing brackets are excluded. Balanced URL parentheses/IPv6 remain intact.
 * This derived lookup does not allocate/mutate cells or hyperlink handles.
 * Requires stable initialized screen. No allocation/borrowed output.
 * capacity must exceed length for NUL; length is set on CAPACITY_EXCEEDED,
 * destination unchanged. Invalid arguments/data leave all outputs intact. */
cleartty_status cleartty_screen_copy_hyperlink(const cleartty_screen *screen, uint32_t row, uint32_t col,
                                     char *destination, size_t capacity, size_t *out_length);
/* Strict native-opening policy: HTTP/HTTPS with nonempty authority, no userinfo,
 * controls, literal ASCII whitespace, quotes, backslashes or malformed percent escapes.
 * Percent-encoded authority is rejected; path/query escapes remain encoded.
 * Other valid OSC URIs may be retained but cannot be opened. No mutation. */
bool cleartty_hyperlink_uri_allowed(vstr uri);
/* Synchronous URI borrow; callback must not retain it. Only allowed URIs reach
 * opener; disallowed input returns INVALID_DATA without invoking callback.
 * Callback errors propagate unchanged. No automatic output-triggered opening. */
typedef cleartty_status (*cleartty_hyperlink_opener)(void *context, vstr uri);
cleartty_status cleartty_hyperlink_open(vstr uri, void *context, cleartty_hyperlink_opener opener);

#endif
