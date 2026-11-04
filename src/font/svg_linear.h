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
typedef struct gty_svg_linear_stop { double offset; gty_svg_color color; double power; bool hinted; } gty_svg_linear_stop;
typedef struct gty_svg_linear { double x,y; const gty_svg_linear_stop *stops; unsigned count; bool repeat; } gty_svg_linear;
bool gty_svg_css_linear_function(vstr text);
/* Parse and atomically commit one document-owned declaration; no input-text view
 * escapes. INVALID_DATA for unsupported grammar/types, CAPACITY for bounded
 * numeric/work/storage admission. *index and pools stay unchanged on failure. */
gty_status gty_svg_css_linear_parse(gty_svg_font *owner,vstr text,unsigned *index);
/* Used dimensions are positive, y-down. Scratch stop contents may change on
 * error; *out commits only on success and borrows scratch for one synchronous
 * raster call. Current color belongs to the referencing element. */
gty_status gty_svg_css_linear_prepare(gty_svg_font *owner,unsigned index,double width,double height,gty_svg_paint current,gty_svg_linear_stop scratch[GTY_SVG_STOPS],gty_svg_linear *out);
/* No intrinsic dimensions or aspect ratio. Output commits only after complete
 * layout validation. Existing explicit/math/space/round/position semantics apply. */
gty_status gty_svg_tiles_layout_gradient(gty_svg_font *owner,const gty_svg_tile_style *style,gty_svg_tile_rect area,gty_svg_tiles *out);
/* Same affine/canvas/painting and admission contract as tiles_raster, but
 * transfers width*height*SVG_CHANNELS top-down floats AND their temp charge.
 * Caller frees/subtracts that allocation. Output stays unchanged on error. */
gty_status gty_svg_tiles_linear_raster(gty_svg_font *owner,const gty_svg_tiles *tiles,const gty_svg_linear *linear,gty_svg_matrix user_to_device,const gty_svg_tile_rect *clip,int left,int top,unsigned width,unsigned height,float **out);
#endif
