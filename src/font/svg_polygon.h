#ifndef CLEARTTY_SVG_POLYGON_H
#define CLEARTTY_SVG_POLYGON_H
#include <stdbool.h>
#include <limits.h>

/* Constructor-private convex rectangle clipping. UINT_MAX is an admission
 * error; exact boundary coordinates and duplicate removal retain shared edges. */
enum { GTY_SVG_POLYGON_POINTS = 12 };
typedef struct gty_svg_xy { double x,y; } gty_svg_xy;
static inline double gty_svg_xy_coordinate(gty_svg_xy p,unsigned axis) { return axis ? p.y : p.x; }
static inline bool gty_svg_polygon_point(gty_svg_xy *out,unsigned *count,gty_svg_xy p) {
    if (*count && out[*count-1u].x == p.x && out[*count-1u].y == p.y) return true;
    if (*count == GTY_SVG_POLYGON_POINTS) return false;
    out[(*count)++] = p; return true;
}
static inline unsigned gty_svg_polygon_clip(const gty_svg_xy *in,unsigned count,gty_svg_xy *out,unsigned axis,double boundary,bool less) {
    unsigned size = 0u; if (!count) return size; gty_svg_xy previous = in[count-1u]; bool before = less ? gty_svg_xy_coordinate(previous,axis) <= boundary : gty_svg_xy_coordinate(previous,axis) >= boundary;
    for (unsigned i = 0; i < count; ++i) {
        gty_svg_xy current = in[i]; bool inside = less ? gty_svg_xy_coordinate(current,axis) <= boundary : gty_svg_xy_coordinate(current,axis) >= boundary;
        if (inside != before) {
            gty_svg_xy p;
            if (gty_svg_xy_coordinate(current,axis) == boundary) p = current;
            else if (gty_svg_xy_coordinate(previous,axis) == boundary) p = previous;
            else { double t = (boundary-gty_svg_xy_coordinate(previous,axis))/(gty_svg_xy_coordinate(current,axis)-gty_svg_xy_coordinate(previous,axis)); p = (gty_svg_xy){previous.x+t*(current.x-previous.x),previous.y+t*(current.y-previous.y)}; if (axis) p.y = boundary; else p.x = boundary; }
            if (!gty_svg_polygon_point(out,&size,p)) return UINT_MAX;
        }
        if (inside && !gty_svg_polygon_point(out,&size,current)) return UINT_MAX;
        previous = current; before = inside;
    }
    if (size > 1u && out[0].x == out[size-1u].x && out[0].y == out[size-1u].y) --size;
    return size;
}
#endif
