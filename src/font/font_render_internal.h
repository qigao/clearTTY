#ifndef CLEARTTY_FONT_RENDER_INTERNAL_H
#define CLEARTTY_FONT_RENDER_INTERNAL_H

#include <cleartty/font.h>

typedef struct font_mtsdf_glyph {
    uint32_t scalar; /* Zero when the shaped glyph cannot use a codepoint atlas. */
    int16_t bitmap_left, bitmap_top;
} font_mtsdf_glyph;

/* A face gCanvas can load with the same default outline coordinates. The
 * bytes borrow the original font data until the font is destroyed. */
vstr font_mtsdf_source(const cleartty_font *font, size_t atlas);

/* Shape the same row as cleartty_font_build_row. When supplied, details has
 * capacity entries and receives the nominal outline for each eligible glyph. */
cleartty_status font_build_row(cleartty_font *font, const cleartty_render_state *state,
    uint32_t row, cleartty_cell_text *instances, font_mtsdf_glyph *details,
    size_t capacity, size_t *out_count);

#endif
