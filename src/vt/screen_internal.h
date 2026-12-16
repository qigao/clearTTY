#ifndef CLEARTTY_SCREEN_INTERNAL_H
#define CLEARTTY_SCREEN_INTERNAL_H

#include <cleartty/screen.h>
void screen_archive_row(const cleartty_screen *screen, const cleartty_cell *cells,
                        uint32_t count, bool continued);

/* Exclusive Screen owner only; zero permanently follows issuer exhaustion. */
uint64_t screen_issue_row_token(cleartty_screen *screen);
/* Stable Screen access only. Returns a synchronous cell borrow and copied row
 * state in chronological history+live coordinates (alternate grid alone).
 * Invalid arguments/row return INVALID_ARGUMENT; broken wrap metadata INVALID_DATA.
 * Outputs are unchanged on error; caller checks before using either output. */
cleartty_status screen_text_row(const cleartty_screen *screen, uint32_t row,
    const cleartty_cell **out_cells, cleartty_row_state *out_state);

/* Owner-only OSC133 payload dispatch; INVALID_DATA rejects the whole command. */
cleartty_status screen_semantic_osc(cleartty_screen *screen, vstr payload);
bool screen_semantic_valid(const cleartty_screen *screen);
const uint8_t *screen_semantic_row(const cleartty_screen *screen, uint32_t logical_row);
void screen_semantic_erase(cleartty_screen *screen, size_t first, size_t count, bool all);
/* Shared locale-independent selection/navigation classes: space0,text1,punct2. */
unsigned screen_word_class(uint32_t scalar);
/* Owner-only geometric publication; active point is in range. No allocation.
 * Reveal does not change the native VT cursor or turn browse mode on/off. */
void screen_browse_reveal(cleartty_screen *screen);

#endif
