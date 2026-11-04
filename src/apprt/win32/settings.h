#ifndef CLEARTTY_APP_SETTINGS_H
#define CLEARTTY_APP_SETTINGS_H
#include "app_components.h"
#include <cleartty/config_source.h>
#include <cleartty/font_discovery.h>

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
/* Required explicit owner for relative paths; no search. On failure out stays
 * empty. name/origin borrow only through return; output owns exact selected UTF8
 * bytes. Names and consumed relative origins reject embedded NUL/invalid UTF8;
 * paths<=MAX_PATH_BYTES. Absolute names do not consume origin contents.
 * Destroy through gty_owned_bytes_destroy before retiring allocator context. */
gty_status gty_app_owned_path(stl_allocator allocator,vstr name,vstr owner,gty_owned_bytes *out);
/* Reader context is a borrowed complete stl_allocator, as config_load. */
gty_status gty_app_config_reader(void *context, vstr parent, vstr name,
    size_t max_bytes, gty_config_file *out);
/* Validate every explicitly configured command executable before admitting
 * native startup/reload/restore. No launch. On error rule_id borrows source's
 * named rule; on success it is unchanged. Original native/allocation status
 * propagates; no disabled rule or alternate executable is published. */
gty_status gty_app_hint_rules_admit(stl_allocator allocator,const gty_config_source *source,vstr *rule_id);
/* DPI>0; rounded pixel height4..128. Output must be empty, all partial assets
 * retire on error. <=64MiB decoded sources, primary+7 explicitly named families.
 * Example: prepare(allocator,&cfg,source,96,&assets), create(request), destroy. */
gty_status gty_app_font_prepare(stl_allocator allocator, const gty_config *settings,
    const gty_config_source *source, uint32_t dpi, gty_app_font_assets *out);
gty_status gty_app_font_create(const gty_app_font_request *request, gty_font **out);
void gty_app_font_assets_destroy(gty_app_font_assets *assets);
#endif
