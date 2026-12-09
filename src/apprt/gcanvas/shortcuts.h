#ifndef CLEARTTY_GCANVAS_SHORTCUTS_H
#define CLEARTTY_GCANVAS_SHORTCUTS_H

#include <cleartty/status.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct canvas_shortcuts canvas_shortcuts;

typedef struct canvas_key_result {
    bool handled;
    int action; /* cleartty_action */
    char literal;
} canvas_key_result;

/* Read a bounded .ini or legacy .keys file. NULL selects the defaults.
 * The controller owns the compiled table and keeps no file or path borrow. */
cleartty_status canvas_shortcuts_open(const char *path, canvas_shortcuts **out);
void canvas_shortcuts_close(canvas_shortcuts *shortcuts);
void canvas_shortcuts_cancel(canvas_shortcuts *shortcuts);
/* Uses the shared input controller's key and modifier codes. If the physical
 * chord is unbound, a nonzero layout alias can match a binding. No desktop
 * action runs until the prefix state and result have committed. */
cleartty_status canvas_shortcuts_key(canvas_shortcuts *shortcuts, uint32_t key,
    uint32_t mods, uint32_t layout_alias, canvas_key_result *out);

#ifdef __cplusplus
}
#endif

#endif
