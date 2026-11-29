#ifndef CLEARTTY_FONT_ASSET_INTERNAL_H
#define CLEARTTY_FONT_ASSET_INTERNAL_H
#include <cleartty/font_discovery.h>
#include "source_internal.h"

/* One physical selector: explicit file uses face0 family/style; GDI uses
 * exact SFNT name table; Fontconfig/CoreText use exact PostScript identity
 * and physical index when exposed. UINT32_MAX means unique PostScript name
 * within the bounded collection. pixels0 means weight-only. */
enum { GTY_FONT_ASSET_MAX_FACES = 256, GTY_FONT_ASSET_MAX_STRIKES = 256 };
static inline uint32_t gty_font_weight_distance(uint32_t weight, uint32_t requested) {
    return weight > requested ? weight - requested : requested - weight;
}
gty_status gty_font_asset_admit(stl_allocator allocator, uint32_t weight, const gty_font_asset *out);
typedef enum gty_font_face_match {
    GTY_FONT_FACE_FILE, GTY_FONT_FACE_NAME_TABLE, GTY_FONT_FACE_POSTSCRIPT
} gty_font_face_match;
typedef struct gty_font_face_query {
    gty_font_face_match match;
    uint32_t weight, pixels, index;
    vstr identity;
} gty_font_face_query;
gty_status gty_font_asset_family_admit(stl_allocator allocator, vstr family,
    uint32_t weight, const gty_font_asset *out);
gty_status gty_font_asset_select(stl_allocator allocator, gty_font_asset *asset,
    const gty_font_face_query *query);
#endif
