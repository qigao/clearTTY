#ifndef CLEARTTY_SVG_INTERNAL_H
#define CLEARTTY_SVG_INTERNAL_H
#include <cleartty/status.h>
#include <cleartty/allocation.h>
#include <cleartty/render.h>
#include <hb.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdbool.h>
#include <stdint.h>

typedef struct gty_svg_font gty_svg_font;
typedef struct gty_svg_raster {
    uint8_t *pixels; /* Owned RGBA; mixed uses two vertically stacked basis planes. */
    stl_allocator allocator;
    size_t pixel_bytes;
    uint32_t width,height;
    int16_t left,top;
    bool foreground,mixed;
    unsigned planes,instruction_count;
    gty_paint_instruction instructions[GTY_PAINT_MAX_OPS+1u];
} gty_svg_raster;
/* Required allocator is copied; context/code outlive this owner and its output
 * rasters. source is borrowed during create, face through owner destruction.
 * *out must be NULL; absent table leaves it NULL, failure leaves it unchanged.
 * Raw table/XML/paint and exact allocation errors propagate. Constructor-local
 * owner: no FT object or borrowed bytes escape parent font publication. */
gty_status gty_svg_font_create(stl_allocator allocator, hb_face_t *source, FT_Face face, gty_svg_font **out);
void gty_svg_font_destroy(gty_svg_font *font);
bool gty_svg_font_has(const gty_svg_font *font, uint32_t glyph);
/* Zero output required. Success transfers pixels; failure preserves zero output. */
gty_status gty_svg_rasterize(gty_svg_font *font, uint32_t glyph, uint32_t max_width, uint32_t max_height, gty_svg_raster *out);
/* Output pixels retain their own copied allocator, independently of font.
 * Its context must survive this destroy; clears the complete output. */
void gty_svg_raster_destroy(gty_svg_raster *raster);
#endif
