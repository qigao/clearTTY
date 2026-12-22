#ifndef CLEARTTY_APP_FONT_CONFIG_H
#define CLEARTTY_APP_FONT_CONFIG_H
#include <cleartty/config_source.h>
#include <cleartty/font_discovery.h>
#include <cleartty/owned_bytes.h>

typedef struct app_font_request {
    cleartty_font_source sources[CLEARTTY_FONT_CHAIN_MAX];
    size_t source_count;
    cleartty_font_style_source styles[CLEARTTY_FONT_STYLE_COUNT-1];
    cleartty_font_options options;
    float icon_height_scale;
    cleartty_font_axes axes;
    uint32_t weight;
    stl_allocator allocator; /* Copied by each constructed font; process outlives all clones. */
} app_font_request;

/* Single owner, zero-initialize, no live copies. request source views borrow
 * assets until destroy; constructor copies/retains its independent font data.
 * Source/config names borrow through prepare only. Selected allocator context
 * survives both asset and font destruction, as for the process factory's normal
 * contract. Retire prepared assets before retiring the process allocator. */
typedef struct app_font_assets {
    cleartty_font_asset items[CLEARTTY_FONT_CHAIN_MAX];
    app_font_request request;
    cleartty_owned_bytes primary_path;
    cleartty_owned_bytes fallback_path;
    cleartty_font_asset styled[CLEARTTY_FONT_STYLE_COUNT-1];
    cleartty_owned_bytes style_paths[CLEARTTY_FONT_STYLE_COUNT-1];
} app_font_assets;
/* DPI>0; rounded pixel height4..128. Output must be empty, all partial assets
 * retire on error. <=64MiB decoded sources, primary plus up to 7 fallbacks
 * (optional file first, then explicitly named installed families).
 * Example: prepare(allocator,&cfg,source,96,&assets), create(request), destroy. */
cleartty_status app_font_prepare(stl_allocator allocator, const cleartty_config *settings,
    const cleartty_config_source *source, uint32_t dpi, app_font_assets *out);
cleartty_status app_font_create(const app_font_request *request, cleartty_font **out);
void app_font_assets_destroy(app_font_assets *assets);
#endif
