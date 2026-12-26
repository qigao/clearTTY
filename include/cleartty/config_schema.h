#ifndef CLEARTTY_CONFIG_SCHEMA_H
#define CLEARTTY_CONFIG_SCHEMA_H

#include <cmeta/pp.h>
#include <stdint.h>
#include <cleartty/nerd_font.h>
#include <cleartty/screen.h>
#include <cleartty/split_layout.h>
#include <cleartty/config_watch.h>
#include <cleartty/notification.h>

/* kind, section, native type, member, default, minimum, maximum, update.
 * Zero-initialized TEXT/AXES have no default identity. Bounds for TEXT are
 * decoded UTF-8 byte counts. Cross-field policy remains with the config owner. */
#define CLEARTTY_FONT_CONFIG_SCHEMA(M) Schema(M, \
    (BOOL, font, bool, ligatures, true, 0, 1, LIVE), \
    (BOOL, font, bool, mtsdf, true, 0, 1, LIVE), \
    (FLOAT, font, float, size_pt, 12.0f, 4.0, 96.0, LIVE), \
    (INT, font, int, weight, 400, 100.0, 1000.0, LIVE), \
    (FLOAT, font, float, icon_height_scale, 1.0f, CLEARTTY_NF_ICON_HEIGHT_MIN_SCALE, CLEARTTY_NF_ICON_HEIGHT_MAX_SCALE, LIVE), \
    (AXES, font, cleartty_font_axes, axes, 0, 0, 0, LIVE), \
    (TEXT, font, vstr, file, 0, 0, 4096, LIVE), \
    (TEXT, font, vstr, family, 0, 0, 4096, LIVE), \
    (TEXT, font, vstr, fallback_file, 0, 0, 4096, LIVE), \
    (TEXT, font, vstr, fallback_families, 0, 1, 4096, LIVE), \
    (TEXT, font, vstr, bold_file, 0, 0, 4096, LIVE), \
    (INT, font, int, bold_weight, 700, 100, 1000, LIVE), \
    (TEXT, font, vstr, italic_file, 0, 0, 4096, LIVE), \
    (INT, font, int, italic_weight, 400, 100, 1000, LIVE), \
    (TEXT, font, vstr, bold_italic_file, 0, 0, 4096, LIVE), \
    (INT, font, int, bold_italic_weight, 700, 100, 1000, LIVE))
#define CLEARTTY_RENDERER_CONFIG_SCHEMA(M) Schema(M, \
    (BOOL, renderer, bool, damage_driven, true, 0, 1, LIVE), \
    (FLOAT, renderer, float, min_contrast, 1.0f, 1.0, 21.0, LIVE), \
    (INT, renderer, int, atlas_size, 4096, 256.0, 4096.0, LIVE), \
    (BOOL, renderer, bool, linear_correction, false, 0, 1, LIVE))
#define CLEARTTY_SURFACE_CONFIG_SCHEMA(M) Schema(M, \
    (INT, surface, int, rows, 30, 1.0, 4096.0, STARTUP), \
    (INT, surface, int, cols, 120, 1.0, 4096.0, STARTUP), \
    (INT, surface, int, resize_wait_ms, 100, 0.0, 5000.0, LIVE), \
    (INT, surface, int, scrollback_lines, CLEARTTY_HISTORY_DEFAULT_ROWS, 0.0, CLEARTTY_HISTORY_MAX_ROWS, STARTUP))
#define CLEARTTY_WINDOW_CONFIG_SCHEMA(M) Schema(M, \
    (TEXT, window, vstr, drop_quoting, 0, 1, 10, STARTUP), \
    (FLOAT, window, float, opacity, 1.0f, 0.0, 1.0, LIVE), \
    (BOOL, window, bool, blur, false, 0, 1, LIVE), \
    (BOOL, window, bool, decorations, true, 0, 1, LIVE), \
    (BOOL, window, bool, taskbar_progress, true, 0, 1, LIVE), \
    (TEXT, window, vstr, tab_bar_position, 0, 1, 6, STARTUP))
#define CLEARTTY_APP_CONFIG_SCHEMA(M) Schema(M, \
    (TEXT, app, vstr, command, 0, 1, 4096, STARTUP), \
    (TEXT, app, vstr, default_profile, 0, 0, 32, STARTUP), \
    (BOOL, app, bool, inherit_directory, true, 0, 1, LIVE), \
    (TEXT, app, vstr, keybinds, 0, 1, 4096, LIVE), \
    (TEXT, app, vstr, theme, 0, 0, 4096, LIVE), \
    (TEXT, app, vstr, theme_light, 0, 0, 4096, LIVE), \
    (TEXT, app, vstr, theme_dark, 0, 0, 4096, LIVE), \
    (BOOL, app, bool, watch_config, false, 0, 1, LIVE), \
    (INT, app, int, watch_debounce_ms, 200, 0, CLEARTTY_CONFIG_WATCH_MAX_DELAY_MS, LIVE), \
    (INT, app, int, watch_directories_max, 128, 1, CLEARTTY_CONFIG_WATCH_MAX_DIRECTORIES, LIVE))
#define CLEARTTY_QUICK_TERMINAL_CONFIG_SCHEMA(M) Schema(M, \
    (TEXT, quick_terminal, vstr, toggle_key, 0, 1, 64, STARTUP), \
    (TEXT, quick_terminal, vstr, show_key, 0, 1, 64, STARTUP), \
    (TEXT, quick_terminal, vstr, hide_key, 0, 1, 64, STARTUP))
/* QUOTA uses the full positive uint64 domain; initial0 is absent identity.
 * Owning application admission requires it, never substitutes a default. */
#define CLEARTTY_LIMITS_CONFIG_SCHEMA(M) Schema(M, \
    (QUOTA, limits, uint64_t, panes_per_tab_max, 0, 1, CLEARTTY_SPLIT_MAX_PANES, STARTUP), \
    (QUOTA, limits, uint64_t, windows_max, 0, 1, 0, STARTUP), \
    (QUOTA, limits, uint64_t, sessions_max, 0, 1, 0, STARTUP), \
    (QUOTA, limits, uint64_t, tabs_max, 0, 1, 0, STARTUP), \
    (QUOTA, limits, uint64_t, runtime_threads_max, 0, 1, 0, STARTUP), \
    (QUOTA, limits, uint64_t, gpu_storage_bytes_max, 0, 1, 0, STARTUP))
#define CLEARTTY_CURSOR_CONFIG_SCHEMA(M) Schema(M, \
    (INT, cursor, int, style, CLEARTTY_CURSOR_DEFAULT_STYLE, 1, 6, STARTUP), \
    (INT, cursor, int, blink_interval_ms, 500, 0, 60000, LIVE))
#define CLEARTTY_CLIPBOARD_CONFIG_SCHEMA(M) Schema(M, \
    (BOOL, clipboard, bool, osc52_read, false, 0, 1, STARTUP), \
    (BOOL, clipboard, bool, osc52_write, false, 0, 1, STARTUP))
#define CLEARTTY_NOTIFICATIONS_CONFIG_SCHEMA(M) Schema(M, \
    (BOOL, notifications, bool, desktop, false, 0, 1, STARTUP), \
    (TEXT, notifications, vstr, command_finished, 0, 1, 9, STARTUP), \
    (INT, notifications, int, command_min_duration_ms, 5000, 0, CLEARTTY_NOTIFICATION_MAX_DURATION_MS, STARTUP))
#define CLEARTTY_CONFIG_FIELDS(M) \
    Replay(CLEARTTY_FONT_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_RENDERER_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_SURFACE_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_WINDOW_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_APP_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_QUICK_TERMINAL_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_LIMITS_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_CURSOR_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_CLIPBOARD_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_NOTIFICATIONS_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_COLORS_CONFIG_SCHEMA, M) \
    Replay(CLEARTTY_PALETTE_CONFIG_SCHEMA, M)

#endif
