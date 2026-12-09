#ifndef CLEARTTY_RENDER_H
#define CLEARTTY_RENDER_H

#include <cleartty/render_state.h>
#include <stddef.h>
#include <stdint.h>

typedef struct cleartty_cell_text {
    uint32_t glyph_x, glyph_y, glyph_w, glyph_h;
    int16_t bearing_x, bearing_y;
    uint16_t grid_x, grid_y;
    uint8_t color[4];
    uint8_t atlas, flags; /* Coverage/style atlas slot0..10; raw renderers admit only0. */
    uint8_t padding[2]; /* Scaled extent, foreground mask or paint header index. */
} cleartty_cell_text;

enum {
    CLEARTTY_CELL_LAYERED_COLOR = 1u << 4, /* Requires COLOR_GLYPH. Low4 flags=count-1,
                                     * padding=LE16 foreground mask, vertical tiles. */
    CLEARTTY_CELL_COLOR_GLYPH = 1u << 5, /* Intrinsic RGBA; sRGB unless LINEAR_COLOR. */
    CLEARTTY_CELL_NO_MIN_CONTRAST = 1u << 6,
    CLEARTTY_CELL_SCALED = 1u << 7, /* Without LAYERED_COLOR: destination extent. */
    /* Previously invalid combination: linear-light premultiplied RGBA tiles.
     * Count1..2, mask0 for fixed-only, otherwise only the final tile is foreground.
     * Padding remains the mask; destination extent is the glyph size. */
    CLEARTTY_CELL_LINEAR_COLOR = CLEARTTY_CELL_SCALED | CLEARTTY_CELL_LAYERED_COLOR | CLEARTTY_CELL_COLOR_GLYPH,
    /* Immutable paint tape; padding=LE16 header index, glyph extent is one plane. */
    CLEARTTY_CELL_PAINT_GRAPH = CLEARTTY_CELL_LINEAR_COLOR | 15u
};
enum { CLEARTTY_CELL_MAX_COLOR_LAYERS = 16, CLEARTTY_CELL_LAYER_COUNT_MASK = 15 };
enum { CLEARTTY_PAINT_HEADER = 0, CLEARTTY_PAINT_SAMPLE = 1, CLEARTTY_PAINT_CLIP = 2, CLEARTTY_PAINT_COMPOSITE = 3, CLEARTTY_PAINT_SRGB_SAMPLE = 4,CLEARTTY_PAINT_SVG_MASK = 5,CLEARTTY_PAINT_SVG_OVER = 6,
       CLEARTTY_PAINT_MAX_OPS = 64, CLEARTTY_PAINT_MAX_PLANES = 64, CLEARTTY_PAINT_MAX_RECORDS = 65536 };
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
typedef struct cleartty_paint_instruction { uint32_t kind, a, b, c; } cleartty_paint_instruction;
_Static_assert(sizeof(cleartty_paint_instruction) == 16u, "paint tape must match std430");

_Static_assert(sizeof(cleartty_cell_text) == 32, "cell instance layout must match std430");
_Static_assert(offsetof(cleartty_cell_text, bearing_x) == 16, "glyph bearing word offset");
_Static_assert(offsetof(cleartty_cell_text, grid_x) == 20, "glyph grid word offset");
_Static_assert(offsetof(cleartty_cell_text, color) == 24, "glyph color word offset");
_Static_assert(offsetof(cleartty_cell_text, atlas) == 28, "glyph flags word offset");

typedef enum cleartty_step_kind { CLEARTTY_STEP_BACKGROUND = 0, CLEARTTY_STEP_CELL_BACKGROUND, CLEARTTY_STEP_CELL_TEXT } cleartty_step_kind;

typedef struct cleartty_step { cleartty_step_kind kind; uint32_t first; uint32_t count; } cleartty_step;

typedef struct cleartty_pass {
    uint32_t clear_rgba;
    uint32_t step_count;
    cleartty_step steps[8];
} cleartty_pass;

typedef struct cleartty_render_backend {
    void *context;
    bool (*begin_frame)(void *context);
    void (*submit)(void *context, const cleartty_pass *pass);
    void (*present)(void *context);
} cleartty_render_backend;

typedef struct cleartty_recording_backend {
    cleartty_pass passes[8];
    size_t pass_count;
    size_t frames_started;
    size_t frames_presented;
    bool healthy;
} cleartty_recording_backend;

/* Recording/headless builder: one record per original Unicode scalar, with
 * glyph_x carrying that scalar, 1x1 extent and low style flags preserved. All
 * scalars of a grapheme share its owner grid position, in source order. These
 * records are not GPU atlas positions; consumers shape each complete grapheme
 * or use the font backend's row builder.
 * out_count receives the exact required count even when capacity is insufficient. */
cleartty_status cleartty_cell_builder_build_row(const cleartty_render_state *state, uint32_t row,
                                      cleartty_cell_text *instances, size_t capacity,
                                      size_t *out_count);
cleartty_status cleartty_frame_build(cleartty_pass *pass, uint32_t clear_rgba, uint32_t glyph_count);
cleartty_status cleartty_render_frame(const cleartty_render_backend *backend, const cleartty_pass *pass);
void cleartty_recording_backend_init(cleartty_recording_backend *recording);
cleartty_render_backend cleartty_recording_backend_view(cleartty_recording_backend *recording);

#endif
