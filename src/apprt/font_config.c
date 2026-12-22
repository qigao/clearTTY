#include "font_config.h"
#include "../platform/config_path_internal.h"
#include <math.h>

void app_font_assets_destroy(app_font_assets *assets) {
    if (assets == NULL) return;
    for (size_t i = 0u; i < CLEARTTY_FONT_CHAIN_MAX; ++i) cleartty_font_asset_destroy(&assets->items[i]);
    for (size_t i = 0u; i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i) {
        cleartty_font_asset_destroy(&assets->styled[i]); cleartty_owned_bytes_destroy(&assets->style_paths[i]);
    }
    cleartty_owned_bytes_destroy(&assets->fallback_path);
    cleartty_owned_bytes_destroy(&assets->primary_path); *assets = (app_font_assets){0};
}
cleartty_status app_font_prepare(stl_allocator allocator, const cleartty_config *settings,
    const cleartty_config_source *source, uint32_t dpi, app_font_assets *out) {
    if (settings == NULL || out == NULL || dpi == 0u || allocator.allocate == NULL || allocator.deallocate == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    if (out->request.source_count != 0u || !owned_bytes_empty(&out->primary_path) ||
        !owned_bytes_empty(&out->fallback_path)) return CLEARTTY_INVALID_STATE;
    for (size_t i = 0u; i < CLEARTTY_FONT_CHAIN_MAX; ++i) if (out->items[i].bytes.data != NULL) return CLEARTTY_INVALID_STATE;
    for (size_t i = 0u; i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i)
        if (out->styled[i].bytes.data != NULL || !owned_bytes_empty(&out->style_paths[i])) return CLEARTTY_INVALID_STATE;
    float pixels = settings->font.size_pt*(float)dpi/72.0f+0.5f;
    if (!isfinite(pixels) || pixels < 4. || pixels >= 129.) return CLEARTTY_INVALID_ARGUMENT;
    app_font_assets pending = {0};
    cleartty_font_families families;
    cleartty_status status = cleartty_font_families_parse(settings->font.fallback_families,&families);
    if (status != CLEARTTY_OK) return status;
    if (vstr_empty(settings->font.file) == vstr_empty(settings->font.family)) return CLEARTTY_INVALID_DATA;
    const size_t first_family = settings->font.fallback_file.len ? 2u : 1u;
    if (first_family + families.count > CLEARTTY_FONT_CHAIN_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    pending.request = (app_font_request){.source_count=families.count+first_family,
        .options={(uint32_t)pixels,(uint32_t)settings->renderer.atlas_size,(uint32_t)settings->renderer.atlas_size,4096u,settings->font.ligatures},
        .icon_height_scale=settings->font.icon_height_scale,.axes=settings->font.axes,
        .weight=(uint32_t)settings->font.weight,.allocator=allocator};
    if (!vstr_empty(settings->font.file)) {
        status = config_owned_path(allocator,settings->font.file,vstr_from_cstr(cleartty_config_font_origin(source)),&pending.primary_path);
        if (status == CLEARTTY_OK) status = cleartty_font_asset_file_sized(allocator,pending.primary_path.bytes.data,
            pending.request.weight,pending.request.options.pixel_height,&pending.items[0]);
    } else status = cleartty_font_asset_family(allocator,settings->font.family,pending.request.weight,&pending.items[0]);
    size_t bytes = 0u;
    for (size_t i = 0u; status == CLEARTTY_OK && i < pending.request.source_count; ++i) {
        if (i >= first_family)
            status = cleartty_font_asset_family(allocator,families.names[i-first_family],pending.request.weight,&pending.items[i]);
        else if (i == 1u) {
            status = config_owned_path(allocator, settings->font.fallback_file,
                vstr_from_cstr(cleartty_config_font_fallback_origin(source)), &pending.fallback_path);
            if (status == CLEARTTY_OK) status = cleartty_font_asset_file_sized(allocator, pending.fallback_path.bytes.data,
                pending.request.weight, pending.request.options.pixel_height, &pending.items[i]);
        }
        if (status != CLEARTTY_OK) break;
        size_t length = pending.items[i].bytes.len;
        if (length > CLEARTTY_FONT_CHAIN_SOURCE_BYTES-bytes) { status = CLEARTTY_CAPACITY_EXCEEDED; break; }
        bytes += length;
        pending.request.sources[i] = (cleartty_font_source){pending.items[i].bytes,pending.items[i].face_index};
    }
    const vstr paths[] = {settings->font.bold_file,settings->font.italic_file,settings->font.bold_italic_file};
    const uint32_t weights[] = {(uint32_t)settings->font.bold_weight,(uint32_t)settings->font.italic_weight,
        (uint32_t)settings->font.bold_italic_weight};
    for (size_t i = 0u; status == CLEARTTY_OK && i < CLEARTTY_FONT_STYLE_COUNT-1u; ++i) {
        if (vstr_empty(paths[i])) continue;
        status = config_owned_path(allocator,paths[i],vstr_from_cstr(cleartty_config_font_style_origin(source,(unsigned)i+1u)),&pending.style_paths[i]);
        if (status == CLEARTTY_OK) status = cleartty_font_asset_file_sized(allocator,pending.style_paths[i].bytes.data,weights[i],
            pending.request.options.pixel_height,&pending.styled[i]);
        if (status != CLEARTTY_OK) break;
        size_t length = pending.styled[i].bytes.len;
        if (length > CLEARTTY_FONT_CHAIN_SOURCE_BYTES-bytes) { status = CLEARTTY_CAPACITY_EXCEEDED; break; }
        bytes += length;
        pending.request.styles[i] = (cleartty_font_style_source){
            {pending.styled[i].bytes,pending.styled[i].face_index},weights[i]};
    }
    if (status == CLEARTTY_OK) { *out = pending; return CLEARTTY_OK; }
    app_font_assets_destroy(&pending); return status;
}
cleartty_status app_font_create(const app_font_request *request, cleartty_font **out) {
    if (request == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_font_create_styled_chain(request->allocator,request->sources,request->source_count,request->styles,&request->options,
        request->icon_height_scale,&request->axes,request->weight,out);
}
