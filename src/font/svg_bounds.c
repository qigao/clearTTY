#include "svg_private.h"
#include FT_OUTLINE_H
#include <limits.h>
#include <math.h>

typedef struct svg_xy { double x,y; } svg_xy;
static svg_xy point(gty_svg_point p,gty_svg_matrix m) { return (svg_xy){m.xx*p.x+m.xy*p.y+m.dx,m.yx*p.x+m.yy*p.y+m.dy}; }
static bool add(gty_svg_box *b,svg_xy p) {
    if (!isfinite(p.x) || !isfinite(p.y)) return false;
    if (!b->present) { *b = (gty_svg_box){p.x,p.y,p.x,p.y,true}; return true; }
    if (p.x < b->left) b->left = p.x;
    if (p.x > b->right) b->right = p.x;
    if (p.y < b->top) b->top = p.y;
    if (p.y > b->bottom) b->bottom = p.y;
    return true;
}
static svg_xy interpolate(svg_xy a,svg_xy b,double t) { return (svg_xy){(1.-t)*a.x+t*b.x,(1.-t)*a.y+t*b.y}; }
static svg_xy evaluate(const svg_xy *p,unsigned degree,double t) {
    svg_xy a = interpolate(p[0],p[1],t),b = interpolate(p[1],p[2],t);
    if (degree == 2u) return interpolate(a,b,t);
    svg_xy c = interpolate(p[2],p[3],t); return interpolate(interpolate(a,b,t),interpolate(b,c,t),t);
}
static gty_status extrema(gty_svg_box *out,const svg_xy *p,unsigned degree,bool y) {
    double v[4]; for (unsigned i = 0; i <= degree; ++i) v[i] = y ? p[i].y : p[i].x;
    double a = 0.,b = v[0]-2.*v[1]+v[2],c = v[1]-v[0];
    if (degree == 3u) { a = -v[0]+3.*v[1]-3.*v[2]+v[3]; b *= 2.; }
    double scale = fmax(fabs(a),fmax(fabs(b),fabs(c))); if (!isfinite(scale)) return GTY_CAPACITY_EXCEEDED;
    if (scale == 0.) return GTY_OK;
    a /= scale; b /= scale; c /= scale;
    double roots[2]; unsigned count = 0u;
    if (a == 0.) { if (b != 0.) { roots[0] = -c/b; count = 1u; } }
    else {
        double d = fma(-4.*a,c,b*b);
        if (d == 0.) { roots[0] = -.5*b/a; count = 1u; }
        else if (d > 0.) {
            /* Preserve the small derivative root when coefficients nearly cancel. */
            double q = -.5*(b+copysign(sqrt(d),b)); roots[0] = q/a; roots[1] = c/q; count = 2u;
        }
    }
    for (unsigned i = 0; i < count; ++i) {
        if (!isfinite(roots[i])) return GTY_CAPACITY_EXCEEDED;
        if (roots[i] > 0. && roots[i] < 1. && !add(out,evaluate(p,degree,roots[i]))) return GTY_CAPACITY_EXCEEDED;
    }
    return GTY_OK;
}
static gty_status path_bounds(gty_svg_font *o,gty_svg_path_view path,gty_svg_matrix m,gty_svg_box *out) {
    gty_status status = gty_svg_take_work(o,(uint64_t)path.point_count*64u); if (status != GTY_OK) return status;
    const gty_svg_point *points = path.points;
    if (path.point_count == 0u) return add(out,point((gty_svg_point){0},m)) ? GTY_OK : GTY_CAPACITY_EXCEEDED;
    unsigned start = 0u;
    /* The admitted builder starts every contour on-curve and emits explicit
     * endpoints after one conic/two cubic controls. No implied FT points occur. */
    for (unsigned contour = 0; contour < path.contour_count; ++contour) {
        unsigned end = path.contours[contour];
        svg_xy current = point(points[start],m); if (!add(out,current)) return GTY_CAPACITY_EXCEEDED;
        for (unsigned i = start+1u; i <= end;) {
            if (points[i].tag == FT_CURVE_TAG_ON) { current = point(points[i++],m); if (!add(out,current)) return GTY_CAPACITY_EXCEEDED; }
            else {
                unsigned degree = points[i].tag == FT_CURVE_TAG_CONIC ? 2u : 3u; svg_xy curve[4]; curve[0] = current;
                for (unsigned j = 1; j <= degree; ++j) {
                    curve[j] = point(points[i+j-1u],m);
                    if (!isfinite(curve[j].x) || !isfinite(curve[j].y)) return GTY_CAPACITY_EXCEEDED;
                }
                current = curve[degree]; if (!add(out,current)) return GTY_CAPACITY_EXCEEDED;
                status = extrema(out,curve,degree,false); if (status != GTY_OK) return status;
                status = extrema(out,curve,degree,true); if (status != GTY_OK) return status;
                i += degree;
            }
        }
        start = end+1u;
    }
    return GTY_OK;
}
static gty_status bounds_walk(gty_svg_font *o,unsigned index,gty_svg_matrix reference,gty_svg_matrix parent,gty_svg_style inherited,bool own,const gty_svg_node *use,unsigned depth,unsigned *visits,bool stroke,gty_svg_box *out) {
    if (depth >= GTY_SVG_DEPTH || *visits == GTY_SVG_NODES) return GTY_CAPACITY_EXCEEDED;
    ++*visits; gty_status status = gty_svg_take_work(o,1u); if (status != GTY_OK) return status;
    const gty_svg_node *n = &o->nodes[index];
    if (n->type == GTY_SVG_DEFS || n->type == GTY_SVG_META || (n->type == GTY_SVG_MASK && depth != 0u) || ((n->type == GTY_SVG_CLIP || n->type == GTY_SVG_MARKER) && depth != 0u) || (n->type == GTY_SVG_SYMBOL && depth != 0u && !use) || n->type == GTY_SVG_LINEAR || n->type == GTY_SVG_RADIAL || n->type == GTY_SVG_STOP) return GTY_OK;
    gty_svg_matrix m = parent; gty_svg_style style = own ? gty_svg_merge_style(inherited,n->style) : inherited;
    if (own) { status = gty_svg_position(o,n,style,parent,&m); if (status != GTY_OK) return status; }
    gty_svg_viewport saved = o->viewport;
    if (own && (n->type == GTY_SVG_VIEWPORT || n->type == GTY_SVG_SYMBOL)) {
        gty_svg_viewport viewport; bool empty;
        status = gty_svg_frame_view(o,n,style,use,use ? &inherited : NULL,&viewport,&empty); if (status != GTY_OK || empty) return status;
        status = gty_svg_multiply(m,gty_svg_viewport_matrix(&viewport),&m); if (status != GTY_OK) return status;
        o->viewport = viewport;
    }
    if (own && gty_svg_vector_coordinates(n,style)) {
        gty_svg_matrix absolute,constrained,inverse;
        status = gty_svg_multiply(reference,m,&absolute); if (status != GTY_OK) goto cleanup;
        status = gty_svg_vector_device(o,n,style,absolute,&constrained); if (status != GTY_OK) goto cleanup;
        if (absolute.xx != constrained.xx || absolute.xy != constrained.xy || absolute.yx != constrained.yx || absolute.yy != constrained.yy || absolute.dx != constrained.dx || absolute.dy != constrained.dy) {
            status = gty_svg_take_work(o,16u); if (status != GTY_OK) goto cleanup;
            status = gty_svg_inverse(reference,&inverse); if (status != GTY_OK) goto cleanup;
            status = gty_svg_multiply(inverse,constrained,&m); if (status != GTY_OK) goto cleanup;
        }
    }
    if (n->type == GTY_SVG_SHAPE) {
        gty_svg_primitive_storage storage; gty_svg_geometry geometry;
        status = gty_svg_geometry_get(o,n,style,&storage,&geometry); if (status != GTY_OK) goto cleanup;
        status = path_bounds(o,geometry.path,m,out); if (status != GTY_OK) goto cleanup;
        if (stroke && style.stroke.kind != GTY_SVG_NONE && !gty_svg_stroke_zero(style)) {
            /* Stroke geometry, not painted dashes, defines this reference box. */
            gty_svg_matrix absolute,inverse; gty_svg_path_view path; style.dashes = NULL; style.dash_count = 0u; style.dash_offset = (gty_svg_dash){0};
            status = gty_svg_multiply(reference,m,&absolute); if (status != GTY_OK) goto cleanup;
            status = gty_svg_stroke_geometry(o,index,style,absolute,&path); if (status != GTY_OK) goto cleanup;
            if (path.point_count) { status = gty_svg_inverse(reference,&inverse); if (status != GTY_OK) goto cleanup; status = path_bounds(o,path,inverse,out); }
        }
        goto cleanup;
    }
    if (n->type == GTY_SVG_IMAGE) {
        gty_svg_matrix frame; gty_svg_viewport viewport; status = gty_svg_image_frame(o,n,style,m,&frame,&viewport); if (status != GTY_OK) goto cleanup;
        for (unsigned i = 0; i < 4u; ++i) { double x = i == 1u || i == 2u ? viewport.width : 0.,y = i >= 2u ? viewport.height : 0.; if (!add(out,(svg_xy){fma(frame.xx,x,fma(frame.xy,y,frame.dx)),fma(frame.yx,x,fma(frame.yy,y,frame.dy))})) { status = GTY_CAPACITY_EXCEEDED; goto cleanup; } }
        goto cleanup;
    }
    for (unsigned child = n->child; child != UINT_MAX; child = o->nodes[child].next) {
        status = bounds_walk(o,child,reference,m,style,true,NULL,depth+1u,visits,stroke,out); if (status != GTY_OK) goto cleanup;
    }
    if (n->type == GTY_SVG_USE) status = bounds_walk(o,n->reference,reference,m,style,true,n,depth+1u,visits,stroke,out);
cleanup:
    o->viewport = saved; return status;
}
gty_status gty_svg_geometry_bounds(gty_svg_font *o,unsigned index,bool own,gty_svg_matrix reference,gty_svg_style inherited,unsigned *visits,gty_svg_box *out) {
    gty_svg_box result = {0}; gty_status status = bounds_walk(o,index,reference,gty_svg_identity(),inherited,own,NULL,0u,visits,false,&result);
    if (status == GTY_OK) *out = result;
    return status;
}
gty_status gty_svg_stroke_bounds(gty_svg_font *o,unsigned index,bool own,gty_svg_matrix reference,gty_svg_style inherited,unsigned *visits,gty_svg_box *out) {
    gty_svg_box result = {0}; gty_status status = bounds_walk(o,index,reference,gty_svg_identity(),inherited,own,NULL,0u,visits,true,&result);
    if (status == GTY_OK) *out = result;
    return status;
}
