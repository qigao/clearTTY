#include "svg_tiles.h"
#include "svg_polygon.h"
#include "svg_math.h"
#include "svg_linear.h"
#include <cleartty/image.h>
#include <math.h>
#include <float.h>
#include <stdlib.h>

enum { TILE_LAYOUT_WORK = 128,TILE_PIXEL_WORK = 64,TILE_CANDIDATE_WORK = 16,TILE_PATCH_WORK = 64,TILE_TRIANGLE_WORK = 64,TILE_LINEAR_STOP_WORK = 16 };
static bool magnitude(double n) { return isfinite(n) && fabs(n) <= 1e12; }
static bool rectangle(gty_svg_tile_rect r) { return magnitude(r.x) && magnitude(r.y) && magnitude(r.width) && magnitude(r.height) && r.width >= 0. && r.height >= 0. && magnitude(r.x+r.width) && magnitude(r.y+r.height); }
static gty_status dimensions(unsigned w,unsigned h) {
    if (!w || !h) return GTY_INVALID_DATA;
    return w > GTY_IMAGE_MAX_DIMENSION || h > GTY_IMAGE_MAX_DIMENSION || (uint64_t)w*h*4u > GTY_IMAGE_MAX_BYTES ? GTY_CAPACITY_EXCEEDED : GTY_OK;
}
static gty_status round_extent(double area,double extent,double *out) {
    double n = floor(area/extent+.5); if (n < 1.) n = 1.; /* Specified nearest positive integer. */
    if (!isfinite(n) || n > (double)GTY_SVG_TILE_INDEX_LIMIT) return GTY_CAPACITY_EXCEEDED;
    *out = area/n; return GTY_OK;
}
static gty_status layout(gty_svg_font *o,const gty_svg_tile_style *s,unsigned natural_width,unsigned natural_height,bool intrinsic,gty_svg_tile_rect area,gty_svg_tiles *out) {
    gty_status status = gty_svg_take_work(o,TILE_LAYOUT_WORK); if (status != GTY_OK) return status;
    if (intrinsic) { status = dimensions(natural_width,natural_height); if (status != GTY_OK) return status; }
    if (!rectangle(area) || s->sizing > GTY_SVG_TILE_COVER) return GTY_INVALID_DATA;
    if (s->sizing != GTY_SVG_TILE_EXPLICIT && (s->size[0].unit != GTY_SVG_TILE_AUTO || s->size[1].unit != GTY_SVG_TILE_AUTO)) return GTY_INVALID_DATA;
    for (unsigned i = 0; i < 2u; ++i) if (s->repeat[i] > GTY_SVG_TILE_ROUND || s->size[i].unit > GTY_SVG_TILE_MATH || !magnitude(s->size[i].value) || s->size[i].value < 0. || ((s->size[i].unit == GTY_SVG_TILE_AUTO || s->size[i].unit == GTY_SVG_TILE_MATH) && s->size[i].value != 0.) || (s->size[i].unit == GTY_SVG_TILE_MATH ? !s->size[i].math.count : s->size[i].math.count != 0u) || !magnitude(s->position[i].fraction) || !magnitude(s->position[i].length)) return GTY_INVALID_DATA;
    double natural[] = {intrinsic ? (double)natural_width : area.width,intrinsic ? (double)natural_height : area.height},a[] = {area.width,area.height},size[2];
    if (s->sizing != GTY_SVG_TILE_EXPLICIT) { if (intrinsic) { double scale = s->sizing == GTY_SVG_TILE_CONTAIN ? fmin(a[0]/natural[0],a[1]/natural[1]) : fmax(a[0]/natural[0],a[1]/natural[1]); size[0] = natural[0]*scale; size[1] = natural[1]*scale; } else { size[0] = a[0]; size[1] = a[1]; } }
    else {
        for (unsigned i = 0; i < 2u; ++i) {
            if (s->size[i].unit == GTY_SVG_TILE_MATH) { status = gty_svg_math_evaluate(o,s->size[i].math,a[i],size+i); if (status != GTY_OK) return status; if (size[i] <= 0.) size[i] = 0.; /* CSS nonnegative size range, after math evaluation. */ }
            else size[i] = s->size[i].unit == GTY_SVG_TILE_AUTO ? natural[i] : s->size[i].value*(s->size[i].unit == GTY_SVG_TILE_PERCENT ? a[i] : 1.);
        }
        if (intrinsic) for (unsigned i = 0; i < 2u; ++i) if (s->size[i].unit == GTY_SVG_TILE_AUTO && s->size[1u-i].unit != GTY_SVG_TILE_AUTO) size[i] = size[1u-i]*natural[i]/natural[1u-i];
    }
    for (unsigned i = 0; i < 2u; ++i) {
        bool positive = s->sizing == GTY_SVG_TILE_CONTAIN ? a[0] > 0. && a[1] > 0. : a[0] > 0. || a[1] > 0.;
        if (!intrinsic) positive = s->sizing != GTY_SVG_TILE_EXPLICIT || s->size[i].unit == GTY_SVG_TILE_AUTO ? a[i] > 0. : s->size[i].value > 0. && (s->size[i].unit != GTY_SVG_TILE_PERCENT || a[i] > 0.);
        else if (s->sizing == GTY_SVG_TILE_EXPLICIT) positive = s->size[i].unit == GTY_SVG_TILE_AUTO ? s->size[1u-i].unit != GTY_SVG_TILE_AUTO && size[1u-i] > 0. : s->size[i].value > 0. && (s->size[i].unit != GTY_SVG_TILE_PERCENT || a[i] > 0.);
        if (!magnitude(size[i]) || (positive && size[i] == 0.)) return GTY_CAPACITY_EXCEEDED;
    }
    if (size[0] > 0. && size[1] > 0.) {
        for (unsigned i = 0; i < 2u; ++i) if (s->repeat[i] == GTY_SVG_TILE_ROUND) { status = round_extent(a[i],size[i],size+i); if (status != GTY_OK) return status; }
        if (intrinsic && s->sizing == GTY_SVG_TILE_EXPLICIT) for (unsigned i = 0; i < 2u; ++i) if (s->repeat[1u-i] == GTY_SVG_TILE_ROUND && s->repeat[i] != GTY_SVG_TILE_ROUND && s->size[i].unit == GTY_SVG_TILE_AUTO) { double adjusted = size[1u-i]*natural[i]/natural[1u-i]; if (size[1u-i] > 0. && adjusted == 0.) return GTY_CAPACITY_EXCEEDED; size[i] = adjusted; }
    }
    gty_svg_tiles result = {0}; result.empty = size[0] == 0. || size[1] == 0.;
    for (unsigned i = 0; i < 2u; ++i) {
        double origin = i ? area.y : area.x,space = a[i]-size[i],position = fma(space,s->position[i].fraction,s->position[i].length);
        if (s->position[i].math.count) { double offset; status = gty_svg_math_evaluate(o,s->position[i].math,space,&offset); if (status != GTY_OK) return status; double resolved = position+(s->position[i].end ? -offset : offset); if (offset != 0. && resolved == position) return GTY_CAPACITY_EXCEEDED; position = resolved; }
        gty_svg_tile_axis axis = {origin+position,size[i],0.,false};
        if (!magnitude(size[i]) || !magnitude(position) || !magnitude(axis.origin)) return GTY_CAPACITY_EXCEEDED;
        if (!result.empty && s->repeat[i] != GTY_SVG_TILE_NONE) {
            axis.repeat = true; axis.stride = size[i];
            if (s->repeat[i] == GTY_SVG_TILE_SPACE) {
                double n = floor(a[i]/size[i]); if (!isfinite(n) || n > (double)GTY_SVG_TILE_INDEX_LIMIT) return GTY_CAPACITY_EXCEEDED;
                if (n < 2.) { axis.repeat = false; axis.stride = 0.; }
                else { axis.origin = origin; axis.stride = size[i]+(a[i]-n*size[i])/(n-1.); }
            }
            if (!magnitude(axis.stride) || (axis.repeat && axis.stride < axis.extent)) return GTY_CAPACITY_EXCEEDED;
        }
        if (!magnitude(axis.origin+axis.extent) || (axis.extent > 0. && axis.origin+axis.extent == axis.origin)) return GTY_CAPACITY_EXCEEDED;
        result.axis[i] = axis;
    }
    *out = result; return GTY_OK;
}

gty_status gty_svg_tiles_layout(gty_svg_font *o,const gty_svg_tile_style *s,unsigned width,unsigned height,gty_svg_tile_rect area,gty_svg_tiles *out) { return layout(o,s,width,height,true,area,out); }
gty_status gty_svg_tiles_layout_gradient(gty_svg_font *o,const gty_svg_tile_style *s,gty_svg_tile_rect area,gty_svg_tiles *out) { return layout(o,s,0u,0u,false,area,out); }
typedef gty_svg_xy xy;
typedef struct polygon { xy p[GTY_SVG_POLYGON_POINTS]; unsigned count; } polygon;
typedef struct tile_walk { gty_svg_font *owner; const gty_svg_tile_image *image; gty_status status; unsigned items; bool alpha; const gty_svg_linear *linear; double average[SVG_CHANNELS]; } tile_walk;
static bool work(tile_walk *w,uint64_t amount) { if (w->status == GTY_OK) w->status = gty_svg_take_work(w->owner,amount); return w->status == GTY_OK; }
static bool item(tile_walk *w,uint64_t amount) { if (w->items == GTY_SVG_TILE_ITEM_LIMIT) { w->status = GTY_CAPACITY_EXCEEDED; return false; } ++w->items; return work(w,amount); }
static bool clip_polygon(tile_walk *w,const polygon *in,gty_svg_tile_rect r,polygon *out) {
    xy a[GTY_SVG_POLYGON_POINTS],b[GTY_SVG_POLYGON_POINTS]; unsigned n = gty_svg_polygon_clip(in->p,in->count,a,0u,r.x,false); if (n == UINT_MAX) goto capacity;
    n = gty_svg_polygon_clip(a,n,b,0u,r.x+r.width,true); if (n == UINT_MAX) goto capacity;
    n = gty_svg_polygon_clip(b,n,a,1u,r.y,false); if (n == UINT_MAX) goto capacity;
    n = gty_svg_polygon_clip(a,n,out->p,1u,r.y+r.height,true); if (n == UINT_MAX) goto capacity;
    out->count = n; return true;
capacity:
    w->status = GTY_CAPACITY_EXCEEDED; return false;
}
static void bounds(const polygon *p,double min[2],double max[2]) {
    min[0] = max[0] = p->p[0].x; min[1] = max[1] = p->p[0].y;
    for (unsigned i = 1u; i < p->count; ++i) { min[0] = fmin(min[0],p->p[i].x); max[0] = fmax(max[0],p->p[i].x); min[1] = fmin(min[1],p->p[i].y); max[1] = fmax(max[1],p->p[i].y); }
}
static bool tile_range(tile_walk *w,gty_svg_tile_axis a,double min,double max,int *first,int *last) {
    if (!a.repeat) { *first = *last = 0; return true; }
    /* One neighbor on either side avoids losing an intersecting boundary tile
     * to division rounding. Extra candidates still clip geometrically to zero. */
    double lo = floor((min-a.origin)/a.stride)-1.,hi = floor((max-a.origin)/a.stride)+1.;
    if (!isfinite(lo) || !isfinite(hi) || lo < -(double)GTY_SVG_TILE_INDEX_LIMIT || hi > (double)GTY_SVG_TILE_INDEX_LIMIT) { w->status = GTY_CAPACITY_EXCEEDED; return false; }
    *first = (int)lo; *last = (int)hi; return true;
}
static bool tile_interval(tile_walk *w,gty_svg_tile_axis a,int index,double *start,double *extent) {
    *start = a.repeat ? fma((double)index,a.stride,a.origin) : a.origin;
    double end = a.repeat && a.stride == a.extent ? fma((double)index+1.,a.stride,a.origin) : *start+a.extent;
    if (!magnitude(*start) || !magnitude(end) || !(end > *start) || (a.repeat && a.stride > a.extent && !(end < fma((double)index+1.,a.stride,a.origin)))) { w->status = GTY_CAPACITY_EXCEEDED; return false; }
    *extent = end-*start; return true;
}
typedef struct patch_axis { double begin,extent; unsigned a,b; } patch_axis;
static patch_axis source_patch(unsigned index,unsigned dimension,bool nearest) {
    /* Bilinear breaks are at texel centers; the two border strips use the
     * endpoint texel, matching the existing image sampler's edge extension. */
    if (nearest) return (patch_axis){(double)index,1.,index,index};
    if (!index) return (patch_axis){0.,.5,0u,0u};
    if (index == dimension) return (patch_axis){dimension-.5,.5,dimension-1u,dimension-1u};
    return (patch_axis){index-.5,1.,index-1u,index};
}
static double texel(const tile_walk *w,unsigned x,unsigned y) {
    const uint8_t *p = (const uint8_t *)w->image->rgba.data+((size_t)y*w->image->width+x)*4u;
    double alpha = p[3]/255.; return w->alpha ? alpha : alpha*(.2125*p[0]+.7154*p[1]+.0721*p[2])/255.;
}
static bool sample_patch(tile_walk *w,xy p,patch_axis x,patch_axis y,const double values[4],double *out) {
    double u = x.a == x.b ? 0. : (p.x-x.begin)/x.extent,v = y.a == y.b ? 0. : (p.y-y.begin)/y.extent;
    if (!isfinite(u) || !isfinite(v) || u < 0. || u > 1. || v < 0. || v > 1.) { w->status = GTY_CAPACITY_EXCEEDED; return false; }
    *out = ((1.-u)*values[0]+u*values[1])*(1.-v)+((1.-u)*values[2]+u*values[3])*v; return true;
}
static bool patch_integral(tile_walk *w,const polygon *p,patch_axis x,patch_axis y,double *out) {
    double values[] = {texel(w,x.a,y.a),texel(w,x.b,y.a),texel(w,x.a,y.b),texel(w,x.b,y.b)},sum = 0.;
    for (unsigned i = 1u; i+1u < p->count; ++i) {
        if (!work(w,TILE_TRIANGLE_WORK)) return false;
        xy a = p->p[0],b = p->p[i],c = p->p[i+1u]; double area = fabs(fma(b.x-a.x,c.y-a.y,-(b.y-a.y)*(c.x-a.x)))*.5; if (area == 0.) continue;
        /* An affine pullback of a bilinear patch is degree2. These three
         * positive barycentric samples integrate it exactly over a triangle. */
        xy q[] = {{a.x+((b.x-a.x)+(c.x-a.x))/6.,a.y+((b.y-a.y)+(c.y-a.y))/6.},{b.x+((a.x-b.x)+(c.x-b.x))/6.,b.y+((a.y-b.y)+(c.y-b.y))/6.},{c.x+((a.x-c.x)+(b.x-c.x))/6.,c.y+((a.y-c.y)+(b.y-c.y))/6.}};
        double v[3]; for (unsigned j = 0; j < 3u; ++j) if (!sample_patch(w,q[j],x,y,values,v+j)) return false;
        sum += area*((v[0]+v[1]+v[2])/3.);
    }
    if (!isfinite(sum)) { w->status = GTY_CAPACITY_EXCEEDED; return false; } *out = sum; return true;
}
static bool integrate_tile(tile_walk *w,const polygon *pixel,gty_svg_tile_rect tile,double determinant,double *sum,double *correction) {
    if (!item(w,TILE_CANDIDATE_WORK)) return false;
    polygon p; if (!clip_polygon(w,pixel,tile,&p)) return false; if (p.count < 3u) return true;
    double sx = w->image->width/tile.width,sy = w->image->height/tile.height,scale = fabs(determinant)*tile.width*tile.height/((double)w->image->width*w->image->height);
    if (!isfinite(sx) || !isfinite(sy) || !isfinite(scale) || sx == 0. || sy == 0. || scale == 0.) { w->status = GTY_CAPACITY_EXCEEDED; return false; }
    for (unsigned i = 0; i < p.count; ++i) { p.p[i].x = (p.p[i].x-tile.x)*sx; p.p[i].y = (p.p[i].y-tile.y)*sy; }
    double min[2],max[2]; bounds(&p,min,max); unsigned first[2],last[2],dimensions_xy[] = {w->image->width,w->image->height};
    for (unsigned i = 0; i < 2u; ++i) { double lo = fmax(0.,min[i]),hi = fmin((double)dimensions_xy[i],max[i]); if (!(hi > lo)) return true;
        first[i] = (unsigned)floor(lo+(w->image->nearest ? 0. : .5)); last[i] = w->image->nearest ? (unsigned)ceil(hi)-1u : (unsigned)floor(hi+.5); }
    for (unsigned y = first[1]; y <= last[1]; ++y) for (unsigned x = first[0]; x <= last[0]; ++x) {
        if (!item(w,TILE_PATCH_WORK)) return false;
        patch_axis px = source_patch(x,w->image->width,w->image->nearest),py = source_patch(y,w->image->height,w->image->nearest); polygon part; if (!clip_polygon(w,&p,(gty_svg_tile_rect){px.begin,py.begin,px.extent,py.extent},&part)) return false; if (part.count < 3u) continue;
        double area; if (!patch_integral(w,&part,px,py,&area)) return false;
        double term = area*scale-*correction,next = *sum+term; *correction = (next-*sum)-term; *sum = next;
    }
    return true;
}
static void premultiplied(gty_svg_color color,double out[SVG_CHANNELS]) {
    for (unsigned i = 0; i < 3u; ++i) out[i] = color.rgb[i]*color.alpha;
    out[SVG_FIXED_WEIGHT] = (1.-color.foreground)*color.alpha; out[SVG_FOREGROUND_WEIGHT] = color.foreground*color.alpha;
}
static gty_status linear_valid(gty_svg_font *o,const gty_svg_linear *g) {
    if (!g->stops || g->count < 2u || !magnitude(g->x) || !magnitude(g->y) || (g->x == 0. && g->y == 0.)) return GTY_INVALID_DATA;
    if (g->count > GTY_SVG_STOPS) return GTY_CAPACITY_EXCEEDED;
    gty_status status = gty_svg_take_work(o,(uint64_t)g->count*TILE_LINEAR_STOP_WORK); if (status != GTY_OK) return status;
    for (unsigned i = 0; i < g->count; ++i) {
        const gty_svg_linear_stop *s = g->stops+i; gty_svg_color c = s->color;
        if (!isfinite(s->power) || (s->hinted ? s->power < 0. && s->power != -1. : s->power != 0.) || (i+1u == g->count && s->hinted)) return GTY_INVALID_DATA;
        if (!magnitude(s->offset) || (i && s->offset < g->stops[i-1u].offset) || !isfinite(c.alpha) || c.alpha < 0. || c.alpha > 1. || !isfinite(c.foreground) || c.foreground < 0. || c.foreground > 1.) return GTY_INVALID_DATA;
        for (unsigned j = 0; j < 3u; ++j) if (!isfinite(c.rgb[j]) || c.rgb[j] < 0. || c.rgb[j] > 1.-c.foreground) return GTY_INVALID_DATA;
    }
    return GTY_OK;
}
static double projection(xy p,xy direction) {
    /* |dx|+|dy|=1. Measure from each directed starting edge, avoiding the
     * cancellation of .5 + (u-.5) for a small but representable u. */
    return fma(fabs(direction.x),direction.x < 0. ? 1.-p.x : p.x,fabs(direction.y)*(direction.y < 0. ? 1.-p.y : p.y));
}
static bool strip_point(polygon *out,double *coordinates,xy p,double coordinate) {
    unsigned count = out->count; if (!gty_svg_polygon_point(out->p,&out->count,p)) return false; if (out->count != count) coordinates[count] = coordinate; return true;
}
static bool strip_clip(tile_walk *w,const polygon *in,const double *coordinates,double boundary,bool less,polygon *out,double *out_coordinates) {
    out->count = 0u; if (!in->count) return true; xy previous = in->p[in->count-1u]; double a = coordinates[in->count-1u]; bool before = less ? a <= boundary : a >= boundary;
    for (unsigned i = 0; i < in->count; ++i) {
        xy current = in->p[i]; double b = coordinates[i]; bool inside = less ? b <= boundary : b >= boundary;
        if (inside != before) {
            xy p; if (a == boundary) p = previous; else if (b == boundary) p = current;
            else { double t = (boundary-a)/(b-a); if (!isfinite(t) || t < 0. || t > 1.) goto capacity; p = (xy){fma(t,current.x-previous.x,previous.x),fma(t,current.y-previous.y,previous.y)}; }
            if (!strip_point(out,out_coordinates,p,boundary)) goto capacity;
        }
        if (inside && !strip_point(out,out_coordinates,current,b)) goto capacity;
        previous = current; a = b; before = inside;
    }
    if (out->count > 1u && out->p[0].x == out->p[out->count-1u].x && out->p[0].y == out->p[out->count-1u].y) --out->count;
    return true;
capacity:
    w->status = GTY_CAPACITY_EXCEEDED; return false;
}
/* Exact one-dimensional power moments, rather than a sampled approximation.
 * The projected density of a uniform triangle is two linear ramps. Evaluating
 * their primitives directly loses precision for close projected vertices; the
 * convergent binomial series covers that domain with a fixed iteration bound. */
static bool power_ramp(tile_walk *w,double a,double b,double power,bool rising,double *out) {
    if (!work(w,TILE_TRIANGLE_WORK)) return false;
    if (a == b) { *out = pow(b,power); return true; }
    double d = (b-a)/b,result;
    if (d < .125 && power*d < .125) {
        double coefficient = 1.,sum = 1.; bool converged = false;
        for (unsigned n = 1u; n <= 64u; ++n) {
            if (!work(w,TILE_LINEAR_STOP_WORK)) return false;
            coefficient *= ((power-(n-1u))*(-d))/n;
            double term = coefficient*(rising ? 2./((n+1.)*(n+2.)) : 2./(n+2.)); sum += term;
            if (fabs(term) <= DBL_EPSILON*fabs(sum)) { converged = true; break; }
        }
        if (!converged) goto capacity;
        result = pow(b,power)*sum;
    } else {
        double k = power+1.,m = power+2.,numerator;
        if (d == 1.) numerator = rising ? k : 1.;
        else if (rising) numerator = expm1(m*log1p(-d))+m*d;
        else numerator = -expm1(k*log1p(-d)+log1p(k*d));
        result = (pow(b,power)/k)*(2.*numerator/(m*d*d));
    }
    if (!isfinite(result) || result < 0. || result > 1.) goto capacity;
    *out = result; return true;
capacity:
    w->status = GTY_CAPACITY_EXCEEDED; return false;
}
static bool power_triangle(tile_walk *w,double x,double y,double z,double lo,double hi,double power,double *out) {
    if (power == 0. || power == -1.) { *out = power == 0. ? 1. : 0.; return true; }
    double t[3] = {(x-lo)/(hi-lo),(y-lo)/(hi-lo),(z-lo)/(hi-lo)};
    for (unsigned i = 0; i < 3u; ++i) if (!isfinite(t[i]) || t[i] < 0. || t[i] > 1.) { w->status = GTY_CAPACITY_EXCEEDED; return false; }
    if (t[0] > t[1]) { double swap = t[0]; t[0] = t[1]; t[1] = swap; } if (t[1] > t[2]) { double swap = t[1]; t[1] = t[2]; t[2] = swap; } if (t[0] > t[1]) { double swap = t[0]; t[0] = t[1]; t[1] = swap; }
    if (t[0] == t[2]) { *out = pow(t[0],power); return true; }
    double a,b; if (!power_ramp(w,t[0],t[1],power,true,&a) || !power_ramp(w,t[1],t[2],power,false,&b)) return false;
    double fraction = (t[1]-t[0])/(t[2]-t[0]); *out = fraction*a+(1.-fraction)*b; return true;
}
static bool linear_part(tile_walk *w,const polygon *p,const double *coordinates,xy direction,double lo,double hi,const double a[SVG_CHANNELS],const double z[SVG_CHANNELS],const gty_svg_linear_stop *stop,double scale,double *sum,double *correction) {
    for (unsigned i = 1u; i+1u < p->count; ++i) {
        if (!work(w,TILE_TRIANGLE_WORK)) return false;
        xy x = p->p[0],y = p->p[i],v = p->p[i+1u]; double area = fabs(fma(y.x-x.x,v.y-x.y,-(y.y-x.y)*(v.x-x.x)))*.5; if (area == 0.) continue;
        xy centroid = {x.x+((y.x-x.x)+(v.x-x.x))/3.,x.y+((y.y-x.y)+(v.y-x.y))/3.}; double t = hi == lo ? 0. : (projection(centroid,direction)-lo)/(hi-lo);
        if (stop && stop->hinted && !power_triangle(w,coordinates[0],coordinates[i],coordinates[i+1u],lo,hi,stop->power,&t)) return false;
        if (!isfinite(t) || t < 0. || t > 1. || !isfinite(area*scale) || (area != 0. && area*scale == 0.)) { w->status = GTY_CAPACITY_EXCEEDED; return false; }
        for (unsigned c = 0; c < SVG_CHANNELS; ++c) { double term = ((1.-t)*a[c]+t*z[c])*(area*scale)-correction[c],next = sum[c]+term; correction[c] = (next-sum[c])-term; sum[c] = next; }
    }
    return true;
}
static bool linear_band(tile_walk *w,const polygon *pixel,xy direction,double minimum,double maximum,double lo,double hi,const double a[SVG_CHANNELS],const double z[SVG_CHANNELS],const gty_svg_linear_stop *stop,bool constant,double scale,double *sum,double *correction) {
    if (!item(w,TILE_PATCH_WORK)) return false;
    if (hi <= minimum || lo >= maximum || hi <= lo) return true;
    /* A strip intersection owns its exact boundary projection. Retain it beside
     * each vertex; reprojecting rounded x/y could move an endpoint outside its
     * admitted power domain. Both clip stages share this one coordinate fact. */
    polygon lower,upper; const polygon *p = pixel; double initial[GTY_SVG_POLYGON_POINTS],lower_coordinates[GTY_SVG_POLYGON_POINTS],upper_coordinates[GTY_SVG_POLYGON_POINTS]; const double *coordinates = initial;
    for (unsigned i = 0; i < p->count; ++i) initial[i] = projection(p->p[i],direction);
    if (lo > minimum) { if (!strip_clip(w,p,coordinates,lo,false,&lower,lower_coordinates)) return false; p = &lower; coordinates = lower_coordinates; }
    if (hi < maximum) { if (!strip_clip(w,p,coordinates,hi,true,&upper,upper_coordinates)) return false; p = &upper; coordinates = upper_coordinates; }
    return p->count < 3u || linear_part(w,p,coordinates,direction,constant ? 0. : lo,constant ? 0. : hi,a,z,stop,scale,sum,correction);
}
static bool linear_tile(tile_walk *w,const polygon *pixel,gty_svg_tile_rect tile,double determinant,double *sum,double *correction) {
    if (!item(w,TILE_CANDIDATE_WORK)) return false;
    polygon clipped; if (!clip_polygon(w,pixel,tile,&clipped)) return false; if (clipped.count < 3u) return true;
    for (unsigned i = 0; i < clipped.count; ++i) { clipped.p[i].x = (clipped.p[i].x-tile.x)/tile.width; clipped.p[i].y = (clipped.p[i].y-tile.y)/tile.height; }
    polygon unit; if (!clip_polygon(w,&clipped,(gty_svg_tile_rect){0,0,1,1},&unit)) return false; if (unit.count < 3u) return true;
    const gty_svg_linear *g = w->linear; double direction_scale = fmax(fabs(g->x),fabs(g->y)),x = tile.width*(g->x/direction_scale),y = tile.height*(g->y/direction_scale),largest = fmax(fabs(x),fabs(y));
    if (!isfinite(largest) || largest == 0. || (g->x != 0. && x == 0.) || (g->y != 0. && y == 0.)) goto capacity;
    x /= largest; y /= largest; double length = fabs(x)+fabs(y); xy direction = {x/length,y/length}; if ((g->x != 0. && direction.x == 0.) || (g->y != 0. && direction.y == 0.)) goto capacity;
    double scale = fabs(determinant)*tile.width*tile.height; if (!isfinite(scale) || scale == 0.) goto capacity;
    double minimum = projection(unit.p[0],direction),maximum = minimum; for (unsigned i = 1; i < unit.count; ++i) { double t = projection(unit.p[i],direction); minimum = fmin(minimum,t); maximum = fmax(maximum,t); }
    double first = g->stops[0].offset,last = g->stops[g->count-1u].offset,period = last-first;
    if (g->repeat && period == 0.) return linear_part(w,&unit,NULL,direction,0.,0.,w->average,w->average,NULL,scale,sum,correction);
    if (!(maximum > minimum)) goto capacity;
    int start = 0,end = 0;
    if (g->repeat) { double a = floor((minimum-first)/period)-1.,b = floor((maximum-first)/period)+1.; if (!isfinite(a) || !isfinite(b) || a < -(double)GTY_SVG_TILE_INDEX_LIMIT || b > (double)GTY_SVG_TILE_INDEX_LIMIT) goto capacity; start = (int)a; end = (int)b; }
    if (!g->repeat) { double color[SVG_CHANNELS]; premultiplied(g->stops[0].color,color); if (!linear_band(w,&unit,direction,minimum,maximum,minimum,first,color,color,NULL,true,scale,sum,correction)) return false; }
    for (int cycle = start; cycle <= end; ++cycle) {
        double origin = g->repeat ? fma((double)cycle,period,first) : first,next = g->repeat ? fma((double)cycle+1.,period,first) : last;
        if (g->repeat && (!isfinite(origin) || !isfinite(next) || !(next > origin))) goto capacity;
        for (unsigned i = 0; i+1u < g->count; ++i) {
            double a[SVG_CHANNELS],z[SVG_CHANNELS],lo = g->stops[i].offset,hi = g->stops[i+1u].offset; premultiplied(g->stops[i].color,a); premultiplied(g->stops[i+1u].color,z);
            if (g->repeat) { lo = !i ? origin : fma((lo-first)/period,next-origin,origin); hi = i+2u == g->count ? next : fma((hi-first)/period,next-origin,origin); }
            if (!linear_band(w,&unit,direction,minimum,maximum,lo,hi,a,z,g->stops+i,false,scale,sum,correction)) return false;
        }
    }
    if (!g->repeat) { double color[SVG_CHANNELS]; premultiplied(g->stops[g->count-1u].color,color); if (!linear_band(w,&unit,direction,minimum,maximum,last,maximum,color,color,NULL,true,scale,sum,correction)) return false; }
    return true;
capacity:
    w->status = GTY_CAPACITY_EXCEEDED; return false;
}
static gty_status raster_tiles(gty_svg_font *o,const gty_svg_tiles *tiles,const gty_svg_tile_image *image,const gty_svg_linear *linear,gty_svg_matrix matrix,const gty_svg_tile_rect *clip,int left,int top,unsigned width,unsigned height,bool alpha,float **out) {
    gty_status status;
    if (image) { status = dimensions(image->width,image->height); if (status != GTY_OK) return status; if (!image->rgba.data || image->rgba.len != (size_t)image->width*image->height*4u) return GTY_INVALID_DATA; }
    else { status = linear_valid(o,linear); if (status != GTY_OK) return status; }
    if (!width || !height || left < -32767 || top < -32767 || (int64_t)left+width > 32767 || (int64_t)top+height > 32767 || (clip && !rectangle(*clip))) return GTY_INVALID_DATA;
    if (width > 4096u || height > 4096u) return GTY_CAPACITY_EXCEEDED;
    for (unsigned i = 0; i < 2u; ++i) { gty_svg_tile_axis a = tiles->axis[i]; if (!magnitude(a.origin) || !magnitude(a.extent) || !magnitude(a.stride) || a.extent < 0. || a.stride < 0. || (!a.repeat && a.stride != 0.) || (a.repeat && (a.stride < a.extent || a.stride == 0.))) return GTY_INVALID_DATA; }
    if (tiles->empty != (tiles->axis[0].extent == 0. || tiles->axis[1].extent == 0.)) return GTY_INVALID_DATA;
    gty_svg_matrix inverse; status = gty_svg_multiply(matrix,gty_svg_identity(),&matrix); if (status != GTY_OK) return status;
    /* Layout is the coordinate owner. Integrate relative to its pattern origin
     * before clipping/mapping patches, rather than subtracting large translated
     * user coordinates independently at each tile edge. */
    gty_svg_tiles local = *tiles; double anchor_x = local.axis[0].origin,anchor_y = local.axis[1].origin;
    matrix.dx = fma(matrix.xx,anchor_x,fma(matrix.xy,anchor_y,matrix.dx)); matrix.dy = fma(matrix.yx,anchor_x,fma(matrix.yy,anchor_y,matrix.dy));
    status = gty_svg_multiply(matrix,gty_svg_identity(),&matrix); if (status != GTY_OK) return status;
    local.axis[0].origin = local.axis[1].origin = 0.; tiles = &local;
    gty_svg_tile_rect local_clip; if (clip) { local_clip = *clip; local_clip.x -= anchor_x; local_clip.y -= anchor_y; clip = &local_clip; }
    double determinant; status = gty_svg_determinant(matrix,&determinant); if (status != GTY_OK) return status; if (determinant == 0.) return GTY_CAPACITY_EXCEEDED;
    status = gty_svg_inverse(matrix,&inverse); if (status != GTY_OK) return status;
    unsigned channels = linear ? SVG_CHANNELS : 1u; size_t count = (size_t)width*height,bytes = count*channels*sizeof(float); status = gty_svg_take_work(o,(uint64_t)count*TILE_PIXEL_WORK); if (status != GTY_OK) return status;
    if (bytes > GTY_SVG_TEMP_BYTES-o->temp_bytes) return GTY_CAPACITY_EXCEEDED;
    float *pixels = gty_svg_storage(o,bytes,&status); if (!pixels) return status; o->temp_bytes += bytes;
    tile_walk w = {o,image,GTY_OK,0u,alpha,linear,{0}};
    if (linear && linear->repeat && linear->stops[0].offset == linear->stops[linear->count-1u].offset) for (unsigned i = 0; i < linear->count; ++i) { double color[SVG_CHANNELS]; premultiplied(linear->stops[i].color,color); double weight = (!i || i+1u == linear->count ? .5 : 1.)/(linear->count-1u); for (unsigned c = 0; c < SVG_CHANNELS; ++c) w.average[c] += color[c]*weight; }
    if (!tiles->empty) for (unsigned row = 0; row < height && w.status == GTY_OK; ++row) for (unsigned col = 0; col < width && w.status == GTY_OK; ++col) {
        polygon pixel = {.count = 4u}; for (unsigned i = 0; i < 4u; ++i) { double x = ((double)left-matrix.dx)+col+(i == 1u || i == 2u ? 1. : 0.),y = ((double)top-matrix.dy)+row+(i >= 2u ? 1. : 0.); pixel.p[i] = (xy){fma(inverse.xx,x,inverse.xy*y),fma(inverse.yx,x,inverse.yy*y)}; }
        xy a = pixel.p[0],b = pixel.p[1],c = pixel.p[3]; double measure = fma(b.x-a.x,c.y-a.y,-(b.y-a.y)*(c.x-a.x)); if (!isfinite(measure) || measure == 0.) { w.status = GTY_CAPACITY_EXCEEDED; break; }
        if (clip) { polygon clipped; if (!clip_polygon(&w,&pixel,*clip,&clipped)) break; pixel = clipped; } if (pixel.count < 3u) continue;
        double min[2],max[2]; bounds(&pixel,min,max); int first[2],last[2]; if (!tile_range(&w,tiles->axis[0],min[0],max[0],first,last) || !tile_range(&w,tiles->axis[1],min[1],max[1],first+1u,last+1u)) break;
        double sum[SVG_CHANNELS] = {0},correction[SVG_CHANNELS] = {0}; unsigned before = w.items;
        for (int y = first[1]; y <= last[1] && w.status == GTY_OK; ++y) for (int x = first[0]; x <= last[0] && w.status == GTY_OK; ++x) { gty_svg_tile_rect tile; if (!tile_interval(&w,tiles->axis[0],x,&tile.x,&tile.width) || !tile_interval(&w,tiles->axis[1],y,&tile.y,&tile.height)) break; if (linear ? !linear_tile(&w,&pixel,tile,determinant,sum,correction) : !integrate_tile(&w,&pixel,tile,determinant,sum,correction)) break; }
        if (w.status != GTY_OK) break;
        double error = 128.*DBL_EPSILON*(1u+w.items-before);
        for (unsigned channel = 0; channel < channels; ++channel) { float value = (float)sum[channel]; if (!isfinite(sum[channel]) || sum[channel] < 0. || sum[channel] > 1.+error || !isfinite(value) || value < 0.f || value > 1.f) { w.status = GTY_CAPACITY_EXCEEDED; break; } pixels[((size_t)row*width+col)*channels+channel] = value; }
    }
    if (w.status != GTY_OK) { o->temp_bytes -= bytes; gty_svg_storage_release(o,pixels,bytes); return w.status; }
    *out = pixels; return GTY_OK;
}
gty_status gty_svg_tiles_raster(gty_svg_font *o,const gty_svg_tiles *tiles,const gty_svg_tile_image *image,gty_svg_matrix matrix,const gty_svg_tile_rect *clip,int left,int top,unsigned width,unsigned height,bool alpha,float **out) { return raster_tiles(o,tiles,image,NULL,matrix,clip,left,top,width,height,alpha,out); }
gty_status gty_svg_tiles_linear_raster(gty_svg_font *o,const gty_svg_tiles *tiles,const gty_svg_linear *linear,gty_svg_matrix matrix,const gty_svg_tile_rect *clip,int left,int top,unsigned width,unsigned height,float **out) { return raster_tiles(o,tiles,NULL,linear,matrix,clip,left,top,width,height,false,out); }
