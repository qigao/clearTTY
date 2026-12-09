#ifndef CLEARTTY_BROWSE_H
#define CLEARTTY_BROWSE_H
#include <cleartty/text_navigation.h>

typedef enum cleartty_browse_operation {
    CLEARTTY_BROWSE_GET, CLEARTTY_BROWSE_ENTER, CLEARTTY_BROWSE_LEAVE,
    CLEARTTY_BROWSE_MOVE, CLEARTTY_BROWSE_SEEK, CLEARTTY_BROWSE_SELECT, CLEARTTY_BROWSE_CLEAR
} cleartty_browse_operation;

/* Synchronous copied carrier; only fields selected by operation are inputs.
 * MOVE uses motion/count; SEEK uses point; SELECT uses unit. Others ignore the
 * remaining fields. A point is chronological history+live, alternate grid alone.
 * GET does not mutate or wake. ENTER/LEAVE are idempotent; LEAVE clears selection
 * only when exiting active mode. MOVE/SEEK/SELECT/CLEAR require active mode.
 * SELECT immediately selects the current owner and extends on subsequent moves.
 * CLEAR stops selection while retaining mode; MOVE/SEEK without ongoing selection
 * clear a previous pointer/search range. No request owns/borrows terminal text. */
typedef struct cleartty_browse_request {
    cleartty_browse_operation operation;
    cleartty_text_motion motion;
    uint32_t count;
    cleartty_text_point point;
    cleartty_selection_unit unit;
} cleartty_browse_request;

typedef struct cleartty_browse_state {
    cleartty_browse_cursor cursor;
    bool selecting;
    cleartty_selection_unit unit; /* CHARACTER when not selecting. */
} cleartty_browse_state;

/* Shape-only admission shared by controller and native owner. Screen coordinates
 * and active-mode state are validated by the locked owner, never guessed here. */
static inline bool cleartty_browse_request_valid(const cleartty_browse_request *request) {
    if (request == NULL || (unsigned)request->operation > CLEARTTY_BROWSE_CLEAR) return false;
    if (request->operation == CLEARTTY_BROWSE_MOVE)
        return (unsigned)request->motion < CLEARTTY_TEXT_MOTION_COUNT && request->count != 0u && request->count <= CLEARTTY_TEXT_MAX_COUNT;
    if (request->operation == CLEARTTY_BROWSE_SELECT)
        return (unsigned)request->unit <= CLEARTTY_SELECT_RECTANGLE;
    return true;
}
#endif
