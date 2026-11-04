#ifndef CLEARTTY_CONFIG_META_H
#define CLEARTTY_CONFIG_META_H

#include <cleartty/config.h>
#include <cleartty/config_source.h>
#include <cmeta/data_reflect.h>

/* Read-only diagnostic projection. The native owner parses the bounded axis
 * payload; reflection does not authorize copying/writing its private entries. */
cmeta_reflect_data(gty_font_axes, "cleartty.FontAxes",
    cmeta_data_field(uint32_t, count, &cmeta_data_uint32, &cmeta_type_uint32));

/* Only length is reflected; a view never owns or extends source storage. */
typedef vstr gty_config_text;
cmeta_reflect_data(gty_config_text, "cleartty.ConfigText",
    cmeta_data_field(size_t, len, &cmeta_data_size, &cmeta_type_size));

#define GTY_CONFIG_META(kind, section, type, member, initial, low, high, update) GTY_CONFIG_META_##kind(type, member)
#define GTY_CONFIG_META_BOOL(type, member) cmeta_field(type, member)
#define GTY_CONFIG_META_INT(type, member) cmeta_field(type, member)
#define GTY_CONFIG_META_QUOTA(type, member) cmeta_data_field(type, member, &cmeta_data_uint64, &cmeta_type_uint64)
#define GTY_CONFIG_META_COLOR(type, member) cmeta_data_field(type, member, &cmeta_data_uint32, &cmeta_type_uint32)
#define GTY_CONFIG_META_FLOAT(type, member) cmeta_field(type, member)
#define GTY_CONFIG_META_AXES(type, member) cmeta_data_field(type, member, cmeta_reflected_data(type), cmeta_reflected_storage(type))
#define GTY_CONFIG_META_TEXT(type, member) cmeta_data_field(type, member, cmeta_reflected_data(gty_config_text), cmeta_reflected_storage(gty_config_text))
cmeta_reflect_data(gty_profile_config, "cleartty.ProfileConfig", Replay(GTY_PROFILE_CONFIG_SCHEMA, GTY_CONFIG_META));
#define GTY_HINT_META(member, maximum) cmeta_data_field(vstr, member, cmeta_reflected_data(gty_config_text), cmeta_reflected_storage(gty_config_text))
cmeta_reflect_data(gty_hint_config,"cleartty.HintConfig",Replay(GTY_HINT_CONFIG_SCHEMA,GTY_HINT_META));
#undef GTY_HINT_META
cmeta_reflect_data(gty_font_config, "cleartty.FontConfig", Replay(GTY_FONT_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_renderer_config, "cleartty.RendererConfig", Replay(GTY_RENDERER_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_surface_config, "cleartty.SurfaceConfig", Replay(GTY_SURFACE_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_window_config, "cleartty.WindowConfig", Replay(GTY_WINDOW_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_app_config, "cleartty.AppConfig", Replay(GTY_APP_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_quick_terminal_config, "cleartty.QuickTerminalConfig", Replay(GTY_QUICK_TERMINAL_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_limits_config, "cleartty.LimitsConfig", Replay(GTY_LIMITS_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_cursor_config, "cleartty.CursorConfig", Replay(GTY_CURSOR_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_clipboard_config, "cleartty.ClipboardConfig", Replay(GTY_CLIPBOARD_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_notifications_config,"cleartty.NotificationsConfig",Replay(GTY_NOTIFICATIONS_CONFIG_SCHEMA,GTY_CONFIG_META));
cmeta_reflect_data(gty_colors_config, "cleartty.ColorsConfig", Replay(GTY_COLORS_CONFIG_SCHEMA, GTY_CONFIG_META));
cmeta_reflect_data(gty_palette_config, "cleartty.PaletteConfig", Replay(GTY_PALETTE_CONFIG_SCHEMA, GTY_CONFIG_META));
#undef GTY_CONFIG_META_TEXT
#undef GTY_CONFIG_META_AXES
#undef GTY_CONFIG_META_FLOAT
#undef GTY_CONFIG_META_QUOTA
#undef GTY_CONFIG_META_INT
#undef GTY_CONFIG_META_COLOR
#undef GTY_CONFIG_META_BOOL
#undef GTY_CONFIG_META

cmeta_reflect_data(gty_config, "cleartty.Config",
    cmeta_data_field(gty_font_config, font,
        cmeta_reflected_data(gty_font_config), cmeta_reflected_storage(gty_font_config))
    cmeta_data_field(gty_renderer_config, renderer,
        cmeta_reflected_data(gty_renderer_config), cmeta_reflected_storage(gty_renderer_config))
    cmeta_data_field(gty_surface_config, surface,
        cmeta_reflected_data(gty_surface_config), cmeta_reflected_storage(gty_surface_config))
    cmeta_data_field(gty_window_config, window,
        cmeta_reflected_data(gty_window_config), cmeta_reflected_storage(gty_window_config))
    cmeta_data_field(gty_app_config, app,
        cmeta_reflected_data(gty_app_config), cmeta_reflected_storage(gty_app_config))
    cmeta_data_field(gty_quick_terminal_config, quick_terminal,
        cmeta_reflected_data(gty_quick_terminal_config), cmeta_reflected_storage(gty_quick_terminal_config))
    cmeta_data_field(gty_limits_config, limits,
        cmeta_reflected_data(gty_limits_config), cmeta_reflected_storage(gty_limits_config))
    cmeta_data_field(gty_cursor_config, cursor,
        cmeta_reflected_data(gty_cursor_config), cmeta_reflected_storage(gty_cursor_config))
    cmeta_data_field(gty_clipboard_config, clipboard,
        cmeta_reflected_data(gty_clipboard_config), cmeta_reflected_storage(gty_clipboard_config))
    cmeta_data_field(gty_notifications_config, notifications,
        cmeta_reflected_data(gty_notifications_config), cmeta_reflected_storage(gty_notifications_config))
    cmeta_data_field(gty_colors_config, colors,
        cmeta_reflected_data(gty_colors_config), cmeta_reflected_storage(gty_colors_config))
    cmeta_data_field(gty_palette_config, palette,
        cmeta_reflected_data(gty_palette_config), cmeta_reflected_storage(gty_palette_config))
    cmeta_field(int, generation)
);

#endif
