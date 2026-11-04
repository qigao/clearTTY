#ifndef CLEARTTY_PALETTE_H
#define CLEARTTY_PALETTE_H

#include <cleartty/actions.h>

enum { GTY_PALETTE_MAX_COMMANDS = 39, GTY_PALETTE_MAX_QUERY_SCALARS = 128,
       GTY_PALETTE_MAX_QUERY_BYTES = GTY_PALETTE_MAX_QUERY_SCALARS * 4 };
typedef struct gty_palette_command {
    gty_action action;
    const char *label; /* Immutable UTF-8, process lifetime. */
} gty_palette_command;
typedef struct gty_palette_result {
    const gty_palette_command *commands[GTY_PALETTE_MAX_COMMANDS];
    size_t count;
} gty_palette_result;

/* Mask of commands implemented in the palette catalogue, not all action IDs.
 * Caller intersects this with current host/runtime availability. */
uint64_t gty_palette_actions(void);
/* Synchronous query borrow, no allocation. All whitespace-delimited tokens must
 * occur in the label or reflected action name; ASCII matching ignores case,
 * other UTF-8 bytes match literally. Empty/whitespace query lists all available
 * commands in stable catalogue order. Max 128 scalars/512 bytes; invalid UTF-8
 * or non-whitespace controls fail. Errors preserve output. Result entries borrow
 * immutable process-lifetime catalogue data and retain no query/context pointer.
 * Example: "scroll UP", mask(scroll_line_up) -> one command. The GUI rechecks
 * current availability before dispatch; a result is not permission to execute. */
gty_status gty_palette_filter(vstr query, uint64_t available, gty_palette_result *out_result);

#endif
