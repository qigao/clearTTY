#ifndef CLEARTTY_NAVIGATION_OWNER_INTERNAL_H
#define CLEARTTY_NAVIGATION_OWNER_INTERNAL_H

#include <cleartty/termio.h>
#include "selection_owner_internal.h"

/* Decode the bounded query before entering the native owner. The decoded
 * array is borrowed synchronously by find, never retained. */
cleartty_status navigation_decode(vstr query, uint32_t scalars[CLEARTTY_SEARCH_MAX_CODEPOINTS],
    size_t *out_length);
/* Exclusive access to initialized Screen and its single selection owner.
 * Native code supplies lifecycle, locking, ACK and wake publication. */
cleartty_status navigation_find(selection_owner *owner, cleartty_screen *screen,
    const uint32_t *scalars, size_t length, bool regex, bool backwards, bool restart,
    cleartty_search_match *out_match);
cleartty_status navigation_shell_action(selection_owner *owner, cleartty_screen *screen,
    bool output, bool backwards, bool *out_changed);
cleartty_status navigation_browse(selection_owner *owner, cleartty_screen *screen,
    const cleartty_browse_request *request, cleartty_browse_state *out);
cleartty_status navigation_regex_capture(stl_allocator allocator, const cleartty_screen *screen,
    uint64_t namespace_id, cleartty_regex_capture_request *request);
cleartty_status navigation_regex_current(const cleartty_screen *screen, uint64_t namespace_id,
    cleartty_regex_current_request *request);
#endif
