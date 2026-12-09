#ifndef CLEARTTY_CONFIG_H
#define CLEARTTY_CONFIG_H

#include <cleartty/status.h>
#include <cleartty/font_axes.h>
#include <cmeta/data.h>
#include <stdbool.h>
#include <stddef.h>
#include <core/vstr.h>
#include <cleartty/config_schema.h>

#define CLEARTTY_CONFIG_DECLARE(kind, section, type, member, initial, low, high, update) type member;
typedef struct cleartty_font_config { Replay(CLEARTTY_FONT_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_font_config;
typedef struct cleartty_renderer_config { Replay(CLEARTTY_RENDERER_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_renderer_config;
typedef struct cleartty_surface_config { Replay(CLEARTTY_SURFACE_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_surface_config;
typedef struct cleartty_window_config { Replay(CLEARTTY_WINDOW_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_window_config;
typedef struct cleartty_app_config { Replay(CLEARTTY_APP_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_app_config;
typedef struct cleartty_quick_terminal_config { Replay(CLEARTTY_QUICK_TERMINAL_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_quick_terminal_config;
typedef struct cleartty_limits_config { Replay(CLEARTTY_LIMITS_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_limits_config;
typedef struct cleartty_cursor_config { Replay(CLEARTTY_CURSOR_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_cursor_config;
typedef struct cleartty_clipboard_config { Replay(CLEARTTY_CLIPBOARD_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_clipboard_config;
typedef struct cleartty_notifications_config { Replay(CLEARTTY_NOTIFICATIONS_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_notifications_config;
typedef struct cleartty_colors_config { Replay(CLEARTTY_COLORS_CONFIG_SCHEMA, CLEARTTY_CONFIG_DECLARE) } cleartty_colors_config;
typedef cleartty_terminal_palette cleartty_palette_config;
#undef CLEARTTY_CONFIG_DECLARE

typedef struct cleartty_config {
    cleartty_font_config font;
    cleartty_renderer_config renderer;
    cleartty_surface_config surface;
    cleartty_window_config window;
    cleartty_app_config app;
    cleartty_quick_terminal_config quick_terminal;
    cleartty_limits_config limits;
    cleartty_cursor_config cursor;
    cleartty_clipboard_config clipboard;
    cleartty_notifications_config notifications;
    cleartty_colors_config colors;
    cleartty_palette_config palette;
    int generation;
} cleartty_config;

typedef enum cleartty_config_error_kind {
    CLEARTTY_CONFIG_ERROR_NONE = 0,
    CLEARTTY_CONFIG_ERROR_SYNTAX,
    CLEARTTY_CONFIG_ERROR_UNKNOWN_SECTION,
    CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY,
    CLEARTTY_CONFIG_ERROR_INVALID_VALUE,
    CLEARTTY_CONFIG_ERROR_RANGE,
    CLEARTTY_CONFIG_ERROR_REQUIRED,
    CLEARTTY_CONFIG_ERROR_INCLUDE_CYCLE,
    CLEARTTY_CONFIG_ERROR_INCLUDE_LIMIT
} cleartty_config_error_kind;

enum { CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES = 4096 };
/* Initializes schema defaults, with NO font or shell selection. This alone is
 * not a complete application configuration. */
void cleartty_config_defaults(cleartty_config *config);
/* Check all schema QUOTA fields before application admission (no IO/allocation).
 * Zero/out-of-range -> INVALID_DATA and static qualified field name; success
 * and invalid arguments preserve field. Does not reserve runtime resources.
 * Example: check_limits(&config,&field) after loading a source snapshot. */
cleartty_status cleartty_config_check_limits(const cleartty_config *config, vstr *field);
const cmeta_data_desc *cleartty_font_config_data(void);
const cmeta_data_desc *cleartty_renderer_config_data(void);
const cmeta_data_desc *cleartty_surface_config_data(void);
const cmeta_data_desc *cleartty_window_config_data(void);
const cmeta_data_desc *cleartty_app_config_data(void);
const cmeta_data_desc *cleartty_quick_terminal_config_data(void);
const cmeta_data_desc *cleartty_limits_config_data(void);
const cmeta_data_desc *cleartty_cursor_config_data(void);
const cmeta_data_desc *cleartty_clipboard_config_data(void);
const cmeta_data_desc *cleartty_notifications_config_data(void);
const cmeta_data_desc *cleartty_colors_config_data(void);
const cmeta_data_desc *cleartty_palette_config_data(void);
const cmeta_data_desc *cleartty_config_data(void);
/* Validate startup-only fields before a live reload. On INVALID_STATE, field
 * borrows a static qualified field name. Other failures leave field unchanged.
 * This performs no IO and does not mutate either immutable value. */
cleartty_status cleartty_config_check_reload(const cleartty_config *before, const cleartty_config *after, vstr *field);

#endif
