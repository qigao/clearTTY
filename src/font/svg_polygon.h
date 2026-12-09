#ifndef CLEARTTY_SVG_POLYGON_H
#define CLEARTTY_SVG_POLYGON_H
#include <stdbool.h>
#include <limits.h>

/* Constructor-private convex rectangle clipping. UINT_MAX is an admission
 * error; exact boundary coordinates and duplicate removal retain shared edges. */
enum { SVG_POLYGON_POINTS = 12 };
typedef struct svg_coordinate_pair { double x,y; } svg_coordinate_pair;
static inline double svg_xy_coordinate(svg_coordinate_pair p,unsigned axis) { return axis ? p.y : p.x; }
static inline bool svg_polygon_point(svg_coordinate_pair *out,unsigned *count,svg_coordinate_pair p) {
    if (*count && out[*count-1u].x == p.x && out[*count-1u].y == p.y) return true;
    if (*count == SVG_POLYGON_POINTS) return false;
    out[(*count)++] = p; return true;
}
static inline unsigned svg_polygon_clip(const svg_coordinate_pair *in,unsigned count,svg_coordinate_pair *out,unsigned axis,double boundary,bool less) {
    unsigned size = 0u; if (!count) return size; svg_coordinate_pair previous = in[count-1u]; bool before = less ? svg_xy_coordinate(previous,axis) <= boundary : svg_xy_coordinate(previous,axis) >= boundary;
    for (unsigned i = 0; i < count; ++i) {
        svg_coordinate_pair current = in[i]; bool inside = less ? svg_xy_coordinate(current,axis) <= boundary : svg_xy_coordinate(current,axis) >= boundary;
        if (inside != before) {
            svg_coordinate_pair p;
            if (svg_xy_coordinate(current,axis) == boundary) p = current;
            else if (svg_xy_coordinate(previous,axis) == boundary) p = previous;
            else { double t = (boundary-svg_xy_coordinate(previous,axis))/(svg_xy_coordinate(current,axis)-svg_xy_coordinate(previous,axis)); p = (svg_coordinate_pair){previous.x+t*(current.x-previous.x),previous.y+t*(current.y-previous.y)}; if (axis) p.y = boundary; else p.x = boundary; }
            if (!svg_polygon_point(out,&size,p)) return UINT_MAX;
        }
        if (inside && !svg_polygon_point(out,&size,current)) return UINT_MAX;
        previous = current; before = inside;
    }
    if (size > 1u && out[0].x == out[size-1u].x && out[0].y == out[size-1u].y) --size;
    return size;
}
#endif
