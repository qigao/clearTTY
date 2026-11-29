#ifndef CLEARTTY_LINK_CURRENT_INTERNAL_H
#define CLEARTTY_LINK_CURRENT_INTERNAL_H

#include <cleartty/hyperlink.h>

/* Native admission has validated snapshot/index/output. The caller owns a
 * stable Screen for both the generation test and the exact target lookup.
 * No retained Screen reference and no mutation of the terminal. */
static inline gty_status gty_link_current_owner(const gty_screen *screen,
    const gty_link_snapshot *snapshot, size_t index, bool *out_current) {
    bool current = false;
    gty_status status = GTY_OK;
    if (screen->generation == snapshot->generation) {
        const gty_link_target *target = &snapshot->targets[index];
        char uri[GTY_LINK_MAX_BYTES + 1u];
        size_t length;
        status = gty_screen_copy_hyperlink(screen, target->row, target->col,
            uri, sizeof(uri), &length);
        if (status == GTY_OK) current = vstr_eq(vstr_from_buf(uri, length), target->uri);
    }
    if (status == GTY_OK) *out_current = current;
    return status;
}

#endif
