#ifndef CLEARTTY_SCREEN_INTERNAL_H
#define CLEARTTY_SCREEN_INTERNAL_H

#include <cleartty/screen.h>

/* Exclusive Screen owner only; zero permanently follows issuer exhaustion. */
uint64_t gty_screen_issue_row_token(gty_screen *screen);
/* Stable Screen access only. Returns a synchronous cell borrow and copied row
 * state in chronological history+live coordinates (alternate grid alone).
 * Invalid arguments/row return INVALID_ARGUMENT; broken wrap metadata INVALID_DATA.
 * Outputs are unchanged on error; caller checks before using either output. */
gty_status gty_screen_text_row(const gty_screen *screen, uint32_t row,
    const gty_cell **out_cells, gty_row_state *out_state);

/* Owner-only OSC133 payload dispatch; INVALID_DATA rejects the whole command. */
gty_status gty_screen_semantic_osc(gty_screen *screen, vstr payload);
bool gty_screen_semantic_valid(const gty_screen *screen);
const uint8_t *gty_screen_semantic_row(const gty_screen *screen, uint32_t logical_row);
void gty_screen_semantic_erase(gty_screen *screen, size_t first, size_t count, bool all);
/* Shared locale-independent selection/navigation classes: space0,text1,punct2. */
unsigned gty_screen_word_class(uint32_t scalar);
/* Owner-only geometric publication; active point is in range. No allocation.
 * Reveal does not change the native VT cursor or turn browse mode on/off. */
void gty_screen_browse_reveal(gty_screen *screen);

#endif
