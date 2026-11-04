#ifndef CLEARTTY_RENDER_H
#define CLEARTTY_RENDER_H

#include <cleartty/render_state.h>
#include <stddef.h>
#include <stdint.h>

typedef struct gty_cell_text {
    uint32_t glyph_x, glyph_y, glyph_w, glyph_h;
    int16_t bearing_x, bearing_y;
    uint16_t grid_x, grid_y;
    uint8_t color[4];
    uint8_t atlas, flags; /* Coverage/style atlas slot0..10; raw renderers admit only0. */
    uint8_t padding[2]; /* Scaled extent, foreground mask or paint header index. */
} gty_cell_text;

enum {
    GTY_CELL_LAYERED_COLOR = 1u << 4, /* Requires COLOR_GLYPH. Low4 flags=count-1,
                                     * padding=LE16 foreground mask, vertical tiles. */
    GTY_CELL_COLOR_GLYPH = 1u << 5, /* Intrinsic RGBA; sRGB unless LINEAR_COLOR. */
    GTY_CELL_NO_MIN_CONTRAST = 1u << 6,
    GTY_CELL_SCALED = 1u << 7, /* Without LAYERED_COLOR: destination extent. */
    /* Previously invalid combination: linear-light premultiplied RGBA tiles.
     * Count1..2, mask0 for fixed-only, otherwise only the final tile is foreground.
     * Padding remains the mask; destination extent is the glyph size. */
    GTY_CELL_LINEAR_COLOR = GTY_CELL_SCALED | GTY_CELL_LAYERED_COLOR | GTY_CELL_COLOR_GLYPH,
    /* Immutable paint tape; padding=LE16 header index, glyph extent is one plane. */
    GTY_CELL_PAINT_GRAPH = GTY_CELL_LINEAR_COLOR | 15u
};
enum { GTY_CELL_MAX_COLOR_LAYERS = 16, GTY_CELL_LAYER_COUNT_MASK = 15 };
enum { GTY_PAINT_HEADER = 0, GTY_PAINT_SAMPLE = 1, GTY_PAINT_CLIP = 2, GTY_PAINT_COMPOSITE = 3, GTY_PAINT_SRGB_SAMPLE = 4,GTY_PAINT_SVG_MASK = 5,GTY_PAINT_SVG_OVER = 6,
       GTY_PAINT_MAX_OPS = 64, GTY_PAINT_MAX_PLANES = 64, GTY_PAINT_MAX_RECORDS = 65536 };
/* Header: a=count,b=planes,c=work/pixel. Sample: a=adjusted fixed plane,b=weight
 * plane (UINT32_MAX means absent); reconstruct foreground OVER fixed. Clip:
 * a=previous register,b=mask plane. Composite:
 * a/b=previous source/backdrop registers,c=mode0..27. SRGB_SAMPLE: a=fixed color
 * basis premultiplied by total alpha,b=foreground-fraction plane (UINT32_MAX means
 * fixed-only),c=0. SVG_MASK: a=content register,b=mask register,c=0 alpha/1 sRGB
 * luminance. SVG_OVER: a=source register,b=backdrop register,c=0; composite in sRGB.
 * All registers retain linear premultiplied RGBA. Reconstruct
 * sRGB mix(fixed,terminal,fraction) before linear conversion/premultiplication.
 * Final register is output. */
typedef struct gty_paint_instruction { uint32_t kind, a, b, c; } gty_paint_instruction;
_Static_assert(sizeof(gty_paint_instruction) == 16u, "paint tape must match std430");

_Static_assert(sizeof(gty_cell_text) == 32, "cell instance layout must match std430");
_Static_assert(offsetof(gty_cell_text, bearing_x) == 16, "glyph bearing word offset");
_Static_assert(offsetof(gty_cell_text, grid_x) == 20, "glyph grid word offset");
_Static_assert(offsetof(gty_cell_text, color) == 24, "glyph color word offset");
_Static_assert(offsetof(gty_cell_text, atlas) == 28, "glyph flags word offset");

typedef enum gty_step_kind { GTY_STEP_BACKGROUND = 0, GTY_STEP_CELL_BACKGROUND, GTY_STEP_CELL_TEXT } gty_step_kind;

typedef struct gty_step { gty_step_kind kind; uint32_t first; uint32_t count; } gty_step;

typedef struct gty_pass {
    uint32_t clear_rgba;
    uint32_t step_count;
    gty_step steps[8];
} gty_pass;

typedef struct gty_render_backend {
    void *context;
    bool (*begin_frame)(void *context);
    void (*submit)(void *context, const gty_pass *pass);
    void (*present)(void *context);
} gty_render_backend;

typedef struct gty_recording_backend {
    gty_pass passes[8];
    size_t pass_count;
    size_t frames_started;
    size_t frames_presented;
    bool healthy;
} gty_recording_backend;

/* Recording/headless builder: one record per original Unicode scalar, with
 * glyph_x carrying that scalar, 1x1 extent and low style flags preserved. All
 * scalars of a grapheme share its owner grid position, in source order. These
 * records are not GPU atlas positions; consumers shape each complete grapheme
 * or use the font backend's row builder.
 * out_count receives the exact required count even when capacity is insufficient. */
gty_status gty_cell_builder_build_row(const gty_render_state *state, uint32_t row,
                                      gty_cell_text *instances, size_t capacity,
                                      size_t *out_count);
gty_status gty_frame_build(gty_pass *pass, uint32_t clear_rgba, uint32_t glyph_count);
gty_status gty_render_frame(const gty_render_backend *backend, const gty_pass *pass);
void gty_recording_backend_init(gty_recording_backend *recording);
gty_render_backend gty_recording_backend_view(gty_recording_backend *recording);

#endif
