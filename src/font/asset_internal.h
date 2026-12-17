#ifndef CLEARTTY_FONT_ASSET_INTERNAL_H
#define CLEARTTY_FONT_ASSET_INTERNAL_H
#include <cleartty/font_discovery.h>
#include "source_internal.h"

/* Only explicit files require local selection. Installed faces come from gCanvas. */
enum { FONT_ASSET_MAX_FACES = 256, FONT_ASSET_MAX_STRIKES = 256 };
static inline uint32_t font_weight_distance(uint32_t weight, uint32_t requested) {
    return weight > requested ? weight - requested : requested - weight;
}
cleartty_status font_asset_admit(stl_allocator allocator, uint32_t weight, const cleartty_font_asset *out);
cleartty_status font_asset_family_admit(stl_allocator allocator, vstr family,
    uint32_t weight, const cleartty_font_asset *out);
cleartty_status font_asset_select(stl_allocator allocator, cleartty_font_asset *asset,
    uint32_t requested, uint32_t pixels);
#endif
