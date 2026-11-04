#ifndef CLEARTTY_RENDER_THEME_H
#define CLEARTTY_RENDER_THEME_H
#include <cleartty/terminal_colors.h>
#include <stddef.h>

typedef struct gty_termio gty_termio;
/* Value-only policy with a synchronous borrowed array, not a retained owner.
 * count==0/sources==NULL means no theme update (colors then unused). Otherwise
 * all entries are distinct initialized IOs pinned by the controller through
 * request ACK/quiescence, including every visible pane and any hidden Sessions.
 * The array extent is count pointers; its selected allocation is bounded by the
 * owning window's admitted Session topology. No IO or view escapes execution. */
typedef struct gty_render_theme {
    gty_terminal_colors colors;
    gty_termio *const *sources;
    size_t count;
} gty_render_theme;
#endif
