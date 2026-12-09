#ifndef CLEARTTY_PREEDIT_H
#define CLEARTTY_PREEDIT_H
#include <cleartty/render_state.h>
#include <core/vstr.h>

enum { CLEARTTY_PREEDIT_MAX_UNITS = 256, CLEARTTY_PREEDIT_MAX_BYTES = 1024,
       CLEARTTY_PREEDIT_MAX_CELLS = CLEARTTY_PREEDIT_MAX_UNITS * 2 };
typedef struct cleartty_preedit cleartty_preedit;
/* Exclusive owner. Required allocator is copied for metadata and both bounded
 * Screen/grapheme workspaces; context/code survive destroy. First failure
 * propagates with NULL output and complete partial cleanup. No substitution.
 * Destroy accepts NULL; no borrowed input is retained. Example:
 * create(cleartty_heap_allocator(),&preedit); destroy(preedit). */
cleartty_status cleartty_preedit_create(stl_allocator allocator, cleartty_preedit **out);
void cleartty_preedit_destroy(cleartty_preedit *preedit);
/* UTF-8 plus one IMM attribute0..5 per UTF-16 unit, <=256 units/1024 bytes.
 * caret is a UTF-16-unit boundary. Empty text/units0/caret0 clears. Controls,
 * malformed Unicode, mismatched lengths/attributes or split surrogates fail
 * INVALID_DATA; capacity errors propagate. Errors preserve published content.
 * No allocation. Example: "ab", {0,1}, units2, caret1. */
cleartty_status cleartty_preedit_update(cleartty_preedit *preedit, vstr text,
    const uint8_t *attributes, size_t units, size_t caret);
/* Checked layout with whole-cluster wraps and upward placement at the bottom.
 * Anchor is a whole-owner live cursor. Empty returns the anchor. Errors leave
 * outputs unchanged; an unplaceable composition returns CAPACITY_EXCEEDED. */
cleartty_status cleartty_preedit_cursor(const cleartty_preedit *preedit, uint32_t rows, uint32_t cols,
    uint32_t anchor_row, uint32_t anchor_col, uint32_t *out_row, uint32_t *out_col);
/* Applies to an independent snapshot; sync restores previous preedit rows before
 * reapplying. No source mutation/allocation. Imports original clusters and marks
 * affected rows dirty; caret becomes steady bar. Output is touched row count.
 * Requires preedit and state exclusive/stable; import failure is terminal for
 * this snapshot (discard it), without changing the preedit model. */
cleartty_status cleartty_preedit_apply(const cleartty_preedit *preedit, cleartty_render_state *state, size_t *out_rows);
#endif
