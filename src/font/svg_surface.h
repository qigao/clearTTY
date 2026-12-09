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
    uint8_t *planes[CLEARTTY_PAINT_MAX_PLANES];
    cleartty_paint_instruction ops[CLEARTTY_PAINT_MAX_OPS];
    unsigned count,plane_count,width,height;
} svg_program;
static inline float svg_surface_alpha(const svg_surface *s,size_t pixel) { return s->maximum ? s->maximum[pixel] : s->pixels[pixel*SVG_CHANNELS+SVG_FIXED_WEIGHT]+s->pixels[pixel*SVG_CHANNELS+SVG_FOREGROUND_WEIGHT]; }
void svg_surface_dispose(svg_font *owner,svg_surface *surface);
void svg_program_dispose(svg_font *owner,svg_program *program);
cleartty_status svg_surface_flush(svg_font *owner,svg_program *program,svg_surface *surface);
cleartty_status svg_surface_filter(svg_font *owner,svg_program *program,svg_surface *surface,const float *factor);
cleartty_status svg_surface_finish(svg_font *owner,svg_program *program,svg_surface *surface,const uint8_t *clip,const uint8_t *viewport,float opacity);
cleartty_status svg_surface_merge(svg_font *owner,svg_program *program,svg_surface *parent,svg_surface *child,const uint8_t *clip,const uint8_t *viewport,float opacity);
cleartty_status svg_surface_mask(svg_font *owner,svg_program *program,svg_surface *content,svg_surface *mask,bool alpha);
/* Convert one rendered mask to white premultiplied coverage, then combine source
 * over the already combined lower layers. Inputs remain independently owned. */
cleartty_status svg_surface_coverage(svg_font *owner,svg_program *program,svg_surface *surface,bool alpha);
cleartty_status svg_surface_mask_composite(svg_font *owner,svg_program *program,svg_surface *source,svg_surface *destination,unsigned operation);
cleartty_status svg_program_raster(svg_font *owner,const svg_program *program,const svg_surface *surface,unsigned minx,unsigned miny,unsigned width,unsigned height,unsigned max_height,svg_raster *out);
#endif
