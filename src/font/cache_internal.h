#ifndef CLEARTTY_FONT_CACHE_INTERNAL_H
#define CLEARTTY_FONT_CACHE_INTERNAL_H
#include "../common/allocation_internal.h"
#include <cstl/vec_alloc.h>
#include <stdlib.h>

typedef struct gty_glyph {
    uint32_t x, y, width, height;
    int32_t advance; /* Exact26.6 advance for the non-SFNT HB adapter. */
    int16_t left, top;
    bool colored, linear_color, paint_graph;
    uint16_t paint_index;
    uint8_t layer_count;
    uint16_t foreground_layers;
} gty_glyph;
typedef struct gty_symbol_glyphs { gty_glyph width[2]; } gty_symbol_glyphs;
typedef struct gty_nominal_entry { uint32_t scalar, glyph; } gty_nominal_entry;
typedef struct gty_symbol_entry {
    uint32_t scalar, sequence; /* Original insertion order resolves aliases. */
    gty_symbol_glyphs glyphs;
} gty_symbol_entry;
typedef struct gty_nominal_index { const gty_nominal_entry *entries; size_t count; } gty_nominal_index;
typedef struct gty_symbol_index { const gty_symbol_entry *entries; size_t count; } gty_symbol_index;
enum { GTY_FONT_CACHE_LIMIT = 65536 };

/* Specific font lookup records, not a mutable Map facade. Construct privately
 * using vec_alloc, finish once, then publish immutable data with the existing
 * retained font payload. At most65536 source entries. The admitted legacy
 * charset domain is at most16 bits; unconverted Unicode keys are unique.
 * Mutable element borrows expire at resize; no Vec view is cast to mutable.
 * Finish failure leaves an unpublished builder that must be destroyed.
 * Finish requires a live owner holding the matching trivial record type.
 * Finish publishes its read-only slice only on success. Concurrent readers
 * access that slice, never the single-threaded Vec owner. Lookup pointers borrow
 * frozen storage until final payload release; no mutation follows publication.
 * Standard qsort/bsearch supply ordering/search; CRT-private scratch is outside
 * the selected storage domain, like other opaque dependency internals. */
static inline int gty_cache_scalar_compare(const void *left,const void *right) {
    uint32_t a=*(const uint32_t *)left,b=*(const uint32_t *)right;
    return (a>b)-(a<b);
}
static inline int gty_cache_symbol_compare(const void *left,const void *right) {
    const gty_symbol_entry *a=left,*b=right;
    int order=gty_cache_scalar_compare(&a->scalar,&b->scalar);
    return order!=0?order:(a->sequence>b->sequence)-(a->sequence<b->sequence);
}
static inline gty_status gty_nominal_cache_finish(vec_alloc_t *owner,gty_nominal_index *out) {
    size_t count=vec_size(vec_alloc_view(owner)),written=0u;
    gty_nominal_entry *entries=vec_alloc_at(owner,0u);
    if (count>1u) qsort(entries,count,sizeof(*entries),gty_cache_scalar_compare);
    for (size_t i=0u;i<count;++i) {
        if (written!=0u && entries[written-1u].scalar==entries[i].scalar) {
            if (entries[written-1u].glyph!=entries[i].glyph) return GTY_INVALID_DATA;
        } else entries[written++]=entries[i];
    }
    gty_status status=gty_allocation_status(vec_alloc_resize(owner,written));
    if (status==GTY_OK) *out=(gty_nominal_index){vec_data_const(vec_alloc_view(owner)),written};
    return status;
}
static inline gty_status gty_symbol_cache_finish(vec_alloc_t *owner,gty_symbol_index *out) {
    size_t count=vec_size(vec_alloc_view(owner)),written=0u;
    gty_symbol_entry *entries=vec_alloc_at(owner,0u);
    if (count>1u) qsort(entries,count,sizeof(*entries),gty_cache_symbol_compare);
    for (size_t i=0u;i<count;++i) {
        if (written!=0u && entries[written-1u].scalar==entries[i].scalar) entries[written-1u]=entries[i];
        else entries[written++]=entries[i];
    }
    gty_status status=gty_allocation_status(vec_alloc_resize(owner,written));
    if (status==GTY_OK) *out=(gty_symbol_index){vec_data_const(vec_alloc_view(owner)),written};
    return status;
}
static inline const gty_nominal_entry *gty_nominal_cache_find(gty_nominal_index index,uint32_t scalar) {
    return index.count==0u?NULL:bsearch(&scalar,index.entries,index.count,sizeof(gty_nominal_entry),gty_cache_scalar_compare);
}
static inline const gty_symbol_glyphs *gty_symbol_cache_find(gty_symbol_index index,uint32_t scalar) {
    const gty_symbol_entry *entry=index.count==0u?NULL:bsearch(&scalar,index.entries,index.count,sizeof(gty_symbol_entry),gty_cache_scalar_compare);
    return entry!=NULL?&entry->glyphs:NULL;
}
#endif
