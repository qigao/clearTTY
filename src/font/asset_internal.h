#ifndef CLEARTTY_FONT_ASSET_INTERNAL_H
#define CLEARTTY_FONT_ASSET_INTERNAL_H
#include <cleartty/font_discovery.h>
#include "source_internal.h"

/* One physical selector: explicit file uses face0 family/style; GDI uses
 * exact SFNT name table; Fontconfig/CoreText use exact PostScript identity
 * and physical index when exposed. UINT32_MAX means unique PostScript name
 * within the bounded collection. pixels0 means weight-only. */
enum { FONT_ASSET_MAX_FACES = 256, FONT_ASSET_MAX_STRIKES = 256 };
static inline uint32_t font_weight_distance(uint32_t weight, uint32_t requested) {
    return weight > requested ? weight - requested : requested - weight;
}
cleartty_status font_asset_admit(stl_allocator allocator, uint32_t weight, const cleartty_font_asset *out);
typedef enum font_face_match {
    FONT_FACE_FILE, FONT_FACE_NAME_TABLE, FONT_FACE_POSTSCRIPT
} font_face_match;
typedef struct font_face_query {
    font_face_match match;
    uint32_t weight, pixels, index;
    vstr identity;
} font_face_query;
cleartty_status font_asset_family_admit(stl_allocator allocator, vstr family,
    uint32_t weight, const cleartty_font_asset *out);
cleartty_status font_asset_select(stl_allocator allocator, cleartty_font_asset *asset,
    const font_face_query *query);
#endif
