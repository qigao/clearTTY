#ifndef CLEARTTY_GCANVAS_TERMINAL_FONT_H
#define CLEARTTY_GCANVAS_TERMINAL_FONT_H

#include <stddef.h>
#include <stdint.h>
#include <cleartty/font_families.h>

#ifdef __cplusplus
extern "C" {
#endif

struct cleartty_font;
struct cleartty_render_state;
struct canvas_caption;

enum { CANVAS_MAX_COLS = 240 };

typedef struct canvas_atlas {
    const uint8_t *pixels;
    size_t size;
    uint32_t width, height;
    int channels;
} canvas_atlas;

typedef struct canvas_atlas_set {
    canvas_atlas slots[CLEARTTY_FONT_ATLAS_MAX];
    size_t count;
    uint32_t cell_width, cell_height, rgba_mask;
} canvas_atlas_set;

typedef struct canvas_glyph {
    int32_t x, y;
    uint32_t width, height;
    uint32_t atlas_x, atlas_y, atlas_width, atlas_height;
    uint8_t atlas;
    uint8_t rgba[4];
    int intrinsic_color;
    uint32_t mtsdf_scalar;
    int16_t bitmap_left, bitmap_top;
} canvas_glyph;

typedef int (*canvas_glyph_fn)(void *context, const canvas_glyph *glyph);

/* Zero-initialize once per view. A row can produce several glyphs per cell.
 * Reuse its storage for sequential draws and release it with the view. */
typedef struct canvas_glyph_buffer {
    struct cleartty_cell_text *cells;
    struct font_mtsdf_glyph *details;
    size_t capacity;
} canvas_glyph_buffer;

void canvas_glyph_buffer_destroy(canvas_glyph_buffer *buffer);

/* Open an explicit positional font. The atlas set borrows one-channel
 * coverage or premultiplied RGBA pixels until the font closes. */
const char *canvas_font_open(const char *path, uint32_t pixel_height, int ligatures,
    struct cleartty_font **out_font);
const char *canvas_font_atlases(const struct cleartty_font *font, canvas_atlas_set *out);
vstr canvas_font_mtsdf_source(const struct cleartty_font *font, size_t atlas);

/* One reusable row for short validated UI captions. The snapshot borrows the
 * owner until the next prepare or close. */
const char *canvas_caption_open(struct canvas_caption **out);
void canvas_caption_close(struct canvas_caption *caption);
const char *canvas_caption_prepare(struct canvas_caption *caption, vstr text,
    uint32_t *columns, const struct cleartty_render_state **snapshot);
void canvas_font_close(struct cleartty_font *font);

/* Shape with one exclusive font owner. Glyphs borrow through each synchronous
 * callback. A callback returns zero on failure to stop drawing. */
const char *canvas_font_draw(struct cleartty_font *font, const canvas_atlas_set *atlas,
    const struct cleartty_render_state *snapshot, canvas_glyph_buffer *buffer,
    int use_mtsdf, canvas_glyph_fn draw, void *context);

#ifdef __cplusplus
}
#endif

#endif
