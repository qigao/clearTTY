#include <cleartty/glyph_batch.h>
#include <cleartty/render_scene.h>

cleartty_status cleartty_glyph_batch_validate(const cleartty_glyph_layout *layout,
    const cleartty_cell_text *cells, size_t count, uint64_t *out_paint_work) {
    if (layout == NULL || out_paint_work == NULL ||
        layout->cols == 0u || layout->cols > 4096u ||
        layout->rows == 0u || layout->rows > 4096u ||
        layout->cell_width == 0u || layout->cell_width > 4096u ||
        layout->cell_height == 0u || layout->cell_height > 4096u ||
        layout->atlas_width == 0u || layout->atlas_width > 4096u ||
        layout->atlas_height == 0u || layout->atlas_height > 4096u ||
        layout->atlas_count == 0u || layout->atlas_count > CLEARTTY_FONT_ATLAS_MAX ||
        (layout->rgba_mask >> layout->atlas_count) != 0u ||
        layout->paint_count > CLEARTTY_PAINT_MAX_RECORDS ||
        (layout->paint_count != 0u && layout->paints == NULL))
        return CLEARTTY_INVALID_ARGUMENT;
    const size_t capacity = (size_t)layout->cols * layout->rows;
    if (capacity > CLEARTTY_RENDER_MAX_GRID_CELLS || count > capacity)
        return CLEARTTY_CAPACITY_EXCEEDED;
    if (count != 0u && cells == NULL) return CLEARTTY_INVALID_ARGUMENT;

    uint64_t remaining = CLEARTTY_GLYPH_PAINT_WORK_LIMIT;
    const uint32_t width = layout->atlas_width, height = layout->atlas_height;
    for (size_t i = 0u; i < count; ++i) {
        const cleartty_cell_text *cell = &cells[i];
        if (cell->glyph_x > width || cell->glyph_w > width - cell->glyph_x ||
            cell->glyph_y > height || cell->glyph_h > height - cell->glyph_y ||
            cell->grid_x >= layout->cols || cell->grid_y >= layout->rows ||
            cell->atlas >= layout->atlas_count ||
            ((cell->flags & CLEARTTY_CELL_COLOR_GLYPH) != 0u &&
             (layout->rgba_mask & (UINT32_C(1) << cell->atlas)) == 0u))
            return CLEARTTY_INVALID_DATA;
        if ((cell->flags & CLEARTTY_CELL_LAYERED_COLOR) != 0u) {
            const unsigned layers = (cell->flags & CLEARTTY_CELL_LAYER_COUNT_MASK) + 1u;
            const unsigned foreground = cell->padding[0] | ((unsigned)cell->padding[1] << 8u);
            const bool linear = (cell->flags & CLEARTTY_CELL_LINEAR_COLOR) == CLEARTTY_CELL_LINEAR_COLOR;
            if ((cell->flags & CLEARTTY_CELL_PAINT_GRAPH) == CLEARTTY_CELL_PAINT_GRAPH) {
                if (foreground >= layout->paint_count) return CLEARTTY_INVALID_DATA;
                const cleartty_paint_instruction *header = &layout->paints[foreground];
                if (header->kind != CLEARTTY_PAINT_HEADER ||
                    header->a == 0u || header->a > CLEARTTY_PAINT_MAX_OPS ||
                    header->a >= layout->paint_count - foreground ||
                    header->b == 0u || header->b > CLEARTTY_PAINT_MAX_PLANES ||
                    cell->glyph_h > (height - cell->glyph_y) / header->b)
                    return CLEARTTY_INVALID_DATA;
                const uint64_t work = (uint64_t)cell->glyph_w * cell->glyph_h * header->c;
                if (work > remaining) return CLEARTTY_CAPACITY_EXCEEDED;
                remaining -= work;
                continue;
            }
            if ((cell->flags & CLEARTTY_CELL_COLOR_GLYPH) == 0u ||
                (linear ? (layers > 2u || (foreground != 0u && foreground != (1u << (layers - 1u))))
                        : foreground == 0u) ||
                (foreground >> layers) != 0u ||
                cell->glyph_h > (height - cell->glyph_y) / layers)
                return CLEARTTY_INVALID_DATA;
        }
    }
    *out_paint_work = CLEARTTY_GLYPH_PAINT_WORK_LIMIT - remaining;
    return CLEARTTY_OK;
}

cleartty_glyph_rect cleartty_glyph_destination(const cleartty_glyph_layout *layout,
    const cleartty_cell_text *cell) {
    /* The admitted grid/cell extents are <=4096 and bearings are int16_t. */
    const bool scaled = (cell->flags & (CLEARTTY_CELL_SCALED | CLEARTTY_CELL_LAYERED_COLOR)) == CLEARTTY_CELL_SCALED;
    return (cleartty_glyph_rect){
        .x = (int32_t)((uint32_t)cell->grid_x * layout->cell_width) + cell->bearing_x,
        .y = (int32_t)((uint32_t)cell->grid_y * layout->cell_height) + cell->bearing_y,
        .width = scaled ? cell->padding[0] : cell->glyph_w,
        .height = scaled ? cell->padding[1] : cell->glyph_h
    };
}
