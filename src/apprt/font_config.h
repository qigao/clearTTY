#ifndef CLEARTTY_APP_FONT_CONFIG_H
#define CLEARTTY_APP_FONT_CONFIG_H
#include <cleartty/config_source.h>
#include <cleartty/font_discovery.h>
#include <cleartty/owned_bytes.h>

typedef struct gty_app_font_request {
    gty_font_source sources[GTY_FONT_CHAIN_MAX];
    size_t source_count;
    gty_font_style_source styles[GTY_FONT_STYLE_COUNT-1];
    gty_font_options options;
    float icon_height_scale;
    gty_font_axes axes;
    uint32_t weight;
    stl_allocator allocator; /* Copied by each constructed font; process outlives all clones. */
} gty_app_font_request;

/* Single owner, zero-initialize, no live copies. request source views borrow
 * assets until destroy; constructor copies/retains its independent font data.
 * Source/config names borrow through prepare only. Selected allocator context
 * survives both asset and font destruction, as for the process factory's normal
 * contract. Retire prepared assets before retiring the process allocator. */
typedef struct gty_app_font_assets {
    gty_font_asset items[GTY_FONT_CHAIN_MAX];
    gty_app_font_request request;
    gty_owned_bytes primary_path;
    gty_font_asset styled[GTY_FONT_STYLE_COUNT-1];
    gty_owned_bytes style_paths[GTY_FONT_STYLE_COUNT-1];
} gty_app_font_assets;
/* DPI>0; rounded pixel height4..128. Output must be empty, all partial assets
 * retire on error. <=64MiB decoded sources, primary+7 explicitly named families.
 * Example: prepare(allocator,&cfg,source,96,&assets), create(request), destroy. */
gty_status gty_app_font_prepare(stl_allocator allocator, const gty_config *settings,
    const gty_config_source *source, uint32_t dpi, gty_app_font_assets *out);
gty_status gty_app_font_create(const gty_app_font_request *request, gty_font **out);
void gty_app_font_assets_destroy(gty_app_font_assets *assets);
#endif
