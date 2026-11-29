#ifndef CLEARTTY_PREEDIT_OWNER_INTERNAL_H
#define CLEARTTY_PREEDIT_OWNER_INTERNAL_H

#include <cleartty/preedit.h>

/* Native terminal owner has exclusive access to the Screen and composition.
 * These functions share the whole-owner cursor and snapshot policy. They
 * perform no platform input translation or native IME calls. */
gty_status gty_preedit_owner_cursor(const gty_preedit *preedit, const gty_screen *screen,
    uint32_t *out_row, uint32_t *out_col);
/* Call only after a successful source snapshot sync and selection overlay.
 * Held output, history view and browse mode suppress the composition. */
gty_status gty_preedit_owner_overlay(const gty_preedit *preedit, const gty_screen *screen,
    gty_render_state *state, size_t *out_rows);

#endif
