#include <cleartty/render.h>

cleartty_status cleartty_cell_builder_build_row(const cleartty_render_state *state, uint32_t row,
                                      cleartty_cell_text *instances, size_t capacity,
                                      size_t *out_count) {
    uint32_t col;
    size_t count = 0u;
    if (state == NULL || out_count == NULL || row >= state->rows ||
        (capacity != 0u && instances == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    for (col = 0u; col < state->cols; ++col) {
        const cleartty_cell *cell = cleartty_render_state_cell(state, row, col);
        cleartty_cell_text *instance;
        cleartty_grapheme_view text;
        size_t scalar;
        if (cell->codepoint == (uint32_t)' ' || cleartty_cell_is_continuation(cell)) continue;
        if (cleartty_grapheme_decode(state->graphemes, &cell->codepoint, &text) != CLEARTTY_OK) return CLEARTTY_INVALID_DATA;
        if (text.scalars[0] == CLEARTTY_IMAGE_PLACEHOLDER || (text.length == 1u && text.scalars[0] == ' ')) continue;
        for (scalar = 0u; scalar < text.length; ++scalar) {
            if (count >= capacity) { ++count; continue; }
            instance = &instances[count++];
            *instance = (cleartty_cell_text){0};
            instance->glyph_x = text.scalars[scalar];
            instance->glyph_w = 1u;
            instance->glyph_h = 1u;
            instance->grid_x = (uint16_t)col;
            instance->grid_y = (uint16_t)row;
            instance->color[0] = (uint8_t)(cell->foreground >> 24u);
            instance->color[1] = (uint8_t)(cell->foreground >> 16u);
            instance->color[2] = (uint8_t)(cell->foreground >> 8u);
            instance->color[3] = (uint8_t)cell->foreground;
            instance->flags = (uint8_t)(cell->attrs & CLEARTTY_ATTR_STYLE_MASK);
        }
    }
    *out_count = count;
    return count > capacity ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK;
}
