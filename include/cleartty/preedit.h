#ifndef CLEARTTY_PREEDIT_H
#define CLEARTTY_PREEDIT_H
#include <cleartty/render_state.h>
#include <core/vstr.h>

enum { GTY_PREEDIT_MAX_UNITS = 256, GTY_PREEDIT_MAX_BYTES = 1024,
       GTY_PREEDIT_MAX_CELLS = GTY_PREEDIT_MAX_UNITS * 2 };
typedef struct gty_preedit gty_preedit;
/* Exclusive owner. Required allocator is copied for metadata and both bounded
 * Screen/grapheme workspaces; context/code survive destroy. First failure
 * propagates with NULL output and complete partial cleanup. No substitution.
 * Destroy accepts NULL; no borrowed input is retained. Example:
 * create(gty_heap_allocator(),&preedit); destroy(preedit). */
gty_status gty_preedit_create(stl_allocator allocator, gty_preedit **out);
void gty_preedit_destroy(gty_preedit *preedit);
/* UTF-8 plus one IMM attribute0..5 per UTF-16 unit, <=256 units/1024 bytes.
 * caret is a UTF-16-unit boundary. Empty text/units0/caret0 clears. Controls,
 * malformed Unicode, mismatched lengths/attributes or split surrogates fail
 * INVALID_DATA; capacity errors propagate. Errors preserve published content.
 * No allocation. Example: "ab", {0,1}, units2, caret1. */
gty_status gty_preedit_update(gty_preedit *preedit, vstr text,
    const uint8_t *attributes, size_t units, size_t caret);
/* Checked layout with whole-cluster wraps and upward placement at the bottom.
 * Anchor is a whole-owner live cursor. Empty returns the anchor. Errors leave
 * outputs unchanged; an unplaceable composition returns CAPACITY_EXCEEDED. */
gty_status gty_preedit_cursor(const gty_preedit *preedit, uint32_t rows, uint32_t cols,
    uint32_t anchor_row, uint32_t anchor_col, uint32_t *out_row, uint32_t *out_col);
/* Applies to an independent snapshot; sync restores previous preedit rows before
 * reapplying. No source mutation/allocation. Imports original clusters and marks
 * affected rows dirty; caret becomes steady bar. Output is touched row count.
 * Requires preedit and state exclusive/stable; import failure is terminal for
 * this snapshot (discard it), without changing the preedit model. */
gty_status gty_preedit_apply(const gty_preedit *preedit, gty_render_state *state, size_t *out_rows);
#endif
