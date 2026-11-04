#ifndef CLEARTTY_SVG_SURFACE_H
#define CLEARTTY_SVG_SURFACE_H
#include "svg_private.h"
enum { SVG_CHANNELS = 5,SVG_FIXED_WEIGHT = 3,SVG_FOREGROUND_WEIGHT = 4 };
/* Constructor-local owners. All surfaces in a program share its canvas extent.
 * Pending five-term paint is over expression (UINT_MAX means no earlier paint).
 * Pixels, optional envelope and immutable program planes are independently owned;
 * every allocation is charged to owner until its matching dispose. An error
 * aborts construction; callers do not resume a partially appended program. */
typedef struct svg_surface {
    float *pixels; int left,top; unsigned width,height;
    float *maximum; /* Conservative alpha envelope for a retained expression. */
    unsigned expression;
} svg_surface;
typedef struct svg_program {
    uint8_t *planes[GTY_PAINT_MAX_PLANES];
    gty_paint_instruction ops[GTY_PAINT_MAX_OPS];
    unsigned count,plane_count,width,height;
} svg_program;
static inline float gty_svg_surface_alpha(const svg_surface *s,size_t pixel) { return s->maximum ? s->maximum[pixel] : s->pixels[pixel*SVG_CHANNELS+SVG_FIXED_WEIGHT]+s->pixels[pixel*SVG_CHANNELS+SVG_FOREGROUND_WEIGHT]; }
void gty_svg_surface_dispose(gty_svg_font *owner,svg_surface *surface);
void gty_svg_program_dispose(gty_svg_font *owner,svg_program *program);
gty_status gty_svg_surface_flush(gty_svg_font *owner,svg_program *program,svg_surface *surface);
gty_status gty_svg_surface_filter(gty_svg_font *owner,svg_program *program,svg_surface *surface,const float *factor);
gty_status gty_svg_surface_finish(gty_svg_font *owner,svg_program *program,svg_surface *surface,const uint8_t *clip,const uint8_t *viewport,float opacity);
gty_status gty_svg_surface_merge(gty_svg_font *owner,svg_program *program,svg_surface *parent,svg_surface *child,const uint8_t *clip,const uint8_t *viewport,float opacity);
gty_status gty_svg_surface_mask(gty_svg_font *owner,svg_program *program,svg_surface *content,svg_surface *mask,bool alpha);
/* Convert one rendered mask to white premultiplied coverage, then combine source
 * over the already combined lower layers. Inputs remain independently owned. */
gty_status gty_svg_surface_coverage(gty_svg_font *owner,svg_program *program,svg_surface *surface,bool alpha);
gty_status gty_svg_surface_mask_composite(gty_svg_font *owner,svg_program *program,svg_surface *source,svg_surface *destination,unsigned operation);
gty_status gty_svg_program_raster(gty_svg_font *owner,const svg_program *program,const svg_surface *surface,unsigned minx,unsigned miny,unsigned width,unsigned height,unsigned max_height,gty_svg_raster *out);
#endif
