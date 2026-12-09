#include "font_file_internal.h"
#include "../font/asset_internal.h"

cleartty_status native_font_asset_read(stl_allocator allocator, const char *path,
    const font_face_query *query, cleartty_font_asset *out) {
    if (path == NULL || path[0] == '\0') return CLEARTTY_INVALID_ARGUMENT;
    cleartty_owned_bytes file = {0};
    cleartty_status status = native_font_file_read(allocator, path, &file);
    if (status != CLEARTTY_OK) return status;
    cleartty_font_asset candidate = {.bytes = file.bytes, .allocator = file.allocator};
    file = (cleartty_owned_bytes){0}; /* Move native bytes into the asset. */
    if (candidate.bytes.len == 0u) status = CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK) {
        font_decoded decoded = {0};
        status = font_source_decode(allocator, candidate.bytes, FONT_SOURCE_BYTES, &decoded);
        if (status == CLEARTTY_OK && decoded.bytes.data != NULL) {
            cleartty_font_asset_destroy(&candidate);
            candidate.bytes = decoded.bytes;
            candidate.allocator = decoded.allocator;
            decoded = (font_decoded){0};
        }
        font_source_close(&decoded);
    }
    if (status == CLEARTTY_OK)
        status = font_asset_select(allocator, &candidate, query);
    if (status == CLEARTTY_OK) *out = candidate;
    else cleartty_font_asset_destroy(&candidate);
    return status;
}

static cleartty_status asset_file(stl_allocator allocator, const char *path,
    uint32_t weight, uint32_t pixels, cleartty_font_asset *out) {
    const cleartty_status status = font_asset_admit(allocator, weight, out);
    if (status != CLEARTTY_OK) return status;
    const font_face_query query = {.match=FONT_FACE_FILE,.weight=weight,.pixels=pixels};
    return native_font_asset_read(allocator, path, &query, out);
}

cleartty_status cleartty_font_asset_file(stl_allocator allocator, const char *path, uint32_t weight,
    cleartty_font_asset *out) {
    return asset_file(allocator, path, weight, 0u, out);
}
cleartty_status cleartty_font_asset_file_sized(stl_allocator allocator, const char *path, uint32_t weight,
    uint32_t pixel_height, cleartty_font_asset *out) {
    if (pixel_height < 4u || pixel_height > 128u) return CLEARTTY_INVALID_ARGUMENT;
    return asset_file(allocator, path, weight, pixel_height, out);
}
