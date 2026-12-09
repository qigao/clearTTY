#include "svg_private.h"
#include "svg_math.h"
#include "svg_arcs.h"
#include FT_STROKER_H
#include FT_OUTLINE_H
#include <math.h>

enum { STROKE_COORDINATES = 1<<24,STROKE_SCALE = 4096,STROKE_POINT_WORK = 128,STROKE_CURVE_PARTS = 8,STROKE_GEOMETRY_WORK = 4,ROUND_CAP_POINTS = 49 };
static cleartty_status ft_status(FT_Error error) { return error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : error ? CLEARTTY_INVALID_DATA : CLEARTTY_OK; }
static bool zero_contour(const svg_point *points,unsigned begin,unsigned end) {
    for (unsigned i = begin+1u; i <= end; ++i) if (points[i].x != points[begin].x || points[i].y != points[begin].y) return false;
    return true;
}
static void cap_point(FT_Outline *out,double x,double y,unsigned char tag) {
    out->points[out->n_points] = (FT_Vector){(FT_Pos)llround(x),(FT_Pos)llround(y)};
    out->tags[out->n_points++] = tag;
}
typedef struct stroke_xy { double x,y; } stroke_xy;
static cleartty_status curve_points(FT_Outline *out,const stroke_xy *p,unsigned degree,unsigned depth,unsigned limit) {
    if (!depth) {
        if (degree > limit-(unsigned)out->n_points) return CLEARTTY_CAPACITY_EXCEEDED;
        for (unsigned i = 1; i <= degree; ++i) cap_point(out,p[i].x,p[i].y,i == degree ? FT_CURVE_TAG_ON : degree == 2u ? FT_CURVE_TAG_CONIC : FT_CURVE_TAG_CUBIC);
        return CLEARTTY_OK;
    }
    stroke_xy q[4],left[4],right[4]; for (unsigned i = 0; i <= degree; ++i) q[i] = p[i];
    left[0] = q[0]; right[degree] = q[degree];
    for (unsigned level = 1; level <= degree; ++level) {
        for (unsigned i = 0; i <= degree-level; ++i) q[i] = (stroke_xy){.5*(q[i].x+q[i+1u].x),.5*(q[i].y+q[i+1u].y)};
        left[level] = q[0]; right[degree-level] = q[degree-level];
    }
    cleartty_status status = curve_points(out,left,degree,depth-1u,limit);
    return status == CLEARTTY_OK ? curve_points(out,right,degree,depth-1u,limit) : status;
}
static cleartty_status refine_outline(const FT_Outline *raw,FT_Outline *out,unsigned limit) {
    unsigned start = 0u;
    for (unsigned c = 0; c < (unsigned)raw->n_contours; ++c) {
        unsigned end = raw->contours[c];
        if ((unsigned)out->n_points == limit) return CLEARTTY_CAPACITY_EXCEEDED;
        if (FT_CURVE_TAG(raw->tags[start]) != FT_CURVE_TAG_ON) return CLEARTTY_INVALID_DATA;
        stroke_xy previous = {(double)raw->points[start].x,(double)raw->points[start].y};
        cap_point(out,previous.x,previous.y,FT_CURVE_TAG_ON);
        for (unsigned i = start+1u; i <= end;) {
            unsigned tag = FT_CURVE_TAG(raw->tags[i]),degree = tag == FT_CURVE_TAG_ON ? 1u : tag == FT_CURVE_TAG_CONIC ? 2u : 3u;
            stroke_xy curve[4]; curve[0] = previous;
            /* FT can close a contour with controls and an implicit start endpoint. */
            for (unsigned j = 1; j <= degree; ++j) { unsigned at = i+j-1u <= end ? i+j-1u : start; curve[j] = (stroke_xy){(double)raw->points[at].x,(double)raw->points[at].y}; }
            cleartty_status status = curve_points(out,curve,degree,degree == 1u ? 0u : 3u,limit); if (status != CLEARTTY_OK) return status;
            previous = curve[degree]; i += degree;
        }
        out->contours[out->n_contours++] = (unsigned short)(out->n_points-1u); start = end+1u;
    }
    return CLEARTTY_OK;
}
static void zero_cap(FT_Outline *out,FT_Vector center,double radius,bool round) {
    if (!round) {
        cap_point(out,(double)center.x-radius,(double)center.y-radius,FT_CURVE_TAG_ON); cap_point(out,(double)center.x-radius,(double)center.y+radius,FT_CURVE_TAG_ON);
        cap_point(out,(double)center.x+radius,(double)center.y+radius,FT_CURVE_TAG_ON); cap_point(out,(double)center.x+radius,(double)center.y-radius,FT_CURVE_TAG_ON);
    } else {
        const double step = -3.14159265358979323846/8.,k = 4./3.*tan(step/4.);
        cap_point(out,(double)center.x+radius,(double)center.y,FT_CURVE_TAG_ON);
        for (unsigned i = 0; i < 16u; ++i) {
            double a = i*step,b = (i+1u)*step,ca = cos(a),sa = sin(a),cb = cos(b),sb = sin(b);
            cap_point(out,(double)center.x+radius*(ca-k*sa),(double)center.y+radius*(sa+k*ca),FT_CURVE_TAG_CUBIC);
            cap_point(out,(double)center.x+radius*(cb+k*sb),(double)center.y+radius*(sb-k*cb),FT_CURVE_TAG_CUBIC);
            cap_point(out,(double)center.x+radius*cb,(double)center.y+radius*sb,FT_CURVE_TAG_ON);
        }
    }
    out->contours[out->n_contours++] = (unsigned short)(out->n_points-1u);
}
static void half_cap(FT_Outline *out,FT_Vector center,double radius,bool round,double angle,bool start) {
    double tx = cos(angle),ty = sin(angle),sign = start ? -1. : 1.;
    if (!round) {
        double nx = -ty*radius*sign,ny = tx*radius*sign,dx = tx*radius*sign,dy = ty*radius*sign;
        cap_point(out,(double)center.x+nx,(double)center.y+ny,FT_CURVE_TAG_ON); cap_point(out,(double)center.x+nx+dx,(double)center.y+ny+dy,FT_CURVE_TAG_ON);
        cap_point(out,(double)center.x-nx+dx,(double)center.y-ny+dy,FT_CURVE_TAG_ON); cap_point(out,(double)center.x-nx,(double)center.y-ny,FT_CURVE_TAG_ON);
    } else {
        const double pi = 3.14159265358979323846,step = -pi/8.,k = 4./3.*tan(step/4.); double first = angle+sign*pi/2.;
        cap_point(out,(double)center.x+radius*cos(first),(double)center.y+radius*sin(first),FT_CURVE_TAG_ON);
        for (unsigned i = 0; i < 8u; ++i) {
            double a = first+i*step,b = first+(i+1u)*step,ca = cos(a),sa = sin(a),cb = cos(b),sb = sin(b);
            cap_point(out,(double)center.x+radius*(ca-k*sa),(double)center.y+radius*(sa+k*ca),FT_CURVE_TAG_CUBIC);
            cap_point(out,(double)center.x+radius*(cb+k*sb),(double)center.y+radius*(sb-k*cb),FT_CURVE_TAG_CUBIC);
            cap_point(out,(double)center.x+radius*cb,(double)center.y+radius*sb,FT_CURVE_TAG_ON);
        }
    }
    out->contours[out->n_contours++] = (unsigned short)(out->n_points-1u);
}
cleartty_status svg_stroke_width(svg_font *o,svg_style style,double *out) {
    double width = style.stroke_width;
    if (style.stroke_math.count) {
        double reference; cleartty_status status = svg_viewport_diagonal(o,&reference); if (status != CLEARTTY_OK) return status;
        if (reference > 1e12) return CLEARTTY_CAPACITY_EXCEEDED;
        status = svg_math_evaluate(o,style.stroke_math,reference,&width); if (status != CLEARTTY_OK) return status;
        if (width < 0.) return CLEARTTY_INVALID_DATA; if (width > 1e7) return CLEARTTY_CAPACITY_EXCEEDED;
    } else if (width != 0. && style.stroke_percent) {
        double reference; cleartty_status status = svg_viewport_diagonal(o,&reference); if (status != CLEARTTY_OK) return status; width *= reference;
        if (!isfinite(width) || width == 0.) return CLEARTTY_CAPACITY_EXCEEDED;
    }
    *out = width; return CLEARTTY_OK;
}
static cleartty_status arcs_join(svg_font *o,svg_arcs_end in,svg_arcs_end next,svg_point at,svg_point origin,double scale,double radius,double limit,FT_Outline *out) {
    cleartty_status status = svg_take_work(o,256u); if (status != CLEARTTY_OK) return status;
    svg_arcs_plan plan; status = svg_arcs_make(in,next,radius/scale,limit,.125/radius,&plan); if (status != CLEARTTY_OK) return status;
    svg_direction center = {(at.x-origin.x)*scale,(at.y-origin.y)*scale}; unsigned visits;
    status = svg_arcs_emit(&plan,center,radius,.5/radius,out,SVG_POINTS,SVG_CONTOURS,&visits); if (status != CLEARTTY_OK) return status;
    return svg_take_work(o,4u*(uint64_t)visits);
}
static cleartty_status arcs_contour(svg_font *o,svg_path_view path,unsigned start,unsigned end,bool closed,svg_style style,svg_point origin,double scale,double radius,FT_Outline *out) {
    svg_arcs_end first = {0},last = {0}; unsigned previous = start,i = start+1u; bool closing = closed;
    while (i <= end || closing) {
        svg_point curve[4]; unsigned degree;
        curve[0] = path.points[previous];
        if (i <= end) {
            degree = path.points[i].tag == FT_CURVE_TAG_ON ? 1u : path.points[i].tag == FT_CURVE_TAG_CONIC ? 2u : 3u;
            for (unsigned j = 1; j <= degree; ++j) curve[j] = path.points[i+j-1u];
            previous = i+degree-1u; i += degree;
        } else { closing = false; degree = 1u; curve[1] = path.points[start]; }
        cleartty_status status = svg_take_work(o,128u); if (status != CLEARTTY_OK) return status;
        svg_arcs_end begin,finish; status = svg_arcs_endpoint(curve,degree,true,&begin); if (status != CLEARTTY_OK) return status;
        status = svg_arcs_endpoint(curve,degree,false,&finish); if (status != CLEARTTY_OK) return status;
        if (!begin.present) continue; /* Point-like commands do not add a corner. */
        if (!last.present) first = begin;
        else if (!curve[0].continuous) { status = arcs_join(o,last,begin,curve[0],origin,scale,radius,style.miter,out); if (status != CLEARTTY_OK) return status; }
        last = finish;
    }
    if (!first.present) return CLEARTTY_OK;
    if (closed) return path.points[start].continuous ? CLEARTTY_OK : arcs_join(o,last,first,path.points[start],origin,scale,radius,style.miter,out);
    if (style.linecap) {
        unsigned cap_points = style.linecap == 1u ? 25u : 4u;
        if ((unsigned)out->n_points > SVG_POINTS-2u*cap_points || (unsigned)out->n_contours > SVG_CONTOURS-2u) return CLEARTTY_CAPACITY_EXCEEDED;
        cleartty_status status = svg_take_work(o,2u*cap_points); if (status != CLEARTTY_OK) return status;
        FT_Vector a = {(FT_Pos)llround((path.points[start].x-origin.x)*scale),(FT_Pos)llround((path.points[start].y-origin.y)*scale)},b = {(FT_Pos)llround((path.points[end].x-origin.x)*scale),(FT_Pos)llround((path.points[end].y-origin.y)*scale)};
        half_cap(out,a,radius,style.linecap == 1u,atan2(first.tangent.y,first.tangent.x),true); half_cap(out,b,radius,style.linecap == 1u,atan2(last.tangent.y,last.tangent.x),false);
    }
    return CLEARTTY_OK;
}
static cleartty_status build_outline(svg_font *o,unsigned index,svg_style style,svg_matrix m,FT_Outline *out,svg_path_view *geometry) {
    *out = (FT_Outline){0}; const svg_node *n = &o->nodes[index];
    if (svg_stroke_zero(style)) return CLEARTTY_OK;
    svg_primitive_storage storage; svg_geometry used;
    cleartty_status geometry_status = svg_geometry_get(o,n,style,&storage,&used); if (geometry_status != CLEARTTY_OK) return geometry_status;
    if (!used.path.point_count || used.paint_empty) return CLEARTTY_OK;
    double width; cleartty_status width_status = svg_stroke_width(o,style,&width); if (width_status != CLEARTTY_OK) return width_status;
    if (width == 0.) return CLEARTTY_OK;
    svg_path_view source = used.path;
    if (svg_vector_stroke(style)) {
        double det; cleartty_status det_status = svg_determinant(m,&det); if (det_status != CLEARTTY_OK) return det_status;
        if (det == 0.) return CLEARTTY_OK; /* SVG does not display an exactly singular transform. */
        double sx = (double)o->face->size->metrics.x_scale/(65536.*64.),sy = (double)o->face->size->metrics.y_scale/(65536.*64.);
        if (!isfinite(sx) || !isfinite(sy) || sx <= 0. || sy <= 0.) return CLEARTTY_CAPACITY_EXCEEDED;
        svg_matrix host = {m.xx/sx,m.xy/sx,m.yx/sy,m.yy/sy,0,0}; svg_point origin = source.points[0];
        cleartty_status status = svg_take_work(o,(uint64_t)source.point_count*64u); if (status != CLEARTTY_OK) return status;
        for (unsigned i = 0; i < source.point_count; ++i) {
            double dx = source.points[i].x-origin.x,dy = source.points[i].y-origin.y;
            double x = fma(host.xx,dx,host.xy*dy),y = fma(host.yx,dx,host.yy*dy);
            if (!isfinite(x) || !isfinite(y) || fabs(x) > 1e12 || fabs(y) > 1e12 || ((dx != 0. || dy != 0.) && x == 0. && y == 0.)) return CLEARTTY_CAPACITY_EXCEEDED;
            if (i && (source.points[i].x != source.points[i-1u].x || source.points[i].y != source.points[i-1u].y) &&
                x == o->stroke_points[i-1u].x && y == o->stroke_points[i-1u].y) return CLEARTTY_CAPACITY_EXCEEDED;
            o->stroke_points[i] = (svg_point){x,y,source.points[i].tag,source.points[i].vertex,source.points[i].continuous};
        }
        unsigned start = 0u;
        for (unsigned c = 0; c < source.contour_count; ++c) {
            unsigned end = source.contours[c];
            if (source.closed[c] && (source.points[end].x != source.points[start].x || source.points[end].y != source.points[start].y) &&
                o->stroke_points[end].x == o->stroke_points[start].x && o->stroke_points[end].y == o->stroke_points[start].y) return CLEARTTY_CAPACITY_EXCEEDED;
            start = end+1u;
        }
        double ox = fma(m.xx,origin.x,fma(m.xy,origin.y,m.dx)),oy = fma(m.yx,origin.x,fma(m.yy,origin.y,m.dy));
        m = (svg_matrix){sx,0,0,sy,ox,oy}; source.points = o->stroke_points;
    }
    double scale = (double)STROKE_SCALE*fmax(hypot(m.xx,m.yx),hypot(m.xy,m.yy));
    if (!isfinite(scale)) return CLEARTTY_CAPACITY_EXCEEDED;
    if (scale == 0.) return CLEARTTY_OK; /* A collapsed affine map has no stroke area. */
    double radius = .5*width*scale,extent = radius*fmax(2.,style.miter);
    if (!isfinite(radius) || !isfinite(extent) || extent > (double)STROKE_COORDINATES || radius < .5 || style.miter > 32767.) return CLEARTTY_CAPACITY_EXCEEDED;
    radius = (double)llround(radius);
    extent = radius*fmax(2.,style.miter); if (extent > (double)STROKE_COORDINATES) return CLEARTTY_CAPACITY_EXCEEDED;
    svg_path_view path; cleartty_status status = svg_dash_path(o,index,style,scale/(double)STROKE_SCALE,source,&path); if (status != CLEARTTY_OK) return status;
    if (!path.point_count) return CLEARTTY_OK;
    status = svg_take_work(o,(uint64_t)path.point_count*STROKE_POINT_WORK); if (status != CLEARTTY_OK) return status;
    bool arcs = style.linejoin == SVG_JOIN_ARCS;
    unsigned ordinary_join = style.linejoin;
    if (arcs) {
        bool curved = false;
        for (unsigned i = 0; i < path.point_count; ++i) curved |= path.points[i].tag != FT_CURVE_TAG_ON;
        /* The draft defines two zero curvatures as miter-clip. Preserve that
         * existing exact stroker specialization for a wholly straight path. */
        if (!curved) { arcs = false; ordinary_join = SVG_JOIN_MITER_CLIP; }
    }
    const svg_point *points = path.points; svg_point origin = points[0];
    if (arcs) {
        /* Dash cuts and direction must not select a different integer grid.
         * Source endpoints are stable under reversal and Q degree elevation;
         * source controls and the first painted dash need not be. */
        origin = source.points[0];
        for (unsigned i = 1; i < source.point_count; ++i) if (source.points[i].tag == FT_CURVE_TAG_ON && (source.points[i].x < origin.x || (source.points[i].x == origin.x && source.points[i].y < origin.y))) origin = source.points[i];
    }
    for (unsigned i = 0; i < path.point_count; ++i) {
        double x = (points[i].x-origin.x)*scale,y = (points[i].y-origin.y)*scale;
        if (!isfinite(x) || !isfinite(y) || fabs(x)+extent > (double)STROKE_COORDINATES || fabs(y)+extent > (double)STROKE_COORDINATES) return CLEARTTY_CAPACITY_EXCEEDED;
        o->raster_points[i] = (FT_Vector){(FT_Pos)llround(x),(FT_Pos)llround(y)};
    }
    FT_Outline raw = {0},result = {0,0,o->raster_points,o->raster_tags,o->raster_contours,0}; bool raw_owned = false;
    FT_Stroker stroker = NULL; status = ft_status(FT_Stroker_New(o->face->glyph->library,&stroker)); if (status != CLEARTTY_OK) return status;
    static const FT_Stroker_LineCap caps[] = {FT_STROKER_LINECAP_BUTT,FT_STROKER_LINECAP_ROUND,FT_STROKER_LINECAP_SQUARE};
    static const FT_Stroker_LineJoin joins[] = {FT_STROKER_LINEJOIN_MITER_FIXED,FT_STROKER_LINEJOIN_ROUND,FT_STROKER_LINEJOIN_BEVEL,FT_STROKER_LINEJOIN_MITER_VARIABLE};
    FT_Stroker_Set(stroker,(FT_Fixed)radius,arcs ? FT_STROKER_LINECAP_BUTT : caps[style.linecap],arcs ? FT_STROKER_LINEJOIN_BEVEL : joins[ordinary_join],(FT_Fixed)llround(style.miter*65536.));
    unsigned start = 0u,zeros = 0u;
    for (unsigned contour = 0; contour < path.contour_count; ++contour) {
        unsigned end = path.contours[contour]; bool closed = path.closed[contour];
        if (zero_contour(points,start,end)) {
            if ((end != start || closed) && style.linecap) ++zeros;
        } else {
            bool smooth_closed = arcs && closed,open = false;
            for (unsigned i = start; smooth_closed && i <= end; ++i) if (points[i].tag == FT_CURVE_TAG_ON && !points[i].continuous) smooth_closed = false;
            if (!arcs) { status = ft_status(FT_Stroker_BeginSubPath(stroker,&o->raster_points[start],!closed)); if (status != CLEARTTY_OK) goto cleanup; }
            unsigned previous = start;
            for (unsigned i = start+1u; i <= end;) {
                unsigned degree = points[i].tag == FT_CURVE_TAG_ON ? 1u : points[i].tag == FT_CURVE_TAG_CONIC ? 2u : 3u;
                bool actual = false,small = true;
                for (unsigned j = i; j < i+degree; ++j) {
                    actual |= points[j].x != points[previous].x || points[j].y != points[previous].y;
                    FT_Pos dx = o->raster_points[j].x-o->raster_points[previous].x,dy = o->raster_points[j].y-o->raster_points[previous].y;
                    if (degree == 1u ? dx != 0 || dy != 0 : dx < -4 || dx > 4 || dy < -4 || dy > 4) small = false;
                }
                if (actual && small) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
                if (arcs && actual && !open) { status = ft_status(FT_Stroker_BeginSubPath(stroker,&o->raster_points[previous],!smooth_closed)); if (status != CLEARTTY_OK) goto cleanup; open = true; }
                unsigned from = previous; previous = i+degree-1u;
                if (!arcs || actual) {
                    if (degree == 1u) status = ft_status(FT_Stroker_LineTo(stroker,&o->raster_points[i]));
                    else if (degree == 2u && arcs) {
                        /* Exact degree elevation gives arcs one cubic offset
                         * convention for equivalent Q/C/elliptic curves. FT's
                         * conic and cubic offset approximations otherwise differ. */
                        svg_point a = points[from],b = points[i],z = points[i+1u];
                        FT_Vector c1 = {(FT_Pos)llround(fma(2./3.,b.x-a.x,a.x-origin.x)*scale),(FT_Pos)llround(fma(2./3.,b.y-a.y,a.y-origin.y)*scale)},c2 = {(FT_Pos)llround(fma(2./3.,b.x-z.x,z.x-origin.x)*scale),(FT_Pos)llround(fma(2./3.,b.y-z.y,z.y-origin.y)*scale)};
                        status = ft_status(FT_Stroker_CubicTo(stroker,&c1,&c2,&o->raster_points[i+1u]));
                    } else if (degree == 2u) status = ft_status(FT_Stroker_ConicTo(stroker,&o->raster_points[i],&o->raster_points[i+1u]));
                    else status = ft_status(FT_Stroker_CubicTo(stroker,&o->raster_points[i],&o->raster_points[i+1u],&o->raster_points[i+2u]));
                    if (status != CLEARTTY_OK) goto cleanup;
                }
                if (arcs && open && (i+degree > end || (!smooth_closed && !points[previous].continuous))) { status = ft_status(FT_Stroker_EndSubPath(stroker)); if (status != CLEARTTY_OK) goto cleanup; open = false; }
                i += degree;
            }
            if (closed && (points[end].x != points[start].x || points[end].y != points[start].y) && o->raster_points[end].x == o->raster_points[start].x && o->raster_points[end].y == o->raster_points[start].y) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
            if (arcs) {
                if (closed && !smooth_closed && (points[end].x != points[start].x || points[end].y != points[start].y)) {
                    status = ft_status(FT_Stroker_BeginSubPath(stroker,&o->raster_points[end],true)); if (status != CLEARTTY_OK) goto cleanup;
                    status = ft_status(FT_Stroker_LineTo(stroker,&o->raster_points[start])); if (status != CLEARTTY_OK) goto cleanup;
                    status = ft_status(FT_Stroker_EndSubPath(stroker)); if (status != CLEARTTY_OK) goto cleanup;
                }
            } else { status = ft_status(FT_Stroker_EndSubPath(stroker)); if (status != CLEARTTY_OK) goto cleanup; }
        }
        start = end+1u;
    }
    unsigned count = 0u,contours = 0u;
    status = ft_status(FT_Stroker_GetCounts(stroker,&count,&contours)); if (status != CLEARTTY_OK) goto cleanup;
    unsigned cap_points = path.caps ? style.linecap == 1u ? 50u : 8u : style.linecap == 1u ? ROUND_CAP_POINTS : 4u,cap_contours = path.caps ? 2u : 1u;
    if (zeros > SVG_CONTOURS/cap_contours || contours > SVG_CONTOURS-zeros*cap_contours || zeros > SVG_POINTS/cap_points || count > SVG_POINTS-zeros*cap_points) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    status = svg_take_work(o,STROKE_CURVE_PARTS*count+zeros*cap_points); if (status != CLEARTTY_OK) goto cleanup;
    if (count) {
        status = ft_status(FT_Outline_New(o->face->glyph->library,count,(int)contours,&raw)); if (status != CLEARTTY_OK) goto cleanup;
        raw_owned = true; raw.n_points = raw.n_contours = 0; FT_Stroker_Export(stroker,&raw);
    }
    status = refine_outline(&raw,&result,SVG_POINTS-zeros*cap_points); if (status != CLEARTTY_OK) goto cleanup;
    start = 0u;
    for (unsigned contour = 0; contour < path.contour_count && zeros; ++contour) {
        unsigned end = path.contours[contour];
        if ((end != start || path.closed[contour]) && zero_contour(points,start,end)) {
            FT_Vector center = {(FT_Pos)llround((points[start].x-origin.x)*scale),(FT_Pos)llround((points[start].y-origin.y)*scale)};
            if (path.caps) { half_cap(&result,center,radius,style.linecap == 1u,path.caps[contour].start,true); half_cap(&result,center,radius,style.linecap == 1u,path.caps[contour].end,false); }
            else zero_cap(&result,center,radius,style.linecap == 1u);
            --zeros;
        }
        start = end+1u;
    }
    if (arcs) {
        start = 0u;
        for (unsigned contour = 0; contour < path.contour_count; ++contour) {
            unsigned end = path.contours[contour];
            if (!zero_contour(points,start,end)) { status = arcs_contour(o,path,start,end,path.closed[contour],style,origin,scale,radius,&result); if (status != CLEARTTY_OK) goto cleanup; }
            start = end+1u;
        }
    }
    if (geometry) { status = svg_take_work(o,(uint64_t)result.n_points*STROKE_GEOMETRY_WORK); if (status != CLEARTTY_OK) goto cleanup; }
    double ox = m.xx*origin.x+m.xy*origin.y+m.dx,oy = m.yx*origin.x+m.yy*origin.y+m.dy;
    for (unsigned i = 0; i < (unsigned)result.n_points; ++i) {
        double x = fma(m.xx/scale,(double)result.points[i].x,fma(m.xy/scale,(double)result.points[i].y,ox));
        double y = -fma(m.yx/scale,(double)result.points[i].x,fma(m.yy/scale,(double)result.points[i].y,oy));
        if (!isfinite(x) || !isfinite(y) || x < -32767. || x > 32767. || y < -32767. || y > 32767.) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
        if (geometry) o->stroke_points[i] = (svg_point){.x = x, .y = -y, .tag = (char)FT_CURVE_TAG(result.tags[i])};
        result.points[i] = (FT_Vector){(FT_Pos)llround(x*64.),(FT_Pos)llround(y*64.)};
    }
    status = ft_status(FT_Outline_Check(&result));
cleanup:
    if (raw_owned) { FT_Error error = FT_Outline_Done(o->face->glyph->library,&raw); if (status == CLEARTTY_OK) status = ft_status(error); }
    FT_Stroker_Done(stroker); if (status == CLEARTTY_OK) { *out = result; if (geometry) *geometry = (svg_path_view){o->stroke_points,result.contours,NULL,NULL,result.n_points,result.n_contours}; } return status;
}
cleartty_status svg_stroke_outline(svg_font *o,unsigned index,svg_style style,svg_matrix matrix,FT_Outline *out) { return build_outline(o,index,style,matrix,out,NULL); }
cleartty_status svg_stroke_geometry(svg_font *o,unsigned index,svg_style style,svg_matrix matrix,svg_path_view *out) {
    FT_Outline outline; svg_path_view geometry = {0}; cleartty_status status = build_outline(o,index,style,matrix,&outline,&geometry); if (status == CLEARTTY_OK) *out = geometry; return status;
}
