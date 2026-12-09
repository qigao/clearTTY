#ifndef CLEARTTY_SVG_TILES_H
#define CLEARTTY_SVG_TILES_H
#include "svg_private.h"

/* Private image-mask kernel used by admitted inline PNG/JPEG sources. All geometry
 * uses y-down user/device coordinates. Mathematical values borrow document-owned
 * bytecode until document clear/destruction; resolved layout owns no borrows. */
enum { SVG_TILE_INDEX_LIMIT = 1<<20,SVG_TILE_ITEM_LIMIT = 262144 };
typedef struct svg_tile_rect { double x,y,width,height; } svg_tile_rect;
typedef struct svg_tile_axis { double origin,extent,stride; bool repeat; } svg_tile_axis;
typedef struct svg_tiles { svg_tile_axis axis[2]; bool empty; } svg_tiles;
typedef struct svg_tile_image { vstr rgba; unsigned width,height; bool nearest; } svg_tile_image;

/* Parse one layout list item, not a comma list/CSS-wide keyword. Absolute CSS
 * lengths, percentages and typed calc/min/max/clamp; no source text escapes.
 * Outputs and the bytecode pool commit only after complete item validation. */
cleartty_status svg_tile_parse_size(svg_font *owner,vstr value,svg_tile_size *out);
cleartty_status svg_tile_parse_position(svg_font *owner,vstr value,svg_tile_position out[2]);
cleartty_status svg_tile_parse_repeat(vstr value,unsigned out[2]);
cleartty_status svg_tile_parse_box(vstr value,bool clipping,unsigned *out);

/* Success commits *out. Raster natural dimensions must both be positive. */
cleartty_status svg_tiles_layout(svg_font *owner,const svg_tile_style *style,unsigned natural_width,unsigned natural_height,svg_tile_rect area,svg_tiles *out);
/* Borrow image only during this call. Success transfers width*height float
 * coverage AND its temp-budget charge. Caller frees/subtracts that charge.
 * Optional clip is a user-coordinate painting rectangle; NULL means no-clip.
 * Device canvas origin is (left,top), rows increase downward. Failure leaves
 * *out unchanged and frees partial output; no numerical/raster fallback. */
cleartty_status svg_tiles_raster(svg_font *owner,const svg_tiles *tiles,const svg_tile_image *image,svg_matrix user_to_device,const svg_tile_rect *clip,int left,int top,unsigned width,unsigned height,bool alpha,float **out);
#endif
