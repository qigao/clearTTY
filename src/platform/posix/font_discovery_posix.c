#include "font_family_internal.h"

cleartty_status cleartty_font_asset_family(stl_allocator allocator, vstr family, uint32_t weight,
    cleartty_font_asset *out) {
    const cleartty_status admission = font_asset_family_admit(allocator, family, weight, out);
    if (admission != CLEARTTY_OK) return admission;
    native_font_face face = {0};
    const cleartty_status status = native_font_family_select(family, weight, &face);
    if (status != CLEARTTY_OK) return status;
    const font_face_query query = {.match=FONT_FACE_POSTSCRIPT,.weight=weight,
        .index=face.index,.identity=vstr_from_cstr(face.postscript)};
    return native_font_asset_read(allocator, face.path, &query, out);
}
