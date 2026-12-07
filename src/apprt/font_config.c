#include "font_config.h"
#include "../platform/config_path_internal.h"
#include <math.h>

void gty_app_font_assets_destroy(gty_app_font_assets *assets) {
    if (assets == NULL) return;
    for (size_t i = 0u; i < GTY_FONT_CHAIN_MAX; ++i) gty_font_asset_destroy(&assets->items[i]);
    for (size_t i = 0u; i < GTY_FONT_STYLE_COUNT-1u; ++i) {
        gty_font_asset_destroy(&assets->styled[i]); gty_owned_bytes_destroy(&assets->style_paths[i]);
    }
    gty_owned_bytes_destroy(&assets->primary_path); *assets = (gty_app_font_assets){0};
}
gty_status gty_app_font_prepare(stl_allocator allocator, const gty_config *settings,
    const gty_config_source *source, uint32_t dpi, gty_app_font_assets *out) {
    if (settings == NULL || out == NULL || dpi == 0u || allocator.allocate == NULL || allocator.deallocate == NULL)
        return GTY_INVALID_ARGUMENT;
    if (out->request.source_count != 0u || !gty_owned_bytes_empty(&out->primary_path)) return GTY_INVALID_STATE;
    for (size_t i = 0u; i < GTY_FONT_CHAIN_MAX; ++i) if (out->items[i].bytes.data != NULL) return GTY_INVALID_STATE;
    for (size_t i = 0u; i < GTY_FONT_STYLE_COUNT-1u; ++i)
        if (out->styled[i].bytes.data != NULL || !gty_owned_bytes_empty(&out->style_paths[i])) return GTY_INVALID_STATE;
    float pixels = settings->font.size_pt*(float)dpi/72.0f+0.5f;
    if (!isfinite(pixels) || pixels < 4. || pixels >= 129.) return GTY_INVALID_ARGUMENT;
    gty_app_font_assets pending = {0};
    gty_font_families families;
    gty_status status = gty_font_families_parse(settings->font.fallback_families,&families);
    if (status != GTY_OK) return status;
    if (vstr_empty(settings->font.file) == vstr_empty(settings->font.family)) return GTY_INVALID_DATA;
    pending.request = (gty_app_font_request){.source_count=families.count+1u,
        .options={(uint32_t)pixels,(uint32_t)settings->renderer.atlas_size,(uint32_t)settings->renderer.atlas_size,4096u,settings->font.ligatures},
        .icon_height_scale=settings->font.icon_height_scale,.axes=settings->font.axes,
        .weight=(uint32_t)settings->font.weight,.allocator=allocator};
    if (!vstr_empty(settings->font.file)) {
        status = gty_config_owned_path(allocator,settings->font.file,vstr_from_cstr(gty_config_font_origin(source)),&pending.primary_path);
        if (status == GTY_OK) status = gty_font_asset_file_sized(allocator,pending.primary_path.bytes.data,
            pending.request.weight,pending.request.options.pixel_height,&pending.items[0]);
    } else status = gty_font_asset_family(allocator,settings->font.family,pending.request.weight,&pending.items[0]);
    size_t bytes = 0u;
    for (size_t i = 0u; status == GTY_OK && i < pending.request.source_count; ++i) {
        if (i != 0u) status = gty_font_asset_family(allocator,families.names[i-1u],pending.request.weight,&pending.items[i]);
        if (status != GTY_OK) break;
        size_t length = pending.items[i].bytes.len;
        if (length > GTY_FONT_CHAIN_SOURCE_BYTES-bytes) { status = GTY_CAPACITY_EXCEEDED; break; }
        bytes += length;
        pending.request.sources[i] = (gty_font_source){pending.items[i].bytes,pending.items[i].face_index};
    }
    const vstr paths[] = {settings->font.bold_file,settings->font.italic_file,settings->font.bold_italic_file};
    const uint32_t weights[] = {(uint32_t)settings->font.bold_weight,(uint32_t)settings->font.italic_weight,
        (uint32_t)settings->font.bold_italic_weight};
    for (size_t i = 0u; status == GTY_OK && i < GTY_FONT_STYLE_COUNT-1u; ++i) {
        if (vstr_empty(paths[i])) continue;
        status = gty_config_owned_path(allocator,paths[i],vstr_from_cstr(gty_config_font_style_origin(source,(unsigned)i+1u)),&pending.style_paths[i]);
        if (status == GTY_OK) status = gty_font_asset_file_sized(allocator,pending.style_paths[i].bytes.data,weights[i],
            pending.request.options.pixel_height,&pending.styled[i]);
        if (status != GTY_OK) break;
        size_t length = pending.styled[i].bytes.len;
        if (length > GTY_FONT_CHAIN_SOURCE_BYTES-bytes) { status = GTY_CAPACITY_EXCEEDED; break; }
        bytes += length;
        pending.request.styles[i] = (gty_font_style_source){
            {pending.styled[i].bytes,pending.styled[i].face_index},weights[i]};
    }
    if (status == GTY_OK) { *out = pending; return GTY_OK; }
    gty_app_font_assets_destroy(&pending); return status;
}
gty_status gty_app_font_create(const gty_app_font_request *request, gty_font **out) {
    if (request == NULL) return GTY_INVALID_ARGUMENT;
    return gty_font_create_styled_chain(request->allocator,request->sources,request->source_count,request->styles,&request->options,
        request->icon_height_scale,&request->axes,request->weight,out);
}
