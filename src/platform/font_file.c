#include "font_file_internal.h"
#include "../font/asset_internal.h"

static gty_status asset_file(stl_allocator allocator, const char *path,
    uint32_t weight, uint32_t pixels, gty_font_asset *out) {
    gty_status status = gty_font_asset_admit(allocator, weight, out);
    if (status != GTY_OK) return status;
    if (path == NULL || path[0] == '\0') return GTY_INVALID_ARGUMENT;
    gty_owned_bytes file = {0};
    status = gty_native_font_file_read(allocator, path, &file);
    if (status != GTY_OK) return status;
    gty_font_asset candidate = {.bytes = file.bytes, .allocator = file.allocator};
    file = (gty_owned_bytes){0}; /* Move native bytes into the asset. */
    if (candidate.bytes.len == 0u) status = GTY_INVALID_DATA;
    if (status == GTY_OK) {
        gty_font_decoded decoded = {0};
        status = gty_font_source_decode(allocator, candidate.bytes, GTY_FONT_SOURCE_BYTES, &decoded);
        if (status == GTY_OK && decoded.bytes.data != NULL) {
            gty_font_asset_destroy(&candidate);
            candidate.bytes = decoded.bytes;
            candidate.allocator = decoded.allocator;
            decoded = (gty_font_decoded){0};
        }
        gty_font_source_close(&decoded);
    }
    if (status == GTY_OK)
        status = gty_font_asset_select(allocator, &candidate, weight, (vstr){0}, pixels);
    if (status == GTY_OK) *out = candidate;
    else gty_font_asset_destroy(&candidate);
    return status;
}

gty_status gty_font_asset_file(stl_allocator allocator, const char *path, uint32_t weight,
    gty_font_asset *out) {
    return asset_file(allocator, path, weight, 0u, out);
}
gty_status gty_font_asset_file_sized(stl_allocator allocator, const char *path, uint32_t weight,
    uint32_t pixel_height, gty_font_asset *out) {
    if (pixel_height < 4u || pixel_height > 128u) return GTY_INVALID_ARGUMENT;
    return asset_file(allocator, path, weight, pixel_height, out);
}
