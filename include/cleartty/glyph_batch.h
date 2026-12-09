#ifndef CLEARTTY_GLYPH_BATCH_H
#define CLEARTTY_GLYPH_BATCH_H

#include <cleartty/render.h>
#include <cleartty/font_families.h>

/* The same bounded immutable atlas set used by the terminal's existing
 * renderer. One bit per RGBA8 slot; clear bits are R8 coverage. All slots
 * share the declared dimensions. Paint tape borrows only during validation. */
typedef struct cleartty_glyph_layout {
    uint32_t cols, rows;
    uint32_t cell_width, cell_height;
    uint32_t atlas_width, atlas_height;
    size_t atlas_count;
    uint32_t rgba_mask;
    const cleartty_paint_instruction *paints;
    uint32_t paint_count;
} cleartty_glyph_layout;

#define CLEARTTY_GLYPH_PAINT_WORK_LIMIT (UINT64_C(256) * 1024u * 1024u)

/* Admit the complete shaped batch before recording or uploading it. No
 * allocation, pixel expansion, text reshaping or callbacks. Preserve the
 * original layered-color/paint-tape validation and aggregate work budget.
 * On failure out_paint_work is unchanged. */
cleartty_status cleartty_glyph_batch_validate(const cleartty_glyph_layout *layout,
    const cleartty_cell_text *cells, size_t count, uint64_t *out_paint_work);

typedef struct cleartty_glyph_rect {
    int32_t x, y;
    uint32_t width, height;
} cleartty_glyph_rect;

/* For a cell from an already admitted batch and its unchanged layout,
 * compute top-left pixel geometry matching the native text vertex shader.
 * Bearings may extend outside the owning cell; clipping belongs to the
 * selected render target. Scaled glyphs use the encoded destination extent.
 * Layered/paint glyphs retain the extent of one plane. Source rectangle,
 * atlas identity, color and paint semantics remain in the original cell. */
cleartty_glyph_rect cleartty_glyph_destination(const cleartty_glyph_layout *layout,
    const cleartty_cell_text *cell);

#endif
