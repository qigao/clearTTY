#include "svg_private.h"
#include "svg_math.h"
#include FT_OUTLINE_H
#include <math.h>
#include <float.h>
#include <string.h>

static bool gty_svg_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
gty_status gty_svg_determinant(gty_svg_matrix m,double *out) {
    double cross = m.xy*m.yx,det = fma(m.xx,m.yy,-cross)+fma(-m.xy,m.yx,cross);
    if (!isfinite(det) || (det == 0. && ((m.xx != 0. && m.yy != 0. && fabs(m.xx*m.yy) < DBL_MIN) ||
        (m.xy != 0. && m.yx != 0. && fabs(cross) < DBL_MIN)))) return GTY_CAPACITY_EXCEEDED;
    *out = det; return GTY_OK;
}
static void gty_svg_skip(gty_svg_numbers *n) { while (n->rest.len != 0u && gty_svg_space(*n->rest.data)) { ++n->rest.data; --n->rest.len; } }
static bool gty_svg_separator(gty_svg_numbers *n) {
    gty_svg_skip(n);
    if (n->rest.len != 0u && *n->rest.data == ',') {
        if (!n->comma) return false;
        ++n->rest.data; --n->rest.len; gty_svg_skip(n);
    }
    return n->rest.len != 0u;
}
bool gty_svg_numbers_end(gty_svg_numbers *n) { gty_svg_skip(n); return n->rest.len == 0u; }
bool gty_svg_number(gty_svg_numbers *n,double *out) {
    if (!gty_svg_separator(n)) return false;
    const char *p = n->rest.data,*start = p,*end = p+n->rest.len;
    bool negative = false,any = false,fraction = false;
    if (*p == '+' || *p == '-') { negative = *p == '-'; ++p; }
    double value = 0.; unsigned kept = 0u; int scale = 0,exponent = 0;
    while (p < end) {
        if (*p == '.' && !fraction) { fraction = true; ++p; continue; }
        if (*p < '0' || *p > '9') break;
        unsigned digit = (unsigned)(*p-'0'); any = true;
        if (kept == 0u && digit == 0u) { if (fraction) --scale; }
        else if (kept < 17u) { value = value*10.+digit; ++kept; if (fraction) --scale; }
        else if (!fraction) ++scale;
        ++p;
    }
    if (!any) return false;
    if (p < end && (*p == 'e' || *p == 'E')) {
        ++p; bool minus = false; if (p < end && (*p == '+' || *p == '-')) { minus = *p == '-'; ++p; }
        const char *digits = p;
        while (p < end && *p >= '0' && *p <= '9') {
            if (exponent > 100000) { n->status = GTY_CAPACITY_EXCEEDED; return false; }
            exponent = exponent*10+(*p-'0'); ++p;
        }
        if (p == digits) return false;
        if (minus) exponent = -exponent;
    }
    if (p-start > 128 || scale+exponent < -300 || scale+exponent > 300) { n->status = GTY_CAPACITY_EXCEEDED; return false; }
    value *= pow(10.,scale+exponent); if (negative) value = -value;
    if (!isfinite(value) || fabs(value) > 1e7) { n->status = GTY_CAPACITY_EXCEEDED; return false; }
    n->rest.data = p; n->rest.len = (size_t)(end-p); n->comma = true; *out = value; return true;
}
gty_svg_matrix gty_svg_identity(void) { return (gty_svg_matrix){1,0,0,1,0,0}; }
gty_status gty_svg_multiply(gty_svg_matrix a,gty_svg_matrix b,gty_svg_matrix *out) {
    gty_svg_matrix m = {a.xx*b.xx+a.xy*b.yx,a.xx*b.xy+a.xy*b.yy,a.yx*b.xx+a.yy*b.yx,a.yx*b.xy+a.yy*b.yy,
        a.xx*b.dx+a.xy*b.dy+a.dx,a.yx*b.dx+a.yy*b.dy+a.dy};
    const double fields[] = {m.xx,m.xy,m.yx,m.yy,m.dx,m.dy};
    for (unsigned i = 0u; i < 6u; ++i) if (!isfinite(fields[i]) || fabs(fields[i]) > 1e12) return GTY_CAPACITY_EXCEEDED;
    *out = m; return GTY_OK;
}
gty_status gty_svg_transform(vstr text,gty_svg_matrix *out) {
    const double pi = 3.14159265358979323846; gty_svg_matrix result = gty_svg_identity();
    gty_svg_numbers input = {text,false,GTY_OK}; bool first = true;
    while (!gty_svg_numbers_end(&input)) {
        if (!first && input.rest.data[0] == ',') { ++input.rest.data; --input.rest.len; gty_svg_skip(&input); }
        const char *name = input.rest.data; size_t length = 0u;
        while (length < input.rest.len && ((name[length] >= 'a' && name[length] <= 'z') || (name[length] >= 'A' && name[length] <= 'Z'))) ++length;
        if (length == 0u) return GTY_INVALID_DATA;
        input.rest.data += length; input.rest.len -= length; gty_svg_skip(&input);
        if (input.rest.len == 0u || *input.rest.data != '(') return GTY_INVALID_DATA;
        ++input.rest.data; --input.rest.len; input.comma = false;
        double v[6]; unsigned count = 0u; gty_svg_skip(&input);
        while (input.rest.len != 0u && *input.rest.data != ')') {
            if (count == 6u || !gty_svg_number(&input,&v[count++])) return input.status == GTY_OK ? GTY_INVALID_DATA : input.status;
            gty_svg_skip(&input);
        }
        if (input.rest.len == 0u) return GTY_INVALID_DATA;
        ++input.rest.data; --input.rest.len; gty_svg_matrix m = gty_svg_identity(); vstr function = vstr_from_buf(name,length);
        if (vstr_eq(function,vstr_from_cstr("matrix")) && count == 6u) m = (gty_svg_matrix){v[0],v[2],v[1],v[3],v[4],v[5]};
        else if (vstr_eq(function,vstr_from_cstr("translate")) && (count == 1u || count == 2u)) { m.dx = v[0]; m.dy = count == 2u ? v[1] : 0.; }
        else if (vstr_eq(function,vstr_from_cstr("scale")) && (count == 1u || count == 2u)) { m.xx = v[0]; m.yy = count == 2u ? v[1] : v[0]; }
        else if (vstr_eq(function,vstr_from_cstr("rotate")) && (count == 1u || count == 3u)) {
            double angle = fmod(v[0],360.)*pi/180.,c = cos(angle),s = sin(angle);
            m = (gty_svg_matrix){c,-s,s,c,0,0};
            if (count == 3u) { m.dx = v[1]-c*v[1]+s*v[2]; m.dy = v[2]-s*v[1]-c*v[2]; }
        } else if (vstr_eq(function,vstr_from_cstr("skewX")) && count == 1u) m.xy = tan(fmod(v[0],180.)*pi/180.);
        else if (vstr_eq(function,vstr_from_cstr("skewY")) && count == 1u) m.yx = tan(fmod(v[0],180.)*pi/180.);
        else return GTY_INVALID_DATA;
        gty_status status = gty_svg_multiply(result,m,&result); if (status != GTY_OK) return status;
        first = false;
    }
    *out = result; return GTY_OK;
}

typedef struct gty_svg_builder {
    gty_svg_node *node; gty_status *status;
    gty_svg_point *points; unsigned short *contours; bool *closed;
    unsigned *point_count,*contour_count,point_limit,contour_limit;
    double x,y,sx,sy,cx,cy,qx,qy; char previous; bool active;
} gty_svg_builder;
static gty_svg_builder document_builder(gty_svg_font *o,gty_svg_node *n) {
    gty_svg_builder b = {0}; b.node = n; b.status = &o->status;
    b.points = o->points; b.contours = o->contours; b.closed = o->closed;
    b.point_count = &o->point_count; b.contour_count = &o->contour_count;
    b.point_limit = GTY_SVG_POINTS; b.contour_limit = GTY_SVG_CONTOURS; return b;
}
static bool gty_svg_point_add(gty_svg_builder *b,double x,double y,char tag) {
    if (!isfinite(x) || !isfinite(y) || fabs(x) > 1e7 || fabs(y) > 1e7 || (*b->point_count) == b->point_limit) {
        (*b->status) = GTY_CAPACITY_EXCEEDED; return false;
    }
    b->points[(*b->point_count)++] = (gty_svg_point){x,y,tag,tag == FT_CURVE_TAG_ON,false}; ++b->node->points; return true;
}
static bool gty_svg_end_contour(gty_svg_builder *b,bool closed) {
    if (!b->active) return true;
    if ((*b->contour_count) == b->contour_limit) { (*b->status) = GTY_CAPACITY_EXCEEDED; return false; }
    b->closed[(*b->contour_count)] = closed;
    b->contours[(*b->contour_count)++] = (unsigned short)(b->node->points-1u); ++b->node->contours; b->active = false; return true;
}
static bool gty_svg_move(gty_svg_builder *b,double x,double y) {
    if (!gty_svg_end_contour(b,false) || !gty_svg_point_add(b,x,y,FT_CURVE_TAG_ON)) return false;
    b->active = true; b->x = b->sx = x; b->y = b->sy = y; return true;
}
static bool gty_svg_begin(gty_svg_builder *b) { return b->active || gty_svg_move(b,b->x,b->y); }
static bool gty_svg_line(gty_svg_builder *b,double x,double y) {
    if (!gty_svg_begin(b) || !gty_svg_point_add(b,x,y,FT_CURVE_TAG_ON)) return false;
    b->x = x; b->y = y; return true;
}
static bool gty_svg_cubic(gty_svg_builder *b,double x1,double y1,double x2,double y2,double x,double y) {
    if (!gty_svg_begin(b) || !gty_svg_point_add(b,x1,y1,FT_CURVE_TAG_CUBIC) || !gty_svg_point_add(b,x2,y2,FT_CURVE_TAG_CUBIC) || !gty_svg_point_add(b,x,y,FT_CURVE_TAG_ON)) return false;
    b->cx = x2; b->cy = y2; b->x = x; b->y = y; return true;
}
static bool gty_svg_quad(gty_svg_builder *b,double x1,double y1,double x,double y) {
    if (!gty_svg_begin(b) || !gty_svg_point_add(b,x1,y1,FT_CURVE_TAG_CONIC) || !gty_svg_point_add(b,x,y,FT_CURVE_TAG_ON)) return false;
    b->qx = x1; b->qy = y1; b->x = x; b->y = y; return true;
}
static bool gty_svg_arc(gty_svg_builder *b,double rx,double ry,double degrees,bool large,bool sweep,double x,double y) {
    const double pi = 3.14159265358979323846;
    if (b->x == x && b->y == y) return true;
    rx = fabs(rx); ry = fabs(ry); if (rx == 0. || ry == 0.) return gty_svg_line(b,x,y);
    double phi = fmod(degrees,360.)*pi/180.,c = cos(phi),s = sin(phi),dx = (b->x-x)/2.,dy = (b->y-y)/2.;
    double xp = c*dx+s*dy,yp = -s*dx+c*dy,u = xp/rx,v = yp/ry,lambda = u*u+v*v,factor;
    if (!isfinite(lambda) || lambda <= 0.) { (*b->status) = GTY_CAPACITY_EXCEEDED; return false; }
    /* SVG's radius normalization and zero-radius line semantics are specified
     * geometry, not recovery from malformed paths. */
    if (lambda > 1.) { double scale = sqrt(lambda); rx *= scale; ry *= scale; factor = 0.; }
    else factor = (large == sweep ? -1. : 1.)*sqrt((1.-lambda)/lambda);
    double cxp = factor*rx*yp/ry,cyp = -factor*ry*xp/rx;
    double cx = c*cxp-s*cyp+(b->x+x)/2.,cy = s*cxp+c*cyp+(b->y+y)/2.;
    double ux = (xp-cxp)/rx,uy = (yp-cyp)/ry,vx = (-xp-cxp)/rx,vy = (-yp-cyp)/ry;
    double angle = atan2(uy,ux),delta = atan2(ux*vy-uy*vx,ux*vx+uy*vy);
    if (!sweep && delta > 0.) delta -= 2.*pi;
    if (sweep && delta < 0.) delta += 2.*pi;
    unsigned segments = (unsigned)ceil(fabs(delta)/(pi/8.));
    if (segments == 0u || segments > GTY_SVG_ARC_SEGMENTS) { (*b->status) = GTY_CAPACITY_EXCEEDED; return false; }
    double step = delta/segments,k = 4./3.*tan(step/4.);
    for (unsigned i = 0u; i < segments; ++i) {
        double a = angle+i*step,z = a+step,ca = i ? cos(a) : ux,sa = i ? sin(a) : uy,cz = i+1u == segments ? vx : cos(z),sz = i+1u == segments ? vy : sin(z);
        double px = b->x,py = b->y;
        double qx = i+1u == segments ? x : cx+rx*c*cz-ry*s*sz,qy = i+1u == segments ? y : cy+rx*s*cz+ry*c*sz;
        unsigned first_point = (*b->point_count); double start_x = b->x,start_y = b->y;
        if (!gty_svg_cubic(b,px+k*(-rx*c*sa-ry*s*ca),py+k*(-rx*s*sa+ry*c*ca),
            qx-k*(-rx*c*sz-ry*s*cz),qy-k*(-rx*s*sz+ry*c*cz),qx,qy)) return false;
        bool nonzero = false;
        for (unsigned j = first_point; j < (*b->point_count); ++j) nonzero |= b->points[j].x != start_x || b->points[j].y != start_y;
        if (!nonzero) { (*b->status) = GTY_CAPACITY_EXCEEDED; return false; }
        if (i+1u != segments) { b->points[(*b->point_count)-1u].vertex = false; b->points[(*b->point_count)-1u].continuous = true; }
    }
    return true;
}
static bool gty_svg_flag(gty_svg_numbers *n,bool *out) {
    if (!gty_svg_separator(n) || (*n->rest.data != '0' && *n->rest.data != '1')) return false;
    *out = *n->rest.data == '1'; ++n->rest.data; --n->rest.len; n->comma = true; return true;
}
static void classify_fill(gty_svg_node *n,const gty_svg_point *p,const unsigned short *contours) {
    n->fill_empty = true; unsigned start = 0u;
    for (unsigned c = 0; c < n->contours; ++c) {
        unsigned end = contours[c],second = start;
        while (second <= end && p[second].x == p[start].x && p[second].y == p[start].y) ++second;
        if (second <= end) for (unsigned i = second+1u; i <= end; ++i) {
            double ax = p[second].x-p[start].x,ay = p[second].y-p[start].y,bx = p[i].x-p[start].x,by = p[i].y-p[start].y;
            double a = ax*by,b = ay*bx;
            if (a != b || fma(ax,by,-a) != fma(ay,bx,-b)) { n->fill_empty = false; return; }
        }
        start = end+1u;
    }
}
gty_status gty_svg_path(gty_svg_font *owner,gty_svg_node *node,vstr data) {
    gty_svg_builder b = document_builder(owner,node);
    gty_svg_numbers n = {data,false,GTY_OK}; char command = 0; bool first = true;
    while (!gty_svg_numbers_end(&n)) {
        char next = n.rest.data[0]; bool letter = (next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z');
        if (letter) { command = next; ++n.rest.data; --n.rest.len; n.comma = false; }
        else if (command == 0) goto invalid;
        bool relative = command >= 'a' && command <= 'z'; char op = relative ? (char)(command-'a'+'A') : command;
        if (first && op != 'M') goto invalid;
        first = false;
        double v[6],x = relative ? b.x : 0.,y = relative ? b.y : 0.;
        if (op == 'Z') {
            if (!letter || !gty_svg_end_contour(&b,true)) goto invalid;
            b.x = b.sx; b.y = b.sy; b.previous = op; command = 0; continue;
        }
        unsigned count = op == 'H' || op == 'V' ? 1u : op == 'M' || op == 'L' || op == 'T' ? 2u : op == 'S' || op == 'Q' ? 4u : op == 'C' ? 6u : op == 'A' ? 3u : 0u;
        if (count == 0u) goto invalid;
        for (unsigned i = 0u; i < count; ++i) if (!gty_svg_number(&n,&v[i])) goto invalid;
        bool ok = false;
        if (op == 'M') { ok = gty_svg_move(&b,v[0]+x,v[1]+y); command = relative ? 'l' : 'L'; }
        else if (op == 'L') ok = gty_svg_line(&b,v[0]+x,v[1]+y);
        else if (op == 'H') ok = gty_svg_line(&b,v[0]+x,b.y);
        else if (op == 'V') ok = gty_svg_line(&b,b.x,v[0]+y);
        else if (op == 'C') ok = gty_svg_cubic(&b,v[0]+x,v[1]+y,v[2]+x,v[3]+y,v[4]+x,v[5]+y);
        else if (op == 'S') ok = gty_svg_cubic(&b,b.previous == 'C' || b.previous == 'S' ? 2.*b.x-b.cx : b.x,
            b.previous == 'C' || b.previous == 'S' ? 2.*b.y-b.cy : b.y,v[0]+x,v[1]+y,v[2]+x,v[3]+y);
        else if (op == 'Q') ok = gty_svg_quad(&b,v[0]+x,v[1]+y,v[2]+x,v[3]+y);
        else if (op == 'T') ok = gty_svg_quad(&b,b.previous == 'Q' || b.previous == 'T' ? 2.*b.x-b.qx : b.x,
            b.previous == 'Q' || b.previous == 'T' ? 2.*b.y-b.qy : b.y,v[0]+x,v[1]+y);
        else {
            bool large,sweep; double end_x,end_y;
            if (!gty_svg_flag(&n,&large) || !gty_svg_flag(&n,&sweep) || !gty_svg_number(&n,&end_x) || !gty_svg_number(&n,&end_y)) goto invalid;
            ok = gty_svg_arc(&b,v[0],v[1],v[2],large,sweep,end_x+x,end_y+y);
        }
        if (!ok) goto invalid;
        b.previous = op;
    }
    if (!gty_svg_end_contour(&b,false)) goto invalid;
    classify_fill(node,b.points+node->point_start,b.contours+node->contour_start);
    return GTY_OK;
invalid:
    return owner->status != GTY_OK ? owner->status : n.status != GTY_OK ? n.status : GTY_INVALID_DATA;
}
static gty_status build_shape(gty_svg_builder b,unsigned shape,const double *v,unsigned specified,vstr points) {
    gty_svg_node *node = b.node; bool ok = true,smooth = false; unsigned begin = *b.point_count;
    if (shape == GTY_SVG_LINE) ok = gty_svg_move(&b,v[0],v[1]) && gty_svg_line(&b,v[2],v[3]);
    else if (shape == GTY_SVG_POLYGON || shape == GTY_SVG_POLYLINE) {
        gty_svg_numbers n = {points,false,GTY_OK}; bool first = true;
        while (!gty_svg_numbers_end(&n)) {
            double x,y; if (!gty_svg_number(&n,&x) || !gty_svg_number(&n,&y)) return n.status == GTY_OK ? GTY_INVALID_DATA : n.status;
            if (!(first ? gty_svg_move(&b,x,y) : gty_svg_line(&b,x,y))) return (*b.status);
            first = false;
        }
    } else if (shape == GTY_SVG_RECT) {
        double x = v[0],y = v[1],w = v[2],h = v[3],rx = (specified&16u) != 0u ? v[4] : v[5],ry = (specified&32u) != 0u ? v[5] : v[4];
        if (w < 0. || h < 0. || rx < 0. || ry < 0.) return GTY_INVALID_DATA;
        node->paint_empty = w == 0. || h == 0.;
        rx = fmin(rx,w/2.); ry = fmin(ry,h/2.); /* SVG rounded-rectangle radius semantics. */
        if (rx == 0. || ry == 0.) ok = gty_svg_move(&b,x,y) && gty_svg_line(&b,x+w,y) && gty_svg_line(&b,x+w,y+h) && gty_svg_line(&b,x,y+h);
        else { smooth = true; ok = gty_svg_move(&b,x+rx,y) && gty_svg_line(&b,x+w-rx,y) && gty_svg_arc(&b,rx,ry,0.,false,true,x+w,y+ry) &&
            gty_svg_line(&b,x+w,y+h-ry) && gty_svg_arc(&b,rx,ry,0.,false,true,x+w-rx,y+h) && gty_svg_line(&b,x+rx,y+h) &&
            gty_svg_arc(&b,rx,ry,0.,false,true,x,y+h-ry) && gty_svg_line(&b,x,y+ry) && gty_svg_arc(&b,rx,ry,0.,false,true,x+rx,y); }
    } else {
        double rx = v[2],ry = shape == GTY_SVG_CIRCLE ? v[2] : v[3],x = v[0],y = v[1];
        if (rx < 0. || ry < 0.) return GTY_INVALID_DATA;
        node->paint_empty = rx == 0. || ry == 0.;
        /* Degenerate primitives still contribute positioned geometry bounds. */
        if (rx == 0. || ry == 0.) ok = gty_svg_move(&b,x-rx,y-ry) && gty_svg_line(&b,x+rx,y+ry);
        else { smooth = true; ok = gty_svg_move(&b,x+rx,y) && gty_svg_arc(&b,rx,ry,0.,false,true,x,y+ry) &&
            gty_svg_arc(&b,rx,ry,0.,false,true,x-rx,y) && gty_svg_arc(&b,rx,ry,0.,false,true,x,y-ry) && gty_svg_arc(&b,rx,ry,0.,false,true,x+rx,y); }
    }
    if (!ok || !gty_svg_end_contour(&b,shape != GTY_SVG_POLYLINE && shape != GTY_SVG_LINE)) return (*b.status);
    if (smooth) for (unsigned i = begin; i < (*b.point_count); ++i) if (b.points[i].tag == FT_CURVE_TAG_ON) b.points[i].continuous = true;
    classify_fill(node,b.points+node->point_start,b.contours+node->contour_start);
    return GTY_OK;
}

gty_status gty_svg_shape(gty_svg_font *owner,gty_svg_node *node,unsigned shape,const double *v,unsigned specified,vstr points) {
    return build_shape(document_builder(owner,node),shape,v,specified,points);
}

static bool marker_direction(const gty_svg_point *points,unsigned start,unsigned end,bool outgoing,gty_svg_direction *direction) {
    if (outgoing) {
        for (unsigned i = start+1u; i <= end; ++i) if (points[i].x != points[start].x || points[i].y != points[start].y) {
            *direction = (gty_svg_direction){points[i].x-points[start].x,points[i].y-points[start].y}; return true;
        }
    } else {
        for (unsigned i = end; i > start; --i) if (points[i-1u].x != points[end].x || points[i-1u].y != points[end].y) {
            *direction = (gty_svg_direction){points[end].x-points[i-1u].x,points[end].y-points[i-1u].y}; return true;
        }
    }
    return false;
}
/* A zero segment starts in the preceding nonzero segment's end direction and
 * ends in the following segment's start direction. Filling each vertex's missing
 * incoming from its predecessor would incorrectly bisect across a zero segment. */
static void marker_zero_directions(gty_svg_vertex *v,unsigned count,bool closed) {
    bool have = false; gty_svg_direction angle = {1.,0.};
    if (closed) for (unsigned i = 0; i < count; ++i) if (v[i].flags&GTY_SVG_VERTEX_IN) { angle = v[i].incoming; have = true; }
    for (unsigned i = 0; i < count; ++i) {
        if (v[i].flags&GTY_SVG_VERTEX_IN) { angle = v[i].incoming; have = true; }
        if (!(v[i].flags&GTY_SVG_VERTEX_OUT) && have) { v[i].outgoing = angle; v[i].flags |= GTY_SVG_VERTEX_OUT_RESOLVED; }
    }
    have = false;
    if (closed) for (unsigned i = count; i; --i) if (v[i-1u].flags&GTY_SVG_VERTEX_OUT) { angle = v[i-1u].outgoing; have = true; }
    for (unsigned i = count; i; --i) {
        gty_svg_vertex *p = &v[i-1u];
        if (p->flags&GTY_SVG_VERTEX_OUT) { angle = p->outgoing; have = true; }
        if (!(p->flags&GTY_SVG_VERTEX_IN) && have) { p->incoming = angle; p->flags |= GTY_SVG_VERTEX_IN_RESOLVED; }
        if (!(p->flags&GTY_SVG_VERTEX_OUT_RESOLVED) && have) { p->outgoing = angle; p->flags |= GTY_SVG_VERTEX_OUT_RESOLVED; }
    }
    have = false;
    for (unsigned i = 0; i < count; ++i) {
        if (v[i].flags&GTY_SVG_VERTEX_IN) { angle = v[i].incoming; have = true; }
        if (!(v[i].flags&GTY_SVG_VERTEX_IN_RESOLVED) && have) { v[i].incoming = angle; v[i].flags |= GTY_SVG_VERTEX_IN_RESOLVED; }
        /* Wholly zero geometry has the specified +x direction. */
        if (!(v[i].flags&GTY_SVG_VERTEX_IN_RESOLVED)) v[i].incoming = (gty_svg_direction){1.,0.};
        if (!(v[i].flags&GTY_SVG_VERTEX_OUT_RESOLVED)) v[i].outgoing = (gty_svg_direction){1.,0.};
    }
}
static gty_status compile_vertices(gty_svg_node *n,gty_svg_path_view path,gty_svg_vertex *vertices,unsigned *count,unsigned limit) {
    unsigned first = (*count),start = 0u;
    const gty_svg_point *p = path.points;
    for (unsigned contour = 0; contour < n->contours; ++contour) {
        unsigned end = path.contours[contour],base = (*count),current;
        bool closed = path.closed[contour];
        if ((*count) == limit) return GTY_CAPACITY_EXCEEDED;
        current = (*count)++;
        vertices[current] = (gty_svg_vertex){p[start].x,p[start].y,{0},{0},GTY_SVG_MARK_MID,(closed ? GTY_SVG_VERTEX_CLOSED : 0u)|GTY_SVG_SUBPATH_START};
        unsigned previous = start;
        for (unsigned at = start+1u; at <= end;) {
            unsigned degree = p[at].tag == FT_CURVE_TAG_ON ? 1u : p[at].tag == FT_CURVE_TAG_CONIC ? 2u : 3u,last = at+degree-1u;
            gty_svg_direction incoming = {0},outgoing = {0};
            bool out_defined = marker_direction(p,previous,last,true,&outgoing),in_defined = marker_direction(p,previous,last,false,&incoming);
            if (!(vertices[current].flags&GTY_SVG_VERTEX_OUT) && out_defined) {
                vertices[current].outgoing = outgoing; vertices[current].flags |= GTY_SVG_VERTEX_OUT|GTY_SVG_VERTEX_OUT_RESOLVED;
            }
            if (p[last].vertex) {
                if ((*count) == limit) return GTY_CAPACITY_EXCEEDED;
                unsigned flags = (closed ? GTY_SVG_VERTEX_CLOSED : 0u)|(in_defined ? GTY_SVG_VERTEX_IN|GTY_SVG_VERTEX_IN_RESOLVED : 0u);
                current = (*count)++; vertices[current] = (gty_svg_vertex){p[last].x,p[last].y,incoming,{0},GTY_SVG_MARK_MID,flags};
            }
            previous = last; at = last+1u;
        }
        if (closed) {
            if (p[end].x != p[start].x || p[end].y != p[start].y) {
                gty_svg_direction angle = {p[start].x-p[end].x,p[start].y-p[end].y};
                vertices[current].outgoing = vertices[base].incoming = angle;
                vertices[current].flags |= GTY_SVG_VERTEX_OUT|GTY_SVG_VERTEX_OUT_RESOLVED;
                vertices[base].flags |= GTY_SVG_VERTEX_IN|GTY_SVG_VERTEX_IN_RESOLVED;
            }
        } else vertices[current].flags |= GTY_SVG_SUBPATH_END;
        marker_zero_directions(vertices+base,(*count)-base,closed);
        if (closed) {
            if ((*count) == limit) return GTY_CAPACITY_EXCEEDED;
            vertices[(*count)] = vertices[base];
            vertices[(*count)++].flags = (vertices[base].flags&~(unsigned)GTY_SVG_SUBPATH_START)|GTY_SVG_SUBPATH_END;
        }
        start = end+1u;
    }
    n->vertex_start = first; n->vertices = (*count)-first;
    if (n->vertices) { vertices[first].roles = GTY_SVG_MARK_START; vertices[(*count)-1u].roles = GTY_SVG_MARK_END; if (n->vertices == 1u) vertices[first].roles |= GTY_SVG_MARK_START; }
    return GTY_OK;
}

gty_status gty_svg_compile_vertices(gty_svg_font *o,gty_svg_node *n) {
    gty_svg_path_view path = {o->points+n->point_start,o->contours+n->contour_start,o->closed+n->contour_start,NULL,n->points,n->contours};
    return compile_vertices(n,path,o->vertices,&o->vertex_count,GTY_SVG_VERTICES);
}
gty_status gty_svg_geometry_get(gty_svg_font *o,const gty_svg_node *n,gty_svg_style style,gty_svg_primitive_storage *storage,gty_svg_geometry *out) {
    static const unsigned properties[][6] = {
        {0}, {GTY_SVG_GEOM_X,GTY_SVG_GEOM_Y,GTY_SVG_GEOM_WIDTH,GTY_SVG_GEOM_HEIGHT,GTY_SVG_GEOM_RX,GTY_SVG_GEOM_RY},
        {GTY_SVG_GEOM_CX,GTY_SVG_GEOM_CY,GTY_SVG_GEOM_R}, {GTY_SVG_GEOM_CX,GTY_SVG_GEOM_CY,GTY_SVG_GEOM_RX,GTY_SVG_GEOM_RY}
    };
    unsigned kind = n->primitive.kind,count = kind == GTY_SVG_RECT ? 6u : kind == GTY_SVG_CIRCLE ? 3u : 4u,selected = 0u;
    if (kind >= GTY_SVG_RECT && kind <= GTY_SVG_ELLIPSE) for (unsigned i = 0u; i < count; ++i) if (n->geometry_style&(1u<<properties[kind][i])) selected |= 1u<<i;
    if (!kind || (n->primitive.cached && !selected)) {
        *out = (gty_svg_geometry){{o->points+n->point_start,o->contours+n->contour_start,o->closed+n->contour_start,NULL,n->points,n->contours},o->vertices+n->vertex_start,n->vertices,n->paint_empty,n->fill_empty};
        return GTY_OK;
    }
    if (kind != GTY_SVG_RECT && kind != GTY_SVG_CIRCLE && kind != GTY_SVG_ELLIPSE && kind != GTY_SVG_LINE) return GTY_INVALID_DATA;
    gty_svg_primitive selected_declaration = n->primitive;
    for (unsigned i = 0u; i < count; ++i) if (selected&(1u<<i)) {
        gty_svg_tile_length value = style.geometry[properties[kind][i]]; unsigned bit = 1u<<i;
        selected_declaration.values[i] = value.value; selected_declaration.math[i] = value.math; selected_declaration.specified |= bit;
        selected_declaration.percent = (selected_declaration.percent&~bit)|(value.unit == GTY_SVG_TILE_PERCENT ? bit : 0u);
        selected_declaration.autos = (selected_declaration.autos&~bit)|(value.unit == GTY_SVG_TILE_AUTO ? bit : 0u);
    }
    const gty_svg_primitive *declaration = &selected_declaration; double values[6] = {0};
    for (unsigned i = 0u; i < count; ++i) {
        if (declaration->autos&(1u<<i)) continue;
        double value = declaration->values[i],reference = 1.; bool percent = (declaration->percent&(1u<<i)) != 0u;
        if (percent || declaration->math[i].count) {
            gty_status status = kind == GTY_SVG_CIRCLE && i == 2u ? gty_svg_viewport_diagonal(o,&reference) : gty_svg_viewport_dimension(o,(i&1u) != 0u,&reference);
            if (status != GTY_OK) return status;
        }
        if (declaration->math[i].count) {
            if (reference > 1e12) return GTY_CAPACITY_EXCEEDED;
            gty_status status = gty_svg_math_evaluate(o,declaration->math[i],reference,&value); if (status != GTY_OK) return status;
        } else if (percent) {
            double resolved = value*reference;
            if (value != 0. && reference != 0. && resolved == 0.) return GTY_CAPACITY_EXCEEDED;
            value = resolved;
        }
        if (!isfinite(value) || fabs(value) > 1e7) return GTY_CAPACITY_EXCEEDED;
        if (kind != GTY_SVG_LINE && i >= 2u && value < 0.) return GTY_INVALID_DATA;
        values[i] = value;
    }
    unsigned specified = declaration->specified;
    if (kind == GTY_SVG_RECT) specified &= ~(declaration->autos&48u);
    if (kind == GTY_SVG_ELLIPSE) {
        if (declaration->autos&4u) values[2] = values[3];
        if (declaration->autos&8u) values[3] = values[2];
    }
    gty_status status = gty_svg_take_work(o,GTY_SVG_PRIMITIVE_WORK); if (status != GTY_OK) return status;
    gty_svg_node generated = {0}; unsigned points = 0u,contours = 0u,vertices = 0u; gty_status build_status = GTY_OK;
    gty_svg_builder b = {0}; b.node = &generated; b.status = &build_status;
    b.points = storage->points; b.contours = storage->contours; b.closed = storage->closed;
    b.point_count = &points; b.contour_count = &contours; b.point_limit = GTY_SVG_PRIMITIVE_POINTS; b.contour_limit = 1u;
    status = build_shape(b,kind,values,specified,(vstr){0}); if (status != GTY_OK) return status;
    gty_svg_path_view path = {storage->points,storage->contours,storage->closed,NULL,points,contours};
    status = compile_vertices(&generated,path,storage->vertices,&vertices,GTY_SVG_PRIMITIVE_VERTICES); if (status != GTY_OK) return status;
    *out = (gty_svg_geometry){path,storage->vertices,vertices,generated.paint_empty,generated.fill_empty}; return GTY_OK;
}
