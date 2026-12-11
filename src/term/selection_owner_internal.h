#ifndef CLEARTTY_SELECTION_OWNER_INTERNAL_H
#define CLEARTTY_SELECTION_OWNER_INTERNAL_H

#include <cleartty/render_state.h>

/* One zero-initialized selection state per native TermIO. All operations
 * require exclusive Screen access: Windows terminal lock or POSIX I/O owner.
 * Completed ranges retain every selected row token, not just endpoints. */
typedef struct selection_owner {
    cleartty_selection selection;
    uint32_t selection_anchor_row, selection_anchor_col;
    uint64_t selection_anchor_token;
    bool selection_dragging, selection_moved;
    bool selection_browsing; /* Existing anchor/unit/range; mode truth is Screen. */
    cleartty_selection_unit selection_unit;
    /* Snapshot of every selected row, never just the endpoints. The terminal owner
     * owns this cache along with selection; no reader/GUI operation allocates. */
    uint64_t selection_row_tokens[CLEARTTY_HISTORY_MAX_ROWS + CLEARTTY_MAX_SCREEN_ROWS];
    uint32_t selection_row_count;
    bool selection_alternate;
} selection_owner;

uint32_t selection_view_top(const cleartty_screen *screen);
void selection_owner_forget(selection_owner *owner);
cleartty_selection selection_owner_projection(const selection_owner *owner, const cleartty_screen *screen);
cleartty_status selection_owner_remember(selection_owner *owner, const cleartty_screen *screen);
void selection_owner_revalidate(selection_owner *owner, cleartty_screen *screen);
cleartty_status selection_owner_begin(selection_owner *owner, cleartty_screen *screen,
    uint32_t row, uint32_t col, cleartty_selection_unit unit, bool *out_repaint);
cleartty_status selection_owner_extend(selection_owner *owner, cleartty_screen *screen,
    int64_t scroll_rows, uint32_t row, uint32_t col, bool finish, bool strict,
    bool *out_dragging, bool *out_repaint);
cleartty_status selection_owner_end(selection_owner *owner, const cleartty_screen *screen);
bool selection_owner_clear(selection_owner *owner, cleartty_screen *screen, bool *out_cleared);
cleartty_status selection_owner_copy(const selection_owner *owner, const cleartty_screen *screen,
    bool selection_only, char *destination, size_t capacity, size_t *out_length);
/* Apply only to a successful, non-held, matching render snapshot. */
void selection_owner_overlay(const selection_owner *owner, const cleartty_screen *screen,
    cleartty_render_state *render_state);

#endif
