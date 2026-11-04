#ifndef CLEARTTY_SVG_REGION_H
#define CLEARTTY_SVG_REGION_H
#include "svg_private.h"

/* Private Boolean geometry kernel. Source coordinates are device pixels*1024,
 * with Y upward like FT. Contour ends are relative, strictly increasing indices.
 * Inputs are copied synchronously; the context is constructor-thread exclusive. */
typedef struct gty_svg_region gty_svg_region;
typedef struct gty_svg_region_point { int32_t x,y; } gty_svg_region_point;
enum { GTY_REGION_SCALE = 1024,GTY_REGION_EDGES = 1024,GTY_REGION_EVENTS = 8192,
       GTY_REGION_LEAVES = GTY_SVG_CLIP_SHAPES,GTY_REGION_NODES = 256,GTY_REGION_FALSE = 0,GTY_REGION_TRUE = 1 };
typedef enum gty_svg_region_op { GTY_REGION_OR,GTY_REGION_AND } gty_svg_region_op;
/* 0x0 creates a geometry-only validation context; it cannot rasterize. */
gty_status gty_svg_region_create(gty_svg_font *owner,int left,int top,unsigned width,unsigned height,gty_svg_region **out);
void gty_svg_region_destroy(gty_svg_region *region);
gty_status gty_svg_region_shape(gty_svg_region *region,const gty_svg_region_point *points,unsigned count,const unsigned short *ends,unsigned contours,bool evenodd,unsigned *out);
/* Canonical FT outline: ON starts/ends, explicit Q/C control sequences. Curves
 * subdivide to a <=1/4096px control-hull distance, then round to the1/1024px
 * region grid. Open contours close geometrically, as required for clip fill. */
gty_status gty_svg_region_outline(gty_svg_region *region,const FT_Outline *outline,bool evenodd,unsigned *out);
gty_status gty_svg_region_combine(gty_svg_region *region,gty_svg_region_op operation,unsigned left,unsigned right,unsigned *out);
/* Success seals the context and transfers an owned row-major top-down mask.
 * The caller frees it and subtracts width*height from owner->temp_bytes, exactly
 * like existing clip masks. Failure preserves *out; destroy releases all scratch. */
gty_status gty_svg_region_raster(gty_svg_region *region,unsigned root,uint8_t **out);
#endif
