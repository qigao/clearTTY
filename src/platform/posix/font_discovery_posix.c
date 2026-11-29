#include "font_family_internal.h"

gty_status gty_font_asset_family(stl_allocator allocator, vstr family, uint32_t weight,
    gty_font_asset *out) {
    const gty_status admission = gty_font_asset_family_admit(allocator, family, weight, out);
    if (admission != GTY_OK) return admission;
    gty_native_font_face face = {0};
    const gty_status status = gty_native_font_family_select(family, weight, &face);
    if (status != GTY_OK) return status;
    const gty_font_face_query query = {.match=GTY_FONT_FACE_POSTSCRIPT,.weight=weight,
        .index=face.index,.identity=vstr_from_cstr(face.postscript)};
    return gty_native_font_asset_read(allocator, face.path, &query, out);
}
