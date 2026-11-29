#ifndef CLEARTTY_FONT_ASSET_INTERNAL_H
#define CLEARTTY_FONT_ASSET_INTERNAL_H
#include <cleartty/font_discovery.h>
#include "source_internal.h"

/* Selection borrows immutable candidate bytes and selected allocator. Only
 * success publishes face/weight. Exact SFNT name table identifies a GDI face;
 * otherwise first physical face determines family/italic style.
 * pixels0 is the explicit weight-only query. */
enum { GTY_FONT_ASSET_MAX_FACES = 256, GTY_FONT_ASSET_MAX_STRIKES = 256 };
static inline uint32_t gty_font_weight_distance(uint32_t weight, uint32_t requested) {
    return weight > requested ? weight - requested : requested - weight;
}
gty_status gty_font_asset_admit(stl_allocator allocator, uint32_t weight, const gty_font_asset *out);
gty_status gty_font_asset_select(stl_allocator allocator, gty_font_asset *asset,
    uint32_t requested, vstr name_table, uint32_t pixels);
#endif
