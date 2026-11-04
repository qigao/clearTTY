#include <cleartty/render.h>

gty_status gty_cell_builder_build_row(const gty_render_state *state, uint32_t row,
                                      gty_cell_text *instances, size_t capacity,
                                      size_t *out_count) {
    uint32_t col;
    size_t count = 0u;
    if (state == NULL || out_count == NULL || row >= state->rows ||
        (capacity != 0u && instances == NULL)) return GTY_INVALID_ARGUMENT;
    for (col = 0u; col < state->cols; ++col) {
        const gty_cell *cell = gty_render_state_cell(state, row, col);
        gty_cell_text *instance;
        gty_grapheme_view text;
        size_t scalar;
        if (cell->codepoint == (uint32_t)' ' || gty_cell_is_continuation(cell)) continue;
        if (gty_grapheme_decode(state->graphemes, &cell->codepoint, &text) != GTY_OK) return GTY_INVALID_DATA;
        if (text.scalars[0] == GTY_IMAGE_PLACEHOLDER || (text.length == 1u && text.scalars[0] == ' ')) continue;
        for (scalar = 0u; scalar < text.length; ++scalar) {
            if (count >= capacity) { ++count; continue; }
            instance = &instances[count++];
            *instance = (gty_cell_text){0};
            instance->glyph_x = text.scalars[scalar];
            instance->glyph_w = 1u;
            instance->glyph_h = 1u;
            instance->grid_x = (uint16_t)col;
            instance->grid_y = (uint16_t)row;
            instance->color[0] = (uint8_t)(cell->foreground >> 24u);
            instance->color[1] = (uint8_t)(cell->foreground >> 16u);
            instance->color[2] = (uint8_t)(cell->foreground >> 8u);
            instance->color[3] = (uint8_t)cell->foreground;
            instance->flags = (uint8_t)(cell->attrs & GTY_ATTR_STYLE_MASK);
        }
    }
    *out_count = count;
    return count > capacity ? GTY_CAPACITY_EXCEEDED : GTY_OK;
}
