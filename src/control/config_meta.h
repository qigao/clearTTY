#ifndef CLEARTTY_CONFIG_META_H
#define CLEARTTY_CONFIG_META_H

#include <cleartty/config.h>
#include <cleartty/config_source.h>
#include <cmeta/data_reflect.h>

/* Read-only diagnostic projection. The native owner parses the bounded axis
 * payload; reflection does not authorize copying/writing its private entries. */
cmeta_reflect_data(cleartty_font_axes, "cleartty.FontAxes",
    cmeta_data_field(uint32_t, count, &cmeta_data_uint32, &cmeta_type_uint32));

/* Only length is reflected; a view never owns or extends source storage. */
typedef vstr config_text;
cmeta_reflect_data(config_text, "cleartty.ConfigText",
    cmeta_data_field(size_t, len, &cmeta_data_size, &cmeta_type_size));

#define CONFIG_META(kind, section, type, member, initial, low, high, update) CONFIG_META_##kind(type, member)
#define CONFIG_META_BOOL(type, member) cmeta_field(type, member)
#define CONFIG_META_INT(type, member) cmeta_field(type, member)
#define CONFIG_META_QUOTA(type, member) cmeta_data_field(type, member, &cmeta_data_uint64, &cmeta_type_uint64)
#define CONFIG_META_COLOR(type, member) cmeta_data_field(type, member, &cmeta_data_uint32, &cmeta_type_uint32)
#define CONFIG_META_FLOAT(type, member) cmeta_field(type, member)
#define CONFIG_META_AXES(type, member) cmeta_data_field(type, member, cmeta_reflected_data(type), cmeta_reflected_storage(type))
#define CONFIG_META_TEXT(type, member) cmeta_data_field(type, member, cmeta_reflected_data(config_text), cmeta_reflected_storage(config_text))
cmeta_reflect_data(cleartty_profile_config, "cleartty.ProfileConfig", Replay(CLEARTTY_PROFILE_CONFIG_SCHEMA, CONFIG_META));
#define HINT_META(member, maximum) cmeta_data_field(vstr, member, cmeta_reflected_data(config_text), cmeta_reflected_storage(config_text))
cmeta_reflect_data(cleartty_hint_config,"cleartty.HintConfig",Replay(CLEARTTY_HINT_CONFIG_SCHEMA,HINT_META));
#undef HINT_META
cmeta_reflect_data(cleartty_font_config, "cleartty.FontConfig", Replay(CLEARTTY_FONT_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_renderer_config, "cleartty.RendererConfig", Replay(CLEARTTY_RENDERER_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_surface_config, "cleartty.SurfaceConfig", Replay(CLEARTTY_SURFACE_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_window_config, "cleartty.WindowConfig", Replay(CLEARTTY_WINDOW_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_app_config, "cleartty.AppConfig", Replay(CLEARTTY_APP_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_quick_terminal_config, "cleartty.QuickTerminalConfig", Replay(CLEARTTY_QUICK_TERMINAL_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_limits_config, "cleartty.LimitsConfig", Replay(CLEARTTY_LIMITS_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_cursor_config, "cleartty.CursorConfig", Replay(CLEARTTY_CURSOR_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_clipboard_config, "cleartty.ClipboardConfig", Replay(CLEARTTY_CLIPBOARD_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_notifications_config,"cleartty.NotificationsConfig",Replay(CLEARTTY_NOTIFICATIONS_CONFIG_SCHEMA,CONFIG_META));
cmeta_reflect_data(cleartty_colors_config, "cleartty.ColorsConfig", Replay(CLEARTTY_COLORS_CONFIG_SCHEMA, CONFIG_META));
cmeta_reflect_data(cleartty_palette_config, "cleartty.PaletteConfig", Replay(CLEARTTY_PALETTE_CONFIG_SCHEMA, CONFIG_META));
#undef CONFIG_META_TEXT
#undef CONFIG_META_AXES
#undef CONFIG_META_FLOAT
#undef CONFIG_META_QUOTA
#undef CONFIG_META_INT
#undef CONFIG_META_COLOR
#undef CONFIG_META_BOOL
#undef CONFIG_META

cmeta_reflect_data(cleartty_config, "cleartty.Config",
    cmeta_data_field(cleartty_font_config, font,
        cmeta_reflected_data(cleartty_font_config), cmeta_reflected_storage(cleartty_font_config))
    cmeta_data_field(cleartty_renderer_config, renderer,
        cmeta_reflected_data(cleartty_renderer_config), cmeta_reflected_storage(cleartty_renderer_config))
    cmeta_data_field(cleartty_surface_config, surface,
        cmeta_reflected_data(cleartty_surface_config), cmeta_reflected_storage(cleartty_surface_config))
    cmeta_data_field(cleartty_window_config, window,
        cmeta_reflected_data(cleartty_window_config), cmeta_reflected_storage(cleartty_window_config))
    cmeta_data_field(cleartty_app_config, app,
        cmeta_reflected_data(cleartty_app_config), cmeta_reflected_storage(cleartty_app_config))
    cmeta_data_field(cleartty_quick_terminal_config, quick_terminal,
        cmeta_reflected_data(cleartty_quick_terminal_config), cmeta_reflected_storage(cleartty_quick_terminal_config))
    cmeta_data_field(cleartty_limits_config, limits,
        cmeta_reflected_data(cleartty_limits_config), cmeta_reflected_storage(cleartty_limits_config))
    cmeta_data_field(cleartty_cursor_config, cursor,
        cmeta_reflected_data(cleartty_cursor_config), cmeta_reflected_storage(cleartty_cursor_config))
    cmeta_data_field(cleartty_clipboard_config, clipboard,
        cmeta_reflected_data(cleartty_clipboard_config), cmeta_reflected_storage(cleartty_clipboard_config))
    cmeta_data_field(cleartty_notifications_config, notifications,
        cmeta_reflected_data(cleartty_notifications_config), cmeta_reflected_storage(cleartty_notifications_config))
    cmeta_data_field(cleartty_colors_config, colors,
        cmeta_reflected_data(cleartty_colors_config), cmeta_reflected_storage(cleartty_colors_config))
    cmeta_data_field(cleartty_palette_config, palette,
        cmeta_reflected_data(cleartty_palette_config), cmeta_reflected_storage(cleartty_palette_config))
    cmeta_field(int, generation)
);

#endif
