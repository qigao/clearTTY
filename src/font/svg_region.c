#include "svg_region.h"
#include "svg_polygon.h"
#include <cstl/sort.h>
#include <math.h>
#include <float.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include FT_OUTLINE_H

enum { REGION_COORDINATES = 32767*GTY_REGION_SCALE,REGION_INTERIOR = 0x8000,REGION_EVENT_MASK = 0x7fff };
typedef struct wide { uint64_t hi,lo; } wide;
static wide multiply(uint64_t a,uint64_t b) {
    uint64_t low = (uint64_t)(uint32_t)a*(uint32_t)b,x = (a>>32u)*(uint32_t)b,y = (uint64_t)(uint32_t)a*(b>>32u),middle = (low>>32u)+(uint32_t)x+(uint32_t)y;
    return (wide){(a>>32u)*(b>>32u)+(x>>32u)+(y>>32u)+(middle>>32u),(middle<<32u)|(uint32_t)low};
}
static int wide_compare(wide a,wide b) { return a.hi < b.hi ? -1 : a.hi > b.hi ? 1 : a.lo < b.lo ? -1 : a.lo > b.lo; }
typedef struct region_cut { int32_t whole; uint64_t numerator,denominator; double x; } region_cut;
typedef struct region_edge { int32_t x,y,dx,dy; unsigned leaf; int winding; unsigned short low,high; } region_edge;
enum { NODE_FALSE,NODE_TRUE,NODE_LEAF,NODE_OR,NODE_AND };
typedef struct region_node { unsigned kind,left,right; } region_node;
typedef struct region_key { struct gty_svg_region *owner; unsigned short index; } region_key;
struct gty_svg_region {
    gty_svg_font *owner;
    gty_status status;
    int left,top;
    unsigned width,height,edges,events,leaves,nodes,band;
    bool sealed,sort_edges,evenodd[GTY_REGION_LEAVES];
    region_edge edge[GTY_REGION_EDGES];
    region_cut cut[GTY_REGION_EVENTS];
    region_node node[GTY_REGION_NODES];
    unsigned short pair[GTY_REGION_EDGES*GTY_REGION_EDGES],rank[GTY_REGION_EVENTS];
    region_key keys[GTY_REGION_EVENTS];
    gty_svg_region_point flattened[GTY_SVG_POINTS];
    unsigned short flattened_ends[GTY_SVG_CONTOURS];
    unsigned flattened_count;
    double *area;
    uint8_t *mask;
};
static gty_status fail(gty_svg_region *r,gty_status status) { if (r->status == GTY_OK) r->status = status; return r->status; }
static bool work(gty_svg_region *r,uint64_t amount) { return r->status == GTY_OK && fail(r,gty_svg_take_work(r->owner,amount)) == GTY_OK; }
static void *allocate(gty_svg_region *r,size_t bytes) {
    if (bytes > GTY_SVG_TEMP_BYTES-r->owner->temp_bytes) { fail(r,GTY_CAPACITY_EXCEEDED); return NULL; }
    gty_status status; void *p = gty_svg_storage(r->owner,bytes,&status); if (!p) { fail(r,status); return NULL; } r->owner->temp_bytes += bytes; return p;
}
static void release(gty_svg_region *r,void *p,size_t bytes) { if (p) { gty_svg_storage_release(r->owner,p,bytes); r->owner->temp_bytes -= bytes; } }
gty_status gty_svg_region_create(gty_svg_font *owner,int left,int top,unsigned width,unsigned height,gty_svg_region **out) {
    if ((!width) != (!height) || left < -32767 || top > 32767 || (int64_t)left+width > 32767 || (int64_t)top-height < -32767) return GTY_INVALID_DATA;
    if (width > 4096u || height > 4096u || sizeof(gty_svg_region) > GTY_SVG_TEMP_BYTES-owner->temp_bytes) return GTY_CAPACITY_EXCEEDED;
    gty_status status; gty_svg_region *r = gty_svg_storage(owner,sizeof(*r),&status); if (!r) return status;
    owner->temp_bytes += sizeof(*r); r->owner = owner; r->left = left; r->top = top; r->width = width; r->height = height; r->nodes = 2u; r->node[1].kind = NODE_TRUE; *out = r; return GTY_OK;
}
void gty_svg_region_destroy(gty_svg_region *r) {
    if (!r) return;
    size_t pixels = (size_t)r->width*r->height;
    release(r,r->area,pixels*sizeof(double)); release(r,r->mask,pixels); r->owner->temp_bytes -= sizeof(*r); gty_svg_storage_release(r->owner,r,sizeof(*r));
}
static bool mutable_region(gty_svg_region *r) { if (r->sealed) fail(r,GTY_INVALID_STATE); return r->status == GTY_OK; }
gty_status gty_svg_region_shape(gty_svg_region *r,const gty_svg_region_point *p,unsigned count,const unsigned short *ends,unsigned contours,bool evenodd,unsigned *out) {
    if (!mutable_region(r)) return r->status;
    if (count > GTY_SVG_POINTS || contours > GTY_SVG_CONTOURS) return fail(r,GTY_CAPACITY_EXCEEDED);
    if ((!count) != (!contours) || (count && ends[contours-1u] != count-1u)) return fail(r,GTY_INVALID_DATA);
    if (!work(r,16u*(uint64_t)count)) return r->status;
    for (unsigned i = 0; i < count; ++i) if (p[i].x < -REGION_COORDINATES || p[i].x > REGION_COORDINATES || p[i].y < -REGION_COORDINATES || p[i].y > REGION_COORDINATES) return fail(r,GTY_CAPACITY_EXCEEDED);
    unsigned start = 0u,before = r->edges;
    for (unsigned c = 0; c < contours; ++c) {
        unsigned end = ends[c]; if (end < start || end >= count) return fail(r,GTY_INVALID_DATA);
        for (unsigned i = start,j = end; i <= end; j = i++) {
            if (p[i].y == p[j].y) continue; /* Horizontal boundaries have zero sweep measure. */
            if (r->nodes == GTY_REGION_NODES || r->leaves == GTY_REGION_LEAVES) return fail(r,GTY_CAPACITY_EXCEEDED);
            if (r->edges == GTY_REGION_EDGES) return fail(r,GTY_CAPACITY_EXCEEDED);
            gty_svg_region_point a = p[j],b = p[i]; int sign = 1; if (a.y > b.y) { gty_svg_region_point swap = a; a = b; b = swap; sign = -1; }
            r->edge[r->edges++] = (region_edge){a.x,a.y,b.x-a.x,b.y-a.y,r->leaves,sign,0,0};
        }
        start = end+1u;
    }
    if (before == r->edges) { *out = GTY_REGION_FALSE; return GTY_OK; }
    r->evenodd[r->leaves] = evenodd; r->node[r->nodes] = (region_node){NODE_LEAF,r->leaves++,0u}; *out = r->nodes++; return GTY_OK;
}
typedef struct curve_point { double x,y; } curve_point;
static bool flattened_point(gty_svg_region *r,curve_point p) {
    if (r->flattened_count == GTY_SVG_POINTS) { fail(r,GTY_CAPACITY_EXCEEDED); return false; }
    r->flattened[r->flattened_count++] = (gty_svg_region_point){(int32_t)llround(p.x),(int32_t)llround(p.y)}; return true;
}
static double segment_distance(curve_point p,curve_point a,curve_point b) {
    double dx = b.x-a.x,dy = b.y-a.y,n = hypot(dx,dy),projection = (p.x-a.x)*dx+(p.y-a.y)*dy;
    if (projection <= 0. || n == 0.) return hypot(p.x-a.x,p.y-a.y);
    if (projection >= n*n) return hypot(p.x-b.x,p.y-b.y);
    return fabs(fma(p.x-a.x,dy,-(p.y-a.y)*dx))/n;
}
static bool flatten_curve(gty_svg_region *r,const curve_point *p,unsigned degree,unsigned depth) {
    if (!work(r,128u)) return false;
    bool flat = true; for (unsigned i = 1u; i < degree; ++i) flat &= segment_distance(p[i],p[0],p[degree]) <= .25;
    if (flat) return flattened_point(r,p[degree]);
    if (depth == 24u) { fail(r,GTY_CAPACITY_EXCEEDED); return false; }
    curve_point q[4],a[4],b[4]; for (unsigned i = 0; i <= degree; ++i) q[i] = p[i]; a[0] = p[0]; b[degree] = p[degree];
    for (unsigned level = 1u; level <= degree; ++level) { for (unsigned i = 0; i <= degree-level; ++i) q[i] = (curve_point){.5*(q[i].x+q[i+1u].x),.5*(q[i].y+q[i+1u].y)}; a[level] = q[0]; b[degree-level] = q[degree-level]; }
    return flatten_curve(r,a,degree,depth+1u) && flatten_curve(r,b,degree,depth+1u);
}
gty_status gty_svg_region_outline(gty_svg_region *r,const FT_Outline *outline,bool evenodd,unsigned *out) {
    if (!mutable_region(r)) return r->status;
    if (outline->n_points > GTY_SVG_POINTS || outline->n_contours > GTY_SVG_CONTOURS) return fail(r,GTY_CAPACITY_EXCEEDED);
    if ((!outline->n_points) != (!outline->n_contours) || FT_Outline_Check((FT_Outline *)outline)) return fail(r,GTY_INVALID_DATA);
    for (unsigned i = 0; i < (unsigned)outline->n_points; ++i) if (outline->points[i].x < -32767*64 || outline->points[i].x > 32767*64 || outline->points[i].y < -32767*64 || outline->points[i].y > 32767*64) return fail(r,GTY_CAPACITY_EXCEEDED);
    r->flattened_count = 0u; unsigned start = 0u;
    for (unsigned c = 0; c < (unsigned)outline->n_contours; ++c) {
        unsigned end = outline->contours[c];
        if (FT_CURVE_TAG(outline->tags[start]) != FT_CURVE_TAG_ON || FT_CURVE_TAG(outline->tags[end]) != FT_CURVE_TAG_ON) return fail(r,GTY_INVALID_DATA);
        curve_point previous = {(double)outline->points[start].x*16.,(double)outline->points[start].y*16.}; if (!flattened_point(r,previous)) return r->status;
        for (unsigned i = start+1u; i <= end;) {
            unsigned tag = FT_CURVE_TAG(outline->tags[i]),degree = tag == FT_CURVE_TAG_ON ? 1u : tag == FT_CURVE_TAG_CONIC ? 2u : tag == FT_CURVE_TAG_CUBIC ? 3u : 0u;
            if (!degree || degree > end-i+1u || FT_CURVE_TAG(outline->tags[i+degree-1u]) != FT_CURVE_TAG_ON) return fail(r,GTY_INVALID_DATA);
            curve_point p[4]; p[0] = previous;
            for (unsigned j = 1u; j <= degree; ++j) { if (j < degree && (unsigned)FT_CURVE_TAG(outline->tags[i+j-1u]) != tag) return fail(r,GTY_INVALID_DATA); p[j] = (curve_point){(double)outline->points[i+j-1u].x*16.,(double)outline->points[i+j-1u].y*16.}; }
            if (!flatten_curve(r,p,degree,0u)) return r->status;
            previous = p[degree]; i += degree;
        }
        r->flattened_ends[c] = (unsigned short)(r->flattened_count-1u); start = end+1u;
    }
    return gty_svg_region_shape(r,r->flattened,r->flattened_count,r->flattened_ends,outline->n_contours,evenodd,out);
}
gty_status gty_svg_region_combine(gty_svg_region *r,gty_svg_region_op op,unsigned a,unsigned b,unsigned *out) {
    if (!mutable_region(r)) return r->status;
    if ((op != GTY_REGION_OR && op != GTY_REGION_AND) || a >= r->nodes || b >= r->nodes) return fail(r,GTY_INVALID_DATA);
    if (a == b) { *out = a; return GTY_OK; }
    if (op == GTY_REGION_OR) { if (a == GTY_REGION_TRUE || b == GTY_REGION_TRUE) { *out = GTY_REGION_TRUE; return GTY_OK; } if (!a || !b) { *out = a ? a : b; return GTY_OK; } }
    else { if (!a || !b) { *out = GTY_REGION_FALSE; return GTY_OK; } if (a == GTY_REGION_TRUE || b == GTY_REGION_TRUE) { *out = a == GTY_REGION_TRUE ? b : a; return GTY_OK; } }
    if (r->nodes == GTY_REGION_NODES) return fail(r,GTY_CAPACITY_EXCEEDED);
    if (!work(r,1u)) return r->status;
    r->node[r->nodes] = (region_node){op == GTY_REGION_OR ? NODE_OR : NODE_AND,a,b}; *out = r->nodes++; return GTY_OK;
}
static int cut_compare(region_cut a,region_cut b) {
    if (a.whole != b.whole) return a.whole < b.whole ? -1 : 1;
    return wide_compare(multiply(a.numerator,b.denominator),multiply(b.numerator,a.denominator));
}
static int64_t cross(int64_t ax,int64_t ay,int64_t bx,int64_t by) { return ax*by-ay*bx; }
static int sign(int64_t n) { return n < 0 ? -1 : n > 0; }
static int edge_compare(gty_svg_region *r,unsigned ia,unsigned ib) {
    region_edge a = r->edge[ia],b = r->edge[ib]; int result;
    if (a.y == b.y) result = a.x < b.x ? -1 : a.x > b.x;
    else if (a.y > b.y) result = -sign(cross(b.dx,b.dy,(int64_t)a.x-b.x,(int64_t)a.y-b.y));
    else result = sign(cross(a.dx,a.dy,(int64_t)b.x-a.x,(int64_t)b.y-a.y));
    if (!result) result = sign(cross(a.dx,a.dy,b.dx,b.dy));
    unsigned pair = r->pair[ia*GTY_REGION_EDGES+ib];
    if ((pair&REGION_INTERIOR) && r->rank[(pair&REGION_EVENT_MASK)-1u] <= r->band) result = -result;
    return result;
}
static int key_compare(const void *a,const void *b) {
    const region_key *x = a,*y = b; gty_svg_region *r = x->owner;
    (void)work(r,1u); /* A failed budget still finishes this bounded sort phase. */
    return r->sort_edges ? edge_compare(r,x->index,y->index) : cut_compare(r->cut[x->index],r->cut[y->index]);
}
static bool key_copy(void *out,const void *in) { memcpy(out,in,sizeof(region_key)); return true; }
static void key_move(void *out,void *in) { memcpy(out,in,sizeof(region_key)); }
static void key_destroy(void *p) { (void)p; }
static const cmeta_type_traits key_traits = {CMETA_TRAIT_COMPARE|CMETA_TRAIT_COPY|CMETA_TRAIT_MOVE|CMETA_TRAIT_DESTROY|CMETA_TRAIT_TRIVIAL_COPY|CMETA_TRAIT_TRIVIAL_DESTROY,NULL,NULL,key_compare,key_copy,key_move,key_destroy};
static const cmeta_type_identity key_identity = CMETA_TYPE_ID_ATOM_INIT("cleartty.PrivateRegionSortKey");
static const cmeta_type_desc key_type = {"PrivateRegionSortKey",sizeof(region_key),_Alignof(region_key),CMETA_T_OBJECT,NULL,&key_traits,&key_identity};
static bool sort_keys(gty_svg_region *r,unsigned count) {
    if (!count) return true;
    size_t bytes = (size_t)count*sizeof(region_key); if (bytes > GTY_SVG_TEMP_BYTES-r->owner->temp_bytes) { fail(r,GTY_CAPACITY_EXCEEDED); return false; }
    r->owner->temp_bytes += bytes; stl_status status = stable_sort(r->keys,count,&key_type,bytes); r->owner->temp_bytes -= bytes;
    if (status != STL_OK) fail(r,status == STL_OUT_OF_MEMORY ? GTY_OUT_OF_MEMORY : status == STL_CAPACITY_EXCEEDED ? GTY_CAPACITY_EXCEEDED : GTY_DEPENDENCY_ERROR);
    return r->status == GTY_OK;
}
static bool add_cut(gty_svg_region *r,region_cut value,unsigned *out) {
    if (r->events == GTY_REGION_EVENTS) { fail(r,GTY_CAPACITY_EXCEEDED); return false; }
    r->cut[r->events] = value; *out = r->events++; return true;
}
static region_cut intersection_cut(region_edge a,uint64_t numerator,uint64_t denominator) {
    /* floor(dy*n/d) by bounded exact wide comparisons. The remainder is <d,
     * so its low-word subtraction is the exact remainder despite wide products. */
    uint64_t low = 0u,high = (uint64_t)a.dy; wide value = multiply((uint64_t)a.dy,numerator);
    while (low < high) { uint64_t mid = low+(high-low+1u)/2u; if (wide_compare(multiply(mid,denominator),value) <= 0) low = mid; else high = mid-1u; }
    uint64_t remainder = (uint64_t)a.dy*numerator-low*denominator;
    return (region_cut){a.y+(int32_t)low,remainder,denominator,a.x+(double)a.dx*((double)numerator/(double)denominator)};
}
static bool crossings(gty_svg_region *r) {
    for (unsigned i = 0; i < r->edges; ++i) {
        region_edge *a = r->edge+i; unsigned low,high;
        if (!add_cut(r,(region_cut){a->y,0u,1u,0.},&low) || !add_cut(r,(region_cut){a->y+a->dy,0u,1u,0.},&high)) return false;
        a->low = (unsigned short)low; a->high = (unsigned short)high;
    }
    for (unsigned i = 0; i < r->edges; ++i) for (unsigned j = i+1u; j < r->edges; ++j) {
        if (!work(r,64u)) return false;
        region_edge a = r->edge[i],b = r->edge[j]; int32_t low = a.y > b.y ? a.y : b.y,high = a.y+a.dy < b.y+b.dy ? a.y+a.dy : b.y+b.dy;
        if (low >= high) continue;
        int64_t denominator = cross(a.dx,a.dy,b.dx,b.dy); if (!denominator) continue;
        int64_t n = cross((int64_t)b.x-a.x,(int64_t)b.y-a.y,b.dx,b.dy),m = cross((int64_t)b.x-a.x,(int64_t)b.y-a.y,a.dx,a.dy);
        if (denominator < 0) { denominator = -denominator; n = -n; m = -m; }
        if (n < 0 || n > denominator || m < 0 || m > denominator) continue;
        region_cut cut = intersection_cut(a,(uint64_t)n,(uint64_t)denominator); unsigned index; if (!add_cut(r,cut,&index)) return false;
        unsigned interior = (cut.whole > low || (cut.whole == low && cut.numerator)) && cut.whole < high ? REGION_INTERIOR : 0u;
        r->pair[i*GTY_REGION_EDGES+j] = r->pair[j*GTY_REGION_EDGES+i] = (unsigned short)(index+1u+interior);
    }
    for (unsigned i = 0; i < r->events; ++i) r->keys[i] = (region_key){r,(unsigned short)i};
    r->sort_edges = false; if (!sort_keys(r,r->events)) return false;
    unsigned rank = 0u;
    for (unsigned i = 0; i < r->events; ++i) { if (i && cut_compare(r->cut[r->keys[i-1u].index],r->cut[r->keys[i].index])) ++rank; r->rank[r->keys[i].index] = (unsigned short)rank; }
    return true;
}
static double cut_value(region_cut c) {
    double value = c.whole < 0 && c.numerator ? (double)(c.whole+1)-(double)(c.denominator-c.numerator)/(double)c.denominator : (double)c.whole+(double)c.numerator/(double)c.denominator;
    return value/(double)GTY_REGION_SCALE;
}
typedef gty_svg_xy xy;
static double pixel_area(const xy polygon[4],int x,int y) {
    xy a[12],b[12]; for (unsigned i = 0; i < 4u; ++i) a[i] = (xy){polygon[i].x-x,polygon[i].y-y};
    unsigned n = gty_svg_polygon_clip(a,4u,b,0u,0.,false); if (n == UINT_MAX) return NAN;
    n = gty_svg_polygon_clip(b,n,a,0u,1.,true); if (n == UINT_MAX) return NAN;
    n = gty_svg_polygon_clip(a,n,b,1u,0.,false); if (n == UINT_MAX) return NAN;
    n = gty_svg_polygon_clip(b,n,a,1u,1.,true); if (n == UINT_MAX) return NAN;
    double area = 0.; if (!n) return 0.; for (unsigned i = 0,j = n-1u; i < n; j = i++) area += fma(a[j].x,a[i].y,-a[i].x*a[j].y); return fabs(area)*.5;
}
static double edge_x(region_edge e,double y) { return (e.x+((double)e.dx*(y*(double)GTY_REGION_SCALE-e.y))/e.dy)/(double)GTY_REGION_SCALE; }
static bool trapezoid(gty_svg_region *r,unsigned left,unsigned right,unsigned lower,unsigned upper) {
    double y0 = cut_value(r->cut[lower]),y1 = cut_value(r->cut[upper]); if (!(y1 > y0)) { fail(r,GTY_CAPACITY_EXCEEDED); return false; }
    xy p[4] = {{edge_x(r->edge[left],y0),y0},{edge_x(r->edge[right],y0),y0},{edge_x(r->edge[right],y1),y1},{edge_x(r->edge[left],y1),y1}};
    unsigned pair = r->pair[left*GTY_REGION_EDGES+right]&REGION_EVENT_MASK;
    if (pair) { unsigned event = pair-1u; if (r->rank[event] == r->rank[lower]) p[0].x = p[1].x = r->cut[event].x/(double)GTY_REGION_SCALE; if (r->rank[event] == r->rank[upper]) p[2].x = p[3].x = r->cut[event].x/(double)GTY_REGION_SCALE; }
    if (!isfinite(p[0].x) || !isfinite(p[1].x) || !isfinite(p[2].x) || !isfinite(p[3].x) || p[0].x > p[1].x || p[3].x > p[2].x) { fail(r,GTY_CAPACITY_EXCEEDED); return false; }
    double xmin = fmin(p[0].x,p[3].x),xmax = fmax(p[1].x,p[2].x);
    int x0 = (int)fmax(r->left,floor(xmin)),x1 = (int)fmin((double)((int64_t)r->left+r->width),ceil(xmax)),bottom = (int)((int64_t)r->top-r->height),first = (int)fmax(bottom,floor(y0)),last = (int)fmin(r->top,ceil(y1));
    for (int y = first; y < last; ++y) for (int x = x0; x < x1; ++x) { if (!work(r,128u)) return false; double area = pixel_area(p,x,y); if (!isfinite(area)) { fail(r,GTY_CAPACITY_EXCEEDED); return false; } r->area[(size_t)(r->top-1-y)*r->width+(unsigned)(x-r->left)] += area; }
    return true;
}
static bool evaluate(gty_svg_region *r,const int *winding,unsigned root) {
    bool value[GTY_REGION_NODES] = {false,true};
    for (unsigned i = 2u; i <= root; ++i) { region_node n = r->node[i]; value[i] = n.kind == NODE_LEAF ? (r->evenodd[n.left] ? winding[n.left]%2 != 0 : winding[n.left] != 0) : n.kind == NODE_OR ? value[n.left] || value[n.right] : value[n.left] && value[n.right]; }
    return value[root];
}
gty_status gty_svg_region_raster(gty_svg_region *r,unsigned root,uint8_t **out) {
    if (!mutable_region(r)) return r->status;
    if (root >= r->nodes) return fail(r,GTY_INVALID_DATA);
    if (!r->width || !r->height) return fail(r,GTY_INVALID_STATE);
    r->sealed = true; size_t pixels = (size_t)r->width*r->height;
    if (!work(r,32u*(uint64_t)pixels)) return r->status;
    r->mask = allocate(r,pixels); if (!r->mask) return r->status;
    if (root == GTY_REGION_TRUE) memset(r->mask,255,pixels);
    else if (root != GTY_REGION_FALSE && r->edges) {
        r->area = allocate(r,pixels*sizeof(double)); if (!r->area || !crossings(r)) return r->status;
        unsigned short ordered[GTY_REGION_EVENTS]; unsigned cuts = 0u;
        for (unsigned i = 0; i < r->events; ++i) { unsigned index = r->keys[i].index; if (!i || r->rank[index] != r->rank[r->keys[i-1u].index]) ordered[cuts++] = (unsigned short)index; }
        r->sort_edges = true;
        for (r->band = 0u; r->band+1u < cuts; ++r->band) {
            unsigned count = 0u; for (unsigned i = 0; i < r->edges; ++i) { if (!work(r,1u)) return r->status; if (r->rank[r->edge[i].low] <= r->band && r->rank[r->edge[i].high] > r->band) r->keys[count++] = (region_key){r,(unsigned short)i}; }
            if (!sort_keys(r,count)) return r->status;
            int winding[GTY_REGION_LEAVES] = {0}; bool inside = false; unsigned left = 0u;
            for (unsigned i = 0; i < count;) {
                unsigned edge = r->keys[i].index,j = i;
                do { region_edge e = r->edge[r->keys[j++].index]; winding[e.leaf] += e.winding; } while (j < count && edge_compare(r,edge,r->keys[j].index) == 0);
                if (!work(r,r->nodes+j-i)) return r->status;
                bool next = evaluate(r,winding,root);
                if (next && !inside) left = edge;
                else if (!next && inside && !trapezoid(r,left,edge,ordered[r->band],ordered[r->band+1u])) return r->status;
                inside = next; i = j;
            }
            if (inside) return fail(r,GTY_INVALID_DATA);
        }
        /* Integration is nonnegative and its exact disjoint-region measure is
         * <=1. Allow only a bounded floating evaluation error, never clamp it.
         * Quantization itself is nearest-byte coverage, as for existing masks. */
        double error = (double)(r->events+1u)*2048.*DBL_EPSILON*32768.;
        for (size_t i = 0; i < pixels; ++i) { double area = r->area[i],byte = floor(area*255.+.5); if (!isfinite(area) || area < 0. || area > 1.+error || byte < 0. || byte > 255.) return fail(r,GTY_CAPACITY_EXCEEDED); r->mask[i] = (uint8_t)byte; }
        release(r,r->area,pixels*sizeof(double)); r->area = NULL;
    }
    *out = r->mask; r->mask = NULL; return GTY_OK;
}
