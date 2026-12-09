#ifndef CLEARTTY_SVG_LINEAR_H
#define CLEARTTY_SVG_LINEAR_H
#include "svg_tiles.h"
#include "svg_surface.h"
/* Private resolved CSS gradient used by admitted linear gradient declarations.
 * Offsets are gradient-line fractions and sorted, including positions outside
 * [0,1] and duplicate hard stops. Colors are straight affine sRGB; interpolation
 * and area integration use premultiplied RGB/fixed/foreground terms, with optional
 * outgoing power interpolation for a CSS transition hint. Direction
 * uses y-down tile user coordinates; its magnitude is irrelevant, not zero.
 * Finite alpha/foreground are in[0,1], RGB in[0,1-foreground]. At most64 stops.
 * Stop storage is borrowed only during the synchronous raster call. */
/* An outgoing hinted interval uses t^power; power0 and power-1 are the specified
 * endpoint limits (second/first color throughout the open interval). Unhinted
 * records retain the linear centroid integral. The last record has no interval. */
typedef struct svg_linear_stop { double offset; svg_color color; double power; bool hinted; } svg_linear_stop;
typedef struct svg_linear { double x,y; const svg_linear_stop *stops; unsigned count; bool repeat; } svg_linear;
bool svg_css_linear_function(vstr text);
/* Parse and atomically commit one document-owned declaration; no input-text view
 * escapes. INVALID_DATA for unsupported grammar/types, CAPACITY for bounded
 * numeric/work/storage admission. *index and pools stay unchanged on failure. */
cleartty_status svg_css_linear_parse(svg_font *owner,vstr text,unsigned *index);
/* Used dimensions are positive, y-down. Scratch stop contents may change on
 * error; *out commits only on success and borrows scratch for one synchronous
 * raster call. Current color belongs to the referencing element. */
cleartty_status svg_css_linear_prepare(svg_font *owner,unsigned index,double width,double height,svg_paint current,svg_linear_stop scratch[SVG_STOPS],svg_linear *out);
/* No intrinsic dimensions or aspect ratio. Output commits only after complete
 * layout validation. Existing explicit/math/space/round/position semantics apply. */
cleartty_status svg_tiles_layout_gradient(svg_font *owner,const svg_tile_style *style,svg_tile_rect area,svg_tiles *out);
/* Same affine/canvas/painting and admission contract as tiles_raster, but
 * transfers width*height*SVG_CHANNELS top-down floats AND their temp charge.
 * Caller frees/subtracts that allocation. Output stays unchanged on error. */
cleartty_status svg_tiles_linear_raster(svg_font *owner,const svg_tiles *tiles,const svg_linear *linear,svg_matrix user_to_device,const svg_tile_rect *clip,int left,int top,unsigned width,unsigned height,float **out);
#endif
