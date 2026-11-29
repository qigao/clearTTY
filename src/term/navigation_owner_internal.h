#ifndef CLEARTTY_NAVIGATION_OWNER_INTERNAL_H
#define CLEARTTY_NAVIGATION_OWNER_INTERNAL_H

#include <cleartty/termio.h>
#include "selection_owner_internal.h"

/* Decode the bounded query before entering the native owner. The decoded
 * array is borrowed synchronously by find, never retained. */
gty_status gty_navigation_decode(vstr query, uint32_t scalars[GTY_SEARCH_MAX_CODEPOINTS],
    size_t *out_length);
/* Exclusive access to initialized Screen and its single selection owner.
 * Native code supplies lifecycle, locking, ACK and wake publication. */
gty_status gty_navigation_find(gty_selection_owner *owner, gty_screen *screen,
    const uint32_t *scalars, size_t length, bool regex, bool backwards, bool restart,
    gty_search_match *out_match);
gty_status gty_navigation_shell_action(gty_selection_owner *owner, gty_screen *screen,
    bool output, bool backwards, bool *out_changed);
gty_status gty_navigation_browse(gty_selection_owner *owner, gty_screen *screen,
    const gty_browse_request *request, gty_browse_state *out);
gty_status gty_navigation_regex_capture(stl_allocator allocator, const gty_screen *screen,
    uint64_t namespace_id, gty_regex_capture_request *request);
gty_status gty_navigation_regex_current(const gty_screen *screen, uint64_t namespace_id,
    gty_regex_current_request *request);
#endif
