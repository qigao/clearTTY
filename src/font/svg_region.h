#ifndef CLEARTTY_SVG_REGION_H
#define CLEARTTY_SVG_REGION_H
#include "svg_private.h"

/* Private Boolean geometry kernel. Source coordinates are device pixels*1024,
 * with Y upward like FT. Contour ends are relative, strictly increasing indices.
 * Inputs are copied synchronously; the context is constructor-thread exclusive. */
typedef struct svg_region svg_region;
typedef struct svg_region_point { int32_t x,y; } svg_region_point;
enum { REGION_SCALE = 1024,REGION_EDGES = 1024,REGION_EVENTS = 8192,
       REGION_LEAVES = SVG_CLIP_SHAPES,REGION_NODES = 256,REGION_FALSE = 0,REGION_TRUE = 1 };
typedef enum svg_region_op { REGION_OR,REGION_AND } svg_region_op;
/* 0x0 creates a geometry-only validation context; it cannot rasterize. */
cleartty_status svg_region_create(svg_font *owner,int left,int top,unsigned width,unsigned height,svg_region **out);
void svg_region_destroy(svg_region *region);
cleartty_status svg_region_shape(svg_region *region,const svg_region_point *points,unsigned count,const unsigned short *ends,unsigned contours,bool evenodd,unsigned *out);
/* Canonical FT outline: ON starts/ends, explicit Q/C control sequences. Curves
 * subdivide to a <=1/4096px control-hull distance, then round to the1/1024px
 * region grid. Open contours close geometrically, as required for clip fill. */
cleartty_status svg_region_outline(svg_region *region,const FT_Outline *outline,bool evenodd,unsigned *out);
cleartty_status svg_region_combine(svg_region *region,svg_region_op operation,unsigned left,unsigned right,unsigned *out);
/* Success seals the context and transfers an owned row-major top-down mask.
 * The caller frees it and subtracts width*height from owner->temp_bytes, exactly
 * like existing clip masks. Failure preserves *out; destroy releases all scratch. */
cleartty_status svg_region_raster(svg_region *region,unsigned root,uint8_t **out);
#endif
