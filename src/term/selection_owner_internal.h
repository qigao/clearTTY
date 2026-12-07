#ifndef CLEARTTY_SELECTION_OWNER_INTERNAL_H
#define CLEARTTY_SELECTION_OWNER_INTERNAL_H

#include <cleartty/render_state.h>

/* One zero-initialized selection state per native TermIO. All operations
 * require exclusive Screen access: Windows terminal lock or POSIX I/O owner.
 * Completed ranges retain every selected row token, not just endpoints. */
typedef struct gty_selection_owner {
    gty_selection selection;
    uint32_t selection_anchor_row, selection_anchor_col;
    bool selection_dragging, selection_moved;
    bool selection_browsing; /* Existing anchor/unit/range; mode truth is Screen. */
    gty_selection_unit selection_unit;
    /* Snapshot of every selected row, never just the endpoints. The terminal owner
     * owns this cache along with selection; no reader/GUI operation allocates. */
    uint64_t selection_row_tokens[GTY_HISTORY_MAX_ROWS + GTY_MAX_SCREEN_ROWS];
    uint32_t selection_row_count;
    bool selection_alternate;
} gty_selection_owner;

uint32_t gty_selection_view_top(const gty_screen *screen);
void gty_selection_owner_forget(gty_selection_owner *owner);
gty_selection gty_selection_owner_projection(const gty_selection_owner *owner, const gty_screen *screen);
gty_status gty_selection_owner_remember(gty_selection_owner *owner, const gty_screen *screen);
void gty_selection_owner_revalidate(gty_selection_owner *owner, gty_screen *screen);
gty_status gty_selection_owner_begin(gty_selection_owner *owner, gty_screen *screen,
    uint32_t row, uint32_t col, gty_selection_unit unit, bool *out_repaint);
gty_status gty_selection_owner_extend(gty_selection_owner *owner, gty_screen *screen,
    int64_t scroll_rows, uint32_t row, uint32_t col, bool finish, bool strict,
    bool *out_dragging, bool *out_repaint);
gty_status gty_selection_owner_end(gty_selection_owner *owner, const gty_screen *screen);
bool gty_selection_owner_clear(gty_selection_owner *owner, gty_screen *screen, bool *out_cleared);
gty_status gty_selection_owner_copy(const gty_selection_owner *owner, const gty_screen *screen,
    bool selection_only, char *destination, size_t capacity, size_t *out_length);
/* Apply only to a successful, non-held, matching render snapshot. */
void gty_selection_owner_overlay(const gty_selection_owner *owner, const gty_screen *screen,
    gty_render_state *render_state);

#endif
