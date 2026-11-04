#ifndef CLEARTTY_GRAPHEME_H
#define CLEARTTY_GRAPHEME_H

#include <cleartty/status.h>
#include <cleartty/allocation.h>
#include <stddef.h>
#include <stdint.h>

enum { GTY_GRAPHEME_MAX_SCALARS = 16, GTY_GRAPHEME_MAX_ENTRIES = 4096,
       GTY_GRAPHEME_HANDLE_BASE = 0x110000 };
typedef struct gty_grapheme_store gty_grapheme_store;
typedef struct gty_grapheme_view { const uint32_t *scalars; size_t length; } gty_grapheme_view;
enum { GTY_COLOR_DIRECT = 256, GTY_COLOR_DEFAULT = 257 };
enum {
    GTY_TEXT_ITALIC = 1u << 0, GTY_TEXT_FAINT = 1u << 1,
    GTY_TEXT_STRIKETHROUGH = 1u << 2,
    GTY_TEXT_UNDERLINE_SHIFT = 3,
    GTY_TEXT_UNDERLINE_MASK = 7u << GTY_TEXT_UNDERLINE_SHIFT,
    GTY_TEXT_ATTRIBUTE_MASK = 7u | GTY_TEXT_UNDERLINE_MASK
};
/* Variant0 is single;1 double,2 curly,3 dotted,4 dashed. Whether underline is
 * enabled remains the cell's UNDERLINE bit; inactive variants reset to zero. */
/* Color origin is needed by terminal protocols; resolved RGBA loses palette IDs.
 * underline_color is0 when unset, otherwise0xRRGGBBAA (opaque SGR color).
 * Ordinary scalars have metadata {COLOR_DIRECT,0,COLOR_DIRECT,0}. Metadata is
 * owned with the text value and survives snapshot/import without altering UTF-8. */
typedef struct gty_grapheme_metadata {
    uint32_t foreground_index, underline_color, underline_index, attributes;
} gty_grapheme_metadata;
/* Same borrow/admission rules as decode. Output unchanged on failure. */
gty_status gty_grapheme_get_metadata(const gty_grapheme_store *store,
    const uint32_t *codepoint, gty_grapheme_metadata *out);

/* Screen/snapshot owner storage. Create requires a complete explicit allocator,
 * copies it, preallocates the fixed slot budget once and publishes NULL on
 * failure (including invalid allocator). Errors propagate without retry.
 * Context/callbacks outlive destroy; owner excludes concurrent read/mutation.
 * Destroy accepts NULL and frees the exact block through its original allocator.
 * Copy/clear retain the destination allocator. Copy is a
 * synchronous deep snapshot, no allocation; NULL source clears destination.
 * Owners exclude mutation during copy/read and outlive all returned views.
 * Example: create(gty_heap_allocator(),&store); destroy(store). */
gty_status gty_grapheme_store_create(stl_allocator allocator, gty_grapheme_store **out);
void gty_grapheme_store_destroy(gty_grapheme_store *store);
void gty_grapheme_store_clear(gty_grapheme_store *store);
gty_status gty_grapheme_store_copy(gty_grapheme_store *destination, const gty_grapheme_store *source);
/* codepoint points at an ordinary scalar or owner-local tagged cell handle.
 * Ordinary scalar views borrow that input pointer; cluster views borrow store.
 * Invalid handles/data leave output unchanged. No normalization/allocation.
 * Views expire at owner mutation, snapshot sync or destroy. Example:
 * gty_grapheme_decode(screen->graphemes, &cell->codepoint, &text);
 * Check GTY_OK before using text.scalars[0..text.length). */
gty_status gty_grapheme_decode(const gty_grapheme_store *store,
    const uint32_t *codepoint, gty_grapheme_view *out);

struct gty_cell;
/* Translate a source cell into destination's handle namespace. Live cells are
 * the destination owner's complete root set; unreachable slots may be reused.
 * Assign the returned value before importing another cell. No allocation;
 * CAPACITY_EXCEEDED leaves live cells and output unchanged. Owners must be
 * distinct. Ordinary scalar imports need neither store nor root array. */
gty_status gty_grapheme_store_import(gty_grapheme_store *destination,
    const struct gty_cell *live_cells, size_t count,
    const gty_grapheme_store *source, uint32_t codepoint, uint32_t *out);

#endif
