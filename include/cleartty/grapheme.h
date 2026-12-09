#ifndef CLEARTTY_GRAPHEME_H
#define CLEARTTY_GRAPHEME_H

#include <cleartty/status.h>
#include <cleartty/allocation.h>
#include <stddef.h>
#include <stdint.h>

enum { CLEARTTY_GRAPHEME_MAX_SCALARS = 16, CLEARTTY_GRAPHEME_MAX_ENTRIES = 4096,
       CLEARTTY_GRAPHEME_HANDLE_BASE = 0x110000 };
typedef struct cleartty_grapheme_store cleartty_grapheme_store;
typedef struct cleartty_grapheme_view { const uint32_t *scalars; size_t length; } cleartty_grapheme_view;
enum { CLEARTTY_COLOR_DIRECT = 256, CLEARTTY_COLOR_DEFAULT = 257 };
enum {
    CLEARTTY_TEXT_ITALIC = 1u << 0, CLEARTTY_TEXT_FAINT = 1u << 1,
    CLEARTTY_TEXT_STRIKETHROUGH = 1u << 2,
    CLEARTTY_TEXT_UNDERLINE_SHIFT = 3,
    CLEARTTY_TEXT_UNDERLINE_MASK = 7u << CLEARTTY_TEXT_UNDERLINE_SHIFT,
    CLEARTTY_TEXT_ATTRIBUTE_MASK = 7u | CLEARTTY_TEXT_UNDERLINE_MASK
};
/* Variant0 is single;1 double,2 curly,3 dotted,4 dashed. Whether underline is
 * enabled remains the cell's UNDERLINE bit; inactive variants reset to zero. */
/* Color origin is needed by terminal protocols; resolved RGBA loses palette IDs.
 * underline_color is0 when unset, otherwise0xRRGGBBAA (opaque SGR color).
 * Ordinary scalars have metadata {COLOR_DIRECT,0,COLOR_DIRECT,0}. Metadata is
 * owned with the text value and survives snapshot/import without altering UTF-8. */
typedef struct cleartty_grapheme_metadata {
    uint32_t foreground_index, underline_color, underline_index, attributes;
} cleartty_grapheme_metadata;
/* Same borrow/admission rules as decode. Output unchanged on failure. */
cleartty_status cleartty_grapheme_get_metadata(const cleartty_grapheme_store *store,
    const uint32_t *codepoint, cleartty_grapheme_metadata *out);

/* Screen/snapshot owner storage. Create requires a complete explicit allocator,
 * copies it, preallocates the fixed slot budget once and publishes NULL on
 * failure (including invalid allocator). Errors propagate without retry.
 * Context/callbacks outlive destroy; owner excludes concurrent read/mutation.
 * Destroy accepts NULL and frees the exact block through its original allocator.
 * Copy/clear retain the destination allocator. Copy is a
 * synchronous deep snapshot, no allocation; NULL source clears destination.
 * Owners exclude mutation during copy/read and outlive all returned views.
 * Example: create(cleartty_heap_allocator(),&store); destroy(store). */
cleartty_status cleartty_grapheme_store_create(stl_allocator allocator, cleartty_grapheme_store **out);
void cleartty_grapheme_store_destroy(cleartty_grapheme_store *store);
void cleartty_grapheme_store_clear(cleartty_grapheme_store *store);
cleartty_status cleartty_grapheme_store_copy(cleartty_grapheme_store *destination, const cleartty_grapheme_store *source);
/* codepoint points at an ordinary scalar or owner-local tagged cell handle.
 * Ordinary scalar views borrow that input pointer; cluster views borrow store.
 * Invalid handles/data leave output unchanged. No normalization/allocation.
 * Views expire at owner mutation, snapshot sync or destroy. Example:
 * cleartty_grapheme_decode(screen->graphemes, &cell->codepoint, &text);
 * Check CLEARTTY_OK before using text.scalars[0..text.length). */
cleartty_status cleartty_grapheme_decode(const cleartty_grapheme_store *store,
    const uint32_t *codepoint, cleartty_grapheme_view *out);

struct cleartty_cell;
/* Translate a source cell into destination's handle namespace. Live cells are
 * the destination owner's complete root set; unreachable slots may be reused.
 * Assign the returned value before importing another cell. No allocation;
 * CAPACITY_EXCEEDED leaves live cells and output unchanged. Owners must be
 * distinct. Ordinary scalar imports need neither store nor root array. */
cleartty_status cleartty_grapheme_store_import(cleartty_grapheme_store *destination,
    const struct cleartty_cell *live_cells, size_t count,
    const cleartty_grapheme_store *source, uint32_t codepoint, uint32_t *out);

#endif
