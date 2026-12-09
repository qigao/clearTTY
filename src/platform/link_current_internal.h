#ifndef CLEARTTY_LINK_CURRENT_INTERNAL_H
#define CLEARTTY_LINK_CURRENT_INTERNAL_H

#include <cleartty/hyperlink.h>

/* Native admission has validated snapshot/index/output. The caller owns a
 * stable Screen for both the generation test and the exact target lookup.
 * No retained Screen reference and no mutation of the terminal. */
static inline cleartty_status link_current_owner(const cleartty_screen *screen,
    const cleartty_link_snapshot *snapshot, size_t index, bool *out_current) {
    bool current = false;
    cleartty_status status = CLEARTTY_OK;
    if (screen->generation == snapshot->generation) {
        const cleartty_link_target *target = &snapshot->targets[index];
        char uri[CLEARTTY_LINK_MAX_BYTES + 1u];
        size_t length;
        status = cleartty_screen_copy_hyperlink(screen, target->row, target->col,
            uri, sizeof(uri), &length);
        if (status == CLEARTTY_OK) current = vstr_eq(vstr_from_buf(uri, length), target->uri);
    }
    if (status == CLEARTTY_OK) *out_current = current;
    return status;
}

#endif
