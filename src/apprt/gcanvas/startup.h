#ifndef CLEARTTY_GCANVAS_STARTUP_H
#define CLEARTTY_GCANVAS_STARTUP_H

#include "terminal.h"
#include <cleartty/terminal_colors.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct canvas_startup canvas_startup;
struct cleartty_config;
struct cleartty_config_source;

enum { CANVAS_DEFAULT_TAB_LIMIT = 128, CANVAS_DEFAULT_WINDOW_LIMIT = 10 };

typedef struct canvas_theme {
    cleartty_terminal_colors dark, light;
    bool follows_system;
} canvas_theme;

static inline const cleartty_terminal_colors *canvas_theme_colors(const canvas_theme *theme, bool system_dark) {
    return theme->follows_system && !system_dark ? &theme->light : &theme->dark;
}

typedef struct canvas_settings {
    const char *font_file;
    int font_pixels;
    int ligatures;
    canvas_launch launch;
    uint32_t tab_limit;
    int tabs_at_bottom;
    bool inherit_directory;
    int resize_wait_ms; /* INI sessions only, including explicit zero. */
    uint32_t pane_limit;
    const char *keybinds_path; /* NULL selects the built-in table. */
    struct cleartty_font *configured_font; /* Borrowed from the INI startup owner. */
    const char *config_path; /* Canonical root INI, borrowed from the startup owner. */
    int mtsdf;
    uint64_t window_limit;
    const canvas_theme *theme; /* Borrowed from the INI startup owner. */
} canvas_settings;

/* Settings borrow a compact startup owner until close. The INI source and all
 * include snapshots are released before returning. Outputs publish together. */
const char *canvas_startup_load(const char *path, canvas_settings *settings,
    canvas_startup **out);
void canvas_startup_close(canvas_startup *startup);
void canvas_startup_theme(const struct cleartty_config *config, const struct cleartty_config_source *source,
    canvas_theme *out);
bool canvas_system_theme(bool *out_dark);
/* Open a staged desktop font chain. The caller releases it with canvas_font_close. */
const char *canvas_startup_open_font(const struct cleartty_config *config,
    const struct cleartty_config_source *source, struct cleartty_font **out);

#ifdef __cplusplus
}
#endif

#endif
