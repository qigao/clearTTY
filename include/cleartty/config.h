#ifndef CLEARTTY_CONFIG_H
#define CLEARTTY_CONFIG_H

#include <cleartty/status.h>
#include <cleartty/font_axes.h>
#include <cmeta/data.h>
#include <stdbool.h>
#include <stddef.h>
#include <core/vstr.h>
#include <cleartty/config_schema.h>

#define GTY_CONFIG_DECLARE(kind, section, type, member, initial, low, high, update) type member;
typedef struct gty_font_config { Replay(GTY_FONT_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_font_config;
typedef struct gty_renderer_config { Replay(GTY_RENDERER_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_renderer_config;
typedef struct gty_surface_config { Replay(GTY_SURFACE_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_surface_config;
typedef struct gty_window_config { Replay(GTY_WINDOW_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_window_config;
typedef struct gty_app_config { Replay(GTY_APP_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_app_config;
typedef struct gty_quick_terminal_config { Replay(GTY_QUICK_TERMINAL_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_quick_terminal_config;
typedef struct gty_limits_config { Replay(GTY_LIMITS_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_limits_config;
typedef struct gty_cursor_config { Replay(GTY_CURSOR_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_cursor_config;
typedef struct gty_clipboard_config { Replay(GTY_CLIPBOARD_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_clipboard_config;
typedef struct gty_notifications_config { Replay(GTY_NOTIFICATIONS_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_notifications_config;
typedef struct gty_colors_config { Replay(GTY_COLORS_CONFIG_SCHEMA, GTY_CONFIG_DECLARE) } gty_colors_config;
typedef gty_terminal_palette gty_palette_config;
#undef GTY_CONFIG_DECLARE

typedef struct gty_config {
    gty_font_config font;
    gty_renderer_config renderer;
    gty_surface_config surface;
    gty_window_config window;
    gty_app_config app;
    gty_quick_terminal_config quick_terminal;
    gty_limits_config limits;
    gty_cursor_config cursor;
    gty_clipboard_config clipboard;
    gty_notifications_config notifications;
    gty_colors_config colors;
    gty_palette_config palette;
    int generation;
} gty_config;

typedef enum gty_config_error_kind {
    GTY_CONFIG_ERROR_NONE = 0,
    GTY_CONFIG_ERROR_SYNTAX,
    GTY_CONFIG_ERROR_UNKNOWN_SECTION,
    GTY_CONFIG_ERROR_UNKNOWN_KEY,
    GTY_CONFIG_ERROR_INVALID_VALUE,
    GTY_CONFIG_ERROR_RANGE,
    GTY_CONFIG_ERROR_REQUIRED,
    GTY_CONFIG_ERROR_INCLUDE_CYCLE,
    GTY_CONFIG_ERROR_INCLUDE_LIMIT
} gty_config_error_kind;

enum { GTY_CONFIG_MAX_FONT_SOURCE_BYTES = 4096 };
/* Initializes schema defaults, with NO font or shell selection. This alone is
 * not a complete application configuration. */
void gty_config_defaults(gty_config *config);
/* Check all schema QUOTA fields before application admission (no IO/allocation).
 * Zero/out-of-range -> INVALID_DATA and static qualified field name; success
 * and invalid arguments preserve field. Does not reserve runtime resources.
 * Example: check_limits(&config,&field) after loading a source snapshot. */
gty_status gty_config_check_limits(const gty_config *config, vstr *field);
const cmeta_data_desc *gty_font_config_data(void);
const cmeta_data_desc *gty_renderer_config_data(void);
const cmeta_data_desc *gty_surface_config_data(void);
const cmeta_data_desc *gty_window_config_data(void);
const cmeta_data_desc *gty_app_config_data(void);
const cmeta_data_desc *gty_quick_terminal_config_data(void);
const cmeta_data_desc *gty_limits_config_data(void);
const cmeta_data_desc *gty_cursor_config_data(void);
const cmeta_data_desc *gty_clipboard_config_data(void);
const cmeta_data_desc *gty_notifications_config_data(void);
const cmeta_data_desc *gty_colors_config_data(void);
const cmeta_data_desc *gty_palette_config_data(void);
const cmeta_data_desc *gty_config_data(void);
/* Validate startup-only fields before a live reload. On INVALID_STATE, field
 * borrows a static qualified field name. Other failures leave field unchanged.
 * This performs no IO and does not mutate either immutable value. */
gty_status gty_config_check_reload(const gty_config *before, const gty_config *after, vstr *field);

#endif
