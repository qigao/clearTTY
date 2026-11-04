#ifndef CLEARTTY_TEXT_NAVIGATION_H
#define CLEARTTY_TEXT_NAVIGATION_H
#include <cleartty/screen.h>

typedef enum gty_text_motion {
    GTY_TEXT_LEFT, GTY_TEXT_RIGHT, GTY_TEXT_UP, GTY_TEXT_DOWN,
    GTY_TEXT_LINE_FIRST, GTY_TEXT_LINE_LAST, GTY_TEXT_FIRST_NONBLANK,
    GTY_TEXT_WORD_NEXT, GTY_TEXT_WORD_PREVIOUS, GTY_TEXT_WORD_END,
    GTY_TEXT_BIG_WORD_NEXT, GTY_TEXT_BIG_WORD_PREVIOUS, GTY_TEXT_BIG_WORD_END,
    GTY_TEXT_VIEW_HIGH, GTY_TEXT_VIEW_MIDDLE, GTY_TEXT_VIEW_LOW,
    GTY_TEXT_PAGE_UP, GTY_TEXT_PAGE_DOWN, GTY_TEXT_HALF_PAGE_UP, GTY_TEXT_HALF_PAGE_DOWN,
    GTY_TEXT_HISTORY_FIRST, GTY_TEXT_HISTORY_LAST,
    GTY_TEXT_MOTION_COUNT
} gty_text_motion;

enum { GTY_TEXT_MAX_COUNT = 65535 };
/* Exclusive stable Screen/lock, no allocation/mutation/borrow after return.
 * Origin addresses a logical retained history+live cell, or alternate grid only.
 * Count1..65535; preferred_col<cols applies to vertical/page movement. Relative
 * motion clamps without wrap. View/history jumps ignore count. Returned point
 * is a whole owner, including when origin/target is a continuation or excluded
 * soft-wrap padding. Hard-row padding is addressable; word scans exclude it.
 * LINE_* and FIRST_NONBLANK address the entire soft-linked logical line.
 * Word classes match existing terminal selection; punctuation is one owner,
 * BIG_WORD groups nonspaces. Hard breaks end runs, but w/b/e can seek across
 * rows. INVALID_ARGUMENT for bad pointers/point/motion/count/preferred column;
 * INVALID_STATE for broken Screen geometry; INVALID_DATA for malformed visited
 * rows/glyphs. Error leaves output intact. Coordinates expire on mutation.
 * Example: text_move(&s,p,GTY_TEXT_WORD_NEXT,1,p.col,&next). */
gty_status gty_screen_text_move(const gty_screen *screen, gty_text_point origin,
    gty_text_motion motion, uint32_t count, uint32_t preferred_col, gty_text_point *out);

/* Same ownership/error/output contract. CHARACTER/RECTANGLE reuse existing
 * logical selection; WORD expands endpoints across soft rows using the shared
 * word policy; LINE expands soft-linked logical lines. Inclusive whole-glyph
 * range, suitable for copy_logical_lines. Empty hard-row padding remains grid
 * padding (copy can be empty); no text is invented. Example: text_select(&s,a,p,
 * GTY_SELECT_WORD,&range). Requires a valid selection unit, no active-mode flag. */
gty_status gty_screen_text_select(const gty_screen *screen, gty_text_point anchor,
    gty_text_point extent, gty_selection_unit unit, gty_selection *out);

/* Exclusive stable Screen/terminal lock; no allocation or retained borrow.
 * get returns a copied whole-owner point; inactive state is all zero. Invalid
 * geometry/active coordinates => INVALID_STATE, malformed glyph => INVALID_DATA,
 * NULL/uninitialized => INVALID_ARGUMENT. Outputs/state unchanged on error.
 * set(true) enters at the native position within the viewport, even if VT hides
 * its cursor (deferred wrap uses last cell),
 * or col0 of the bottom visible row when native cursor is outside the viewport.
 * Idempotent enter/exit. Exit clears only browse state, retaining viewport.
 * move/seek require active mode (INVALID_STATE otherwise); move shares text_move
 * count/motion errors. seek requires an in-range logical cell and updates the
 * desired column. Move/seek reveal the point and release synchronized output.
 * Vertical/page moves retain preferred_col; other moves set it to the owner col.
 * Native VT cursor/DSR remain unchanged. Reset, bank switch and normal history
 * eviction retain active mode; Screen alone maps coordinates. Resize copies an
 * independent value; there is no source lifetime obligation after return.
 * Example: browse_set(&s,true); browse_move(&s,GTY_TEXT_UP,1); browse_get(&s,&c).
 * This model does not itself intercept shell input or enable a GUI shortcut. */
gty_status gty_screen_browse_get(const gty_screen *screen, gty_browse_cursor *out);
gty_status gty_screen_browse_set(gty_screen *screen, bool active);
gty_status gty_screen_browse_move(gty_screen *screen, gty_text_motion motion, uint32_t count);
gty_status gty_screen_browse_seek(gty_screen *screen, gty_text_point point);
#endif
