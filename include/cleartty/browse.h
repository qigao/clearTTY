#ifndef CLEARTTY_BROWSE_H
#define CLEARTTY_BROWSE_H
#include <cleartty/text_navigation.h>

typedef enum gty_browse_operation {
    GTY_BROWSE_GET, GTY_BROWSE_ENTER, GTY_BROWSE_LEAVE,
    GTY_BROWSE_MOVE, GTY_BROWSE_SEEK, GTY_BROWSE_SELECT, GTY_BROWSE_CLEAR
} gty_browse_operation;

/* Synchronous copied carrier; only fields selected by operation are inputs.
 * MOVE uses motion/count; SEEK uses point; SELECT uses unit. Others ignore the
 * remaining fields. A point is chronological history+live, alternate grid alone.
 * GET does not mutate or wake. ENTER/LEAVE are idempotent; LEAVE clears selection
 * only when exiting active mode. MOVE/SEEK/SELECT/CLEAR require active mode.
 * SELECT immediately selects the current owner and extends on subsequent moves.
 * CLEAR stops selection while retaining mode; MOVE/SEEK without ongoing selection
 * clear a previous pointer/search range. No request owns/borrows terminal text. */
typedef struct gty_browse_request {
    gty_browse_operation operation;
    gty_text_motion motion;
    uint32_t count;
    gty_text_point point;
    gty_selection_unit unit;
} gty_browse_request;

typedef struct gty_browse_state {
    gty_browse_cursor cursor;
    bool selecting;
    gty_selection_unit unit; /* CHARACTER when not selecting. */
} gty_browse_state;

/* Shape-only admission shared by controller and native owner. Screen coordinates
 * and active-mode state are validated by the locked owner, never guessed here. */
static inline bool gty_browse_request_valid(const gty_browse_request *request) {
    if (request == NULL || (unsigned)request->operation > GTY_BROWSE_CLEAR) return false;
    if (request->operation == GTY_BROWSE_MOVE)
        return (unsigned)request->motion < GTY_TEXT_MOTION_COUNT && request->count != 0u && request->count <= GTY_TEXT_MAX_COUNT;
    if (request->operation == GTY_BROWSE_SELECT)
        return (unsigned)request->unit <= GTY_SELECT_RECTANGLE;
    return true;
}
#endif
