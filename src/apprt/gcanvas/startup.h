#ifndef CLEARTTY_GCANVAS_STARTUP_H
#define CLEARTTY_GCANVAS_STARTUP_H

#include "terminal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct canvas_startup canvas_startup;
struct cleartty_config;
struct cleartty_config_source;

enum { CANVAS_DEFAULT_TAB_LIMIT = 128 };

typedef struct canvas_settings {
    const char *font_file;
    int font_pixels;
    int ligatures;
    canvas_launch launch;
    uint32_t tab_limit;
    int tabs_at_bottom;
    uint32_t pane_limit;
    const char *keybinds_path; /* NULL selects the built-in table. */
    struct cleartty_font *configured_font; /* Borrowed from the INI startup owner. */
    const char *config_path; /* Canonical root INI, borrowed from the startup owner. */
    int mtsdf;
} canvas_settings;

/* Settings borrow a compact startup owner until close. The INI source and all
 * include snapshots are released before returning. Outputs publish together. */
const char *canvas_startup_load(const char *path, canvas_settings *settings,
    canvas_startup **out);
void canvas_startup_close(canvas_startup *startup);
/* Validate that a staged font selection can construct the desktop font chain. */
const char *canvas_startup_check_font(const struct cleartty_config *config, const struct cleartty_config_source *source);

#ifdef __cplusplus
}
#endif

#endif
