#include "svg_surface.h"
#include "svg_region.h"
#include "svg_tiles.h"
#include "svg_linear.h"
#include FT_OUTLINE_H
#include <stdlib.h>
#include <math.h>
#include <limits.h>

static float pixel_alpha(const float *p) { return p[SVG_FIXED_WEIGHT]+p[SVG_FOREGROUND_WEIGHT]; }
static uint8_t unit_byte(float value) { return (uint8_t)floorf(fminf(1.f,fmaxf(0.f,value))*255.f+.5f); }
typedef struct svg_paint_source { svg_paint paint; unsigned index; svg_matrix matrix; svg_viewport viewport; svg_style style; } svg_paint_source;
typedef struct svg_context { svg_paint_source fill,stroke; } svg_context;
typedef struct svg_walk { svg_font *owner; svg_program *program; svg_surface surface; FT_BBox box; const svg_context *context; bool ink,draw,clip_active[SVG_NODES],marker_active[SVG_NODES],mask_active[SVG_NODES]; unsigned visits; cleartty_status status; } svg_walk;
/* Each instance copies terminal sources before installing its own context. The
 * synchronous call owns the copy; nested references cannot retain stack borrows. */
static svg_paint_source paint_source(const svg_walk *w,unsigned index,svg_matrix matrix,svg_style style,svg_paint paint) {
    if (paint.kind == SVG_CONTEXT_FILL || paint.kind == SVG_CONTEXT_STROKE) {
        if (w->context) return paint.kind == SVG_CONTEXT_FILL ? w->context->fill : w->context->stroke;
        paint = (svg_paint){.kind = SVG_NONE}; /* Specified absent-context paint. */
    }
    if (paint.kind == SVG_CURRENT) paint = style.color;
    return (svg_paint_source){paint,index,matrix,w->owner->viewport,style};
}
static svg_context context_source(const svg_walk *w,unsigned index,svg_matrix matrix,svg_style style) {
    return (svg_context){paint_source(w,index,matrix,style,style.fill),paint_source(w,index,matrix,style,style.stroke)};
}
static bool work(svg_walk *w,uint64_t count) {
    w->status = svg_take_work(w->owner,count); return w->status == CLEARTTY_OK;
}
static float *surface_new(svg_walk *w) {
    size_t bytes = (size_t)w->surface.width*w->surface.height*SVG_CHANNELS*sizeof(float);
    if (bytes > SVG_TEMP_BYTES-w->owner->temp_bytes) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return NULL; }
    float *p = svg_storage(w->owner,bytes,&w->status);
    if (!p) return NULL;
    w->owner->temp_bytes += bytes; return p;
}
static bool surface_isolate(svg_walk *w) {
    float *p = surface_new(w); if (!p) return false;
    w->surface.pixels = p; w->surface.maximum = NULL; w->surface.expression = UINT_MAX; return true;
}
typedef struct svg_spans { svg_surface *surface; svg_walk *walk; svg_brush brush; float opacity; } svg_spans;
static void spans(int y,int count,const FT_Span *span,void *user) {
    svg_spans *s = user; svg_surface *t = s->surface; if (s->walk->status != CLEARTTY_OK) return;
    int row = t->top-1-y; if (row < 0 || (unsigned)row >= t->height) return;
    for (int i = 0; i < count; ++i) {
        int begin = span[i].x-t->left,end = begin+span[i].len;
        if (begin < 0) begin = 0;
        if (end > (int)t->width) end = (int)t->width;
        for (int x = begin; x < end; ++x) {
            svg_color color; s->walk->status = svg_sample_brush(&s->brush,(double)(x+t->left)+.5,-(double)y-.5,&color);
            if (s->walk->status != CLEARTTY_OK) return;
            float a = (float)color.alpha*s->opacity*span[i].coverage/255.f,k = (float)color.foreground;
            float *p = t->pixels+((size_t)(unsigned)row*t->width+(unsigned)x)*SVG_CHANNELS;
            for (unsigned c = 0; c < 3u; ++c) p[c] = (float)color.rgb[c]*a+p[c]*(1.f-a);
            p[SVG_FIXED_WEIGHT] = a*(1.f-k)+p[SVG_FIXED_WEIGHT]*(1.f-a);
            p[SVG_FOREGROUND_WEIGHT] = a*k+p[SVG_FOREGROUND_WEIGHT]*(1.f-a);
            if (t->maximum) { size_t at = (size_t)(unsigned)row*t->width+(unsigned)x; t->maximum[at] = a+t->maximum[at]*(1.f-a); }
        }
    }
}
static bool outline(svg_walk *w,svg_path_view path,svg_matrix m,FT_Outline *out) {
    svg_font *o = w->owner;
    if (!work(w,path.point_count)) return false;
    for (unsigned i = 0; i < path.point_count; ++i) {
        svg_point p = path.points[i]; double x = m.xx*p.x+m.xy*p.y+m.dx,y = -(m.yx*p.x+m.yy*p.y+m.dy);
        if (!isfinite(x) || !isfinite(y) || x < -32767. || x > 32767. || y < -32767. || y > 32767.) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return false; }
        o->raster_points[i] = (FT_Vector){(FT_Pos)llround(x*64.),(FT_Pos)llround(y*64.)}; o->raster_tags[i] = (unsigned char)p.tag;
    }
    /* FreeType checks/rasterizes the contour array synchronously without
     * modifying it; its outline API predates const-qualified input spans. */
    *out = (FT_Outline){(unsigned short)path.contour_count,(unsigned short)path.point_count,o->raster_points,o->raster_tags,(unsigned short *)path.contours,0};
    if (FT_Outline_Check(out)) { w->status = CLEARTTY_INVALID_DATA; return false; }
    return true;
}
typedef struct svg_mask { uint8_t *pixels; const svg_surface *surface; } svg_mask;
static void mask_spans(int y,int count,const FT_Span *span,void *user) {
    svg_mask *mask = user; const svg_surface *t = mask->surface;
    int row = t->top-1-y; if (row < 0 || (unsigned)row >= t->height) return;
    for (int i = 0; i < count; ++i) {
        int begin = span[i].x-t->left,end = begin+span[i].len;
        if (begin < 0) begin = 0;
        if (end > (int)t->width) end = (int)t->width;
        for (int x = begin; x < end; ++x) mask->pixels[(size_t)(unsigned)row*t->width+(unsigned)x] = span[i].coverage;
    }
}
static void mask_free(svg_walk *w,uint8_t *mask) { if (mask) { size_t bytes = (size_t)w->surface.width*w->surface.height; w->owner->temp_bytes -= bytes; svg_storage_release(w->owner,mask,bytes); } }
static uint8_t *mask_allocate(svg_walk *w) {
    size_t bytes = (size_t)w->surface.width*w->surface.height;
    if (!work(w,bytes)) return NULL;
    if (bytes > SVG_TEMP_BYTES-w->owner->temp_bytes) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return NULL; }
    uint8_t *pixels = svg_storage(w->owner,bytes,&w->status); if (!pixels) return NULL;
    w->owner->temp_bytes += bytes;
    return pixels;
}
static uint8_t *clip_mask(svg_walk *w,unsigned clip,svg_matrix parent,unsigned subject,bool own,svg_style subject_style,unsigned depth,unsigned clips);
static bool clip_frame(svg_walk *w,unsigned clip,svg_matrix *parent,unsigned subject,bool own,svg_style style,bool *effect) {
    *effect = true;
    if (w->owner->nodes[clip].clip_object) {
        svg_box box = {0}; w->status = svg_geometry_bounds(w->owner,subject,own,*parent,style,&w->visits,&box); if (w->status != CLEARTTY_OK) return false;
        /* SVG defines no effect for object units on zero-extent geometry. */
        if (!box.present || box.right == box.left || box.bottom == box.top) { *effect = false; return true; }
        svg_matrix map = {box.right-box.left,0,0,box.bottom-box.top,box.left,box.top};
        w->status = svg_multiply(*parent,map,parent); if (w->status != CLEARTTY_OK) return false;
    }
    return true;
}
static bool region_definition(svg_walk *w,svg_region *region,unsigned clip,svg_matrix parent,unsigned subject,bool own,svg_style subject_style,unsigned depth,unsigned clips,unsigned *out);
static bool region_geometry(svg_walk *w,svg_region *region,unsigned index,svg_matrix parent,svg_style inherited,unsigned depth,unsigned clips,unsigned *out) {
    if (depth >= SVG_DEPTH || w->visits == SVG_NODES) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return false; }
    ++w->visits; if (!work(w,1u)) return false;
    const svg_node *n = &w->owner->nodes[index]; svg_matrix matrix;
    svg_style style = svg_merge_style(inherited,n->style);
    w->status = svg_position(w->owner,n,style,parent,&matrix); if (w->status != CLEARTTY_OK) return false;
    w->status = svg_vector_device(w->owner,n,style,matrix,&matrix); if (w->status != CLEARTTY_OK) return false;
    if (style.clip != UINT_MAX) { if (clips == SVG_CLIPS) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return false; } ++clips; }
    unsigned result = REGION_FALSE;
    if (n->type == SVG_SHAPE) {
        svg_primitive_storage storage; svg_geometry geometry;
        w->status = svg_geometry_get(w->owner,n,style,&storage,&geometry); if (w->status != CLEARTTY_OK) return false;
        FT_Outline shape; if (!outline(w,geometry.path,matrix,&shape)) return false;
        w->status = svg_region_outline(region,&shape,style.clip_evenodd,&result); if (w->status != CLEARTTY_OK) return false;
    } else if (n->type == SVG_USE) { if (!region_geometry(w,region,n->reference,matrix,style,depth+1u,clips,&result)) return false; }
    else if (n->type == SVG_CLIP) {
        for (unsigned child = n->child; child != UINT_MAX; child = w->owner->nodes[child].next) if (w->owner->nodes[child].type != SVG_META) {
            unsigned term; if (!region_geometry(w,region,child,matrix,style,depth+1u,clips,&term)) return false;
            w->status = svg_region_combine(region,REGION_OR,result,term,&result); if (w->status != CLEARTTY_OK) return false;
        }
    } else { w->status = CLEARTTY_INVALID_DATA; return false; }
    if (style.clip != UINT_MAX) {
        unsigned nested; if (!region_definition(w,region,style.clip,matrix,index,false,style,depth+1u,clips,&nested)) return false;
        w->status = svg_region_combine(region,REGION_AND,result,nested,&result); if (w->status != CLEARTTY_OK) return false;
    }
    *out = result; return true;
}
static svg_viewport clip_viewport(const svg_walk *w,unsigned clip) {
    return w->owner->nodes[clip].clip_object ? (svg_viewport){.width = 1.,.height = 1.} : w->owner->viewport;
}
static bool region_definition(svg_walk *w,svg_region *region,unsigned clip,svg_matrix parent,unsigned subject,bool own,svg_style subject_style,unsigned depth,unsigned clips,unsigned *out) {
    if (w->clip_active[clip]) { w->status = CLEARTTY_INVALID_DATA; return false; }
    bool effect; if (!clip_frame(w,clip,&parent,subject,own,subject_style,&effect)) return false;
    if (!effect) { *out = REGION_TRUE; return true; }
    svg_style inherited = svg_definition_style(w->owner,w->owner->nodes[clip].parent);
    svg_viewport saved = w->owner->viewport; w->owner->viewport = clip_viewport(w,clip);
    w->clip_active[clip] = true; bool result = region_geometry(w,region,clip,parent,inherited,depth,clips,out); w->clip_active[clip] = false;
    w->owner->viewport = saved; return result;
}
static uint8_t *region_mask(svg_walk *w,unsigned clip,svg_matrix parent,unsigned subject,bool own,svg_style subject_style,unsigned depth,unsigned clips) {
    if (w->clip_active[clip]) { w->status = CLEARTTY_INVALID_DATA; return NULL; }
    bool effect; if (!clip_frame(w,clip,&parent,subject,own,subject_style,&effect) || !effect) return NULL;
    svg_region *region = NULL; uint8_t *mask = NULL;
    w->status = svg_region_create(w->owner,w->draw ? w->surface.left : 0,w->draw ? w->surface.top : 0,w->draw ? w->surface.width : 0u,w->draw ? w->surface.height : 0u,&region); if (w->status != CLEARTTY_OK) return NULL;
    svg_style inherited = svg_definition_style(w->owner,w->owner->nodes[clip].parent);
    svg_viewport saved = w->owner->viewport; w->owner->viewport = clip_viewport(w,clip);
    w->clip_active[clip] = true; unsigned root; if (region_geometry(w,region,clip,parent,inherited,depth,clips,&root) && w->draw) w->status = svg_region_raster(region,root,&mask); w->clip_active[clip] = false;
    w->owner->viewport = saved; svg_region_destroy(region); return mask;
}
static uint8_t *clip_geometry(svg_walk *w,unsigned index,svg_matrix parent,svg_style inherited,unsigned depth,unsigned clips) {
    if (depth >= SVG_DEPTH || w->visits == SVG_NODES) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return NULL; }
    ++w->visits; if (!work(w,1u)) return NULL;
    const svg_node *n = &w->owner->nodes[index]; svg_matrix m;
    svg_style style = svg_merge_style(inherited,n->style);
    w->status = svg_position(w->owner,n,style,parent,&m); if (w->status != CLEARTTY_OK) return NULL;
    w->status = svg_vector_device(w->owner,n,style,m,&m); if (w->status != CLEARTTY_OK) return NULL;
    if (style.clip != UINT_MAX) {
        if (clips == SVG_CLIPS) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return NULL; }
        ++clips;
    }
    uint8_t *pixels = NULL;
    if (n->type == SVG_SHAPE) {
        svg_primitive_storage storage; svg_geometry geometry;
        w->status = svg_geometry_get(w->owner,n,style,&storage,&geometry); if (w->status != CLEARTTY_OK) return NULL;
        FT_Outline shape; if (!outline(w,geometry.path,m,&shape)) return NULL;
        if (style.clip_evenodd) shape.flags |= FT_OUTLINE_EVEN_ODD_FILL;
        if (w->draw) {
            pixels = mask_allocate(w); if (!pixels) return NULL;
            if (shape.n_points != 0u) {
                svg_mask target = {pixels,&w->surface}; FT_Raster_Params params = {0};
                params.flags = FT_RASTER_FLAG_AA|FT_RASTER_FLAG_DIRECT|FT_RASTER_FLAG_CLIP; params.gray_spans = mask_spans; params.user = &target;
                params.clip_box = (FT_BBox){w->surface.left,w->surface.top-(int)w->surface.height,w->surface.left+(int)w->surface.width,w->surface.top};
                FT_Error error = FT_Outline_Render(w->owner->face->glyph->library,&shape,&params);
                if (error) w->status = error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA;
            }
        }
    } else if (n->type == SVG_USE) pixels = clip_geometry(w,n->reference,m,style,depth+1u,clips);
    else if (n->clip_child != UINT_MAX) pixels = clip_geometry(w,n->clip_child,m,style,depth+1u,clips);
    else if (w->draw) pixels = mask_allocate(w);
    if (w->status == CLEARTTY_OK && style.clip != UINT_MAX) {
        uint8_t *nested = clip_mask(w,style.clip,m,index,false,style,depth+1u,clips);
        if (w->status == CLEARTTY_OK && w->draw && nested) {
            size_t bytes = (size_t)w->surface.width*w->surface.height;
            if (work(w,bytes)) for (size_t i = 0; i < bytes; ++i) pixels[i] = (uint8_t)(((unsigned)pixels[i]*nested[i]+127u)/255u);
        }
        mask_free(w,nested);
    }
    if (w->status != CLEARTTY_OK) { mask_free(w,pixels); return NULL; }
    return pixels;
}
static uint8_t *clip_mask(svg_walk *w,unsigned clip,svg_matrix parent,unsigned subject,bool own,svg_style subject_style,unsigned depth,unsigned clips) {
    const svg_node *n = &w->owner->nodes[clip];
    if (n->clip_children > 1u) return region_mask(w,clip,parent,subject,own,subject_style,depth,clips);
    /* Explicit edges are checked in the document graph. Instance inheritance
     * can add an edge, so retain the active definition path through this call. */
    if (w->clip_active[clip]) { w->status = CLEARTTY_INVALID_DATA; return NULL; }
    bool effect; if (!clip_frame(w,clip,&parent,subject,own,subject_style,&effect) || !effect) return NULL;
    svg_style inherited = svg_definition_style(w->owner,n->parent);
    svg_viewport saved = w->owner->viewport; w->owner->viewport = clip_viewport(w,clip);
    w->clip_active[clip] = true;
    uint8_t *pixels = clip_geometry(w,clip,parent,inherited,depth,clips);
    w->clip_active[clip] = false; w->owner->viewport = saved; return pixels;
}
static void paint_shape(svg_walk *w,unsigned index,const svg_geometry *geometry,svg_matrix matrix,svg_style style,bool stroke) {
    svg_paint_source source = paint_source(w,index,matrix,style,stroke ? style.stroke : style.fill); svg_paint paint = source.paint;
    if (stroke ? paint.kind == SVG_NONE || svg_stroke_zero(style) : w->draw && (paint.kind == SVG_NONE || geometry->fill_empty)) return;
    FT_Outline shape;
    if (stroke) { w->status = svg_stroke_outline(w->owner,index,style,matrix,&shape); if (w->status != CLEARTTY_OK) return; }
    else { if (!outline(w,geometry->path,matrix,&shape)) return; if (style.evenodd) shape.flags |= FT_OUTLINE_EVEN_ODD_FILL; }
    if (paint.kind == SVG_NONE || (!stroke && geometry->fill_empty)) return;
    if (!shape.n_points) return;
    FT_BBox bounds; FT_Outline_Get_CBox(&shape,&bounds);
    svg_spans target = {0}; target.surface = &w->surface; target.walk = w; target.opacity = (float)(stroke ? style.stroke_opacity : style.fill_opacity);
    svg_viewport saved_viewport = w->owner->viewport; w->owner->viewport = source.viewport;
    w->status = svg_prepare_brush(w->owner,source.index,paint,source.matrix,source.style,&bounds,&w->visits,&target.brush);
    w->owner->viewport = saved_viewport; if (w->status != CLEARTTY_OK) return;
    unsigned mode = target.brush.kind == SVG_NONE ? 0u : target.brush.kind == SVG_MIXED ? 3u : target.brush.kind == SVG_CURRENT ? 2u : 1u;
    if (!w->draw) {
        w->owner->paint_mode |= mode;
        if (mode) {
            if (!w->ink) w->box = bounds;
            else { if (bounds.xMin < w->box.xMin) w->box.xMin = bounds.xMin; if (bounds.xMax > w->box.xMax) w->box.xMax = bounds.xMax; if (bounds.yMin < w->box.yMin) w->box.yMin = bounds.yMin; if (bounds.yMax > w->box.yMax) w->box.yMax = bounds.yMax; }
            w->ink = true;
        }
        return;
    }
    uint64_t pixels = (uint64_t)w->surface.width*w->surface.height;
    if (stroke && !work(w,pixels)) return;
    if (paint.kind == SVG_GRADIENT && !work(w,pixels*(target.brush.radial ? SVG_RADIAL_WORK : SVG_LINEAR_WORK))) return;
    if (!mode) return;
    FT_Raster_Params params = {0}; params.flags = FT_RASTER_FLAG_AA|FT_RASTER_FLAG_DIRECT|FT_RASTER_FLAG_CLIP;
    params.gray_spans = spans; params.user = &target;
    params.clip_box = (FT_BBox){w->surface.left,w->surface.top-(int)w->surface.height,w->surface.left+(int)w->surface.width,w->surface.top};
    FT_Error error = FT_Outline_Render(w->owner->face->glyph->library,&shape,&params);
    if (error) w->status = error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA;
}
static void paint_image(svg_walk *w,const svg_node *n,svg_matrix matrix,svg_style style) {
    svg_spans target = {0}; double quad[8]; bool empty;
    w->status = svg_image_prepare(w->owner,n,matrix,style,&target.brush,quad,&empty); if (w->status != CLEARTTY_OK || empty) return;
    if (!work(w,4u*64u)) return;
    FT_Vector points[4]; unsigned char tags[4] = {FT_CURVE_TAG_ON,FT_CURVE_TAG_ON,FT_CURVE_TAG_ON,FT_CURVE_TAG_ON}; unsigned short contour = 3u;
    for (unsigned i = 0; i < 4u; ++i) {
        double x = quad[i*2u],y = -quad[i*2u+1u];
        if (!isfinite(x) || !isfinite(y) || fabs(x) > 32767. || fabs(y) > 32767.) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return; }
        points[i] = (FT_Vector){(FT_Pos)llround(x*64.),(FT_Pos)llround(y*64.)};
    }
    FT_Outline shape = {1,4,points,tags,&contour,0}; FT_BBox bounds; FT_Outline_Get_CBox(&shape,&bounds);
    if (!w->draw) {
        w->owner->paint_mode |= 1u;
        if (!w->ink) w->box = bounds;
        else { if (bounds.xMin < w->box.xMin) w->box.xMin = bounds.xMin; if (bounds.xMax > w->box.xMax) w->box.xMax = bounds.xMax; if (bounds.yMin < w->box.yMin) w->box.yMin = bounds.yMin; if (bounds.yMax > w->box.yMax) w->box.yMax = bounds.yMax; }
        w->ink = true; return;
    }
    if (!work(w,(uint64_t)w->surface.width*w->surface.height*64u)) return;
    target.surface = &w->surface; target.walk = w; target.opacity = 1.f;
    FT_Raster_Params params = {0}; params.flags = FT_RASTER_FLAG_AA|FT_RASTER_FLAG_DIRECT|FT_RASTER_FLAG_CLIP; params.gray_spans = spans; params.user = &target;
    params.clip_box = (FT_BBox){w->surface.left,w->surface.top-(int)w->surface.height,w->surface.left+(int)w->surface.width,w->surface.top};
    FT_Error error = FT_Outline_Render(w->owner->face->glyph->library,&shape,&params); if (error) w->status = error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA;
}
static void walk(svg_walk *w,unsigned index,svg_matrix parent,svg_style inherited,unsigned depth,unsigned clips,bool instance,const svg_node *use);
static cleartty_status marker_angle(svg_direction direction,svg_matrix matrix,bool host,double *out) {
    double x = direction.x,y = direction.y;
    if (host) { x = fma(matrix.xx,direction.x,matrix.xy*direction.y); y = fma(matrix.yx,direction.x,matrix.yy*direction.y); }
    if (!isfinite(x) || !isfinite(y) || (x == 0. && y == 0.)) return CLEARTTY_CAPACITY_EXCEEDED;
    *out = atan2(y,x); return CLEARTTY_OK;
}
static uint8_t *viewport_coverage(svg_walk *w,svg_matrix m,double width,double height) {
    if (!work(w,4u*64u)) return NULL;
    FT_Vector points[4]; unsigned char tags[4] = {FT_CURVE_TAG_ON,FT_CURVE_TAG_ON,FT_CURVE_TAG_ON,FT_CURVE_TAG_ON}; unsigned short contour = 3u;
    for (unsigned i = 0; i < 4u; ++i) {
        double x = i == 1u || i == 2u ? width : 0.,y = i >= 2u ? height : 0.;
        double px = fma(m.xx,x,fma(m.xy,y,m.dx)),py = -fma(m.yx,x,fma(m.yy,y,m.dy));
        if (!isfinite(px) || !isfinite(py) || fabs(px) > 32767. || fabs(py) > 32767.) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return NULL; }
        points[i] = (FT_Vector){(FT_Pos)llround(px*64.),(FT_Pos)llround(py*64.)};
    }
    uint8_t *pixels = mask_allocate(w); if (!pixels) return NULL;
    svg_mask mask = {pixels,&w->surface}; FT_Outline shape = {1,4,points,tags,&contour,0}; FT_Raster_Params params = {0};
    params.flags = FT_RASTER_FLAG_AA|FT_RASTER_FLAG_DIRECT|FT_RASTER_FLAG_CLIP; params.gray_spans = mask_spans; params.user = &mask;
    params.clip_box = (FT_BBox){w->surface.left,w->surface.top-(int)w->surface.height,w->surface.left+(int)w->surface.width,w->surface.top};
    FT_Error error = FT_Outline_Render(w->owner->face->glyph->library,&shape,&params);
    if (error) { w->status = error == FT_Err_Out_Of_Memory ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA; mask_free(w,pixels); return NULL; }
    return pixels;
}
static bool has_mask(svg_style style) {
    for (unsigned i = 0; i < style.mask_count; ++i) if (style.mask_sources[i].kind != SVG_SOURCE_NONE) return true;
    return false;
}
static unsigned mask_mode(svg_style s,unsigned index) { return s.mask_mode_count ? s.mask_modes[index%s.mask_mode_count] : SVG_MASK_MATCH; }
static unsigned mask_composite(svg_style s,unsigned index) { return s.mask_composite_count ? s.mask_composites[index%s.mask_composite_count] : SVG_MASK_ADD; }
/* Success transfers the drawn definition surface; bounds-only calls transfer no
 * storage. Ignore is the existing SVG zero-object-extent no-effect case. */
static void mask_definition(svg_walk *w,unsigned mask,unsigned subject,bool own,svg_matrix parent,svg_style subject_style,unsigned depth,unsigned clips,svg_surface *out,bool *alpha,bool *ignored) {
    *ignored = false;
    if (w->mask_active[mask]) { w->status = CLEARTTY_INVALID_DATA; return; }
    svg_mask_frame frame;
    w->status = svg_mask_region(w->owner,mask,subject,own,parent,subject_style,&w->visits,&frame); if (w->status != CLEARTTY_OK) return; if (frame.ignored) { *ignored = true; return; }
    svg_walk mw = *w; mw.ink = false; mw.context = NULL; mw.mask_active[mask] = true;
    if (w->draw && !surface_isolate(&mw)) { w->status = mw.status; return; }
    svg_font *o = w->owner; svg_viewport saved_viewport = o->viewport; unsigned saved_mode = o->paint_mode;
    svg_style inherited = svg_definition_style(o,o->nodes[mask].parent),computed = svg_merge_style(inherited,o->nodes[mask].style);
    o->viewport = frame.viewport;
    walk(&mw,mask,frame.content,inherited,depth+1u,clips,true,NULL);
    o->viewport = saved_viewport; o->paint_mode = saved_mode;
    uint8_t *region = NULL;
    if (mw.status == CLEARTTY_OK && w->draw) {
        region = viewport_coverage(&mw,frame.region,frame.width,frame.height);
        if (mw.status == CLEARTTY_OK) mw.status = svg_surface_finish(o,w->program,&mw.surface,region,NULL,1.f);
    }
    mask_free(&mw,region);
    if (w->draw) { if (mw.status == CLEARTTY_OK) *out = mw.surface; else svg_surface_dispose(o,&mw.surface); }
    *alpha = computed.mask_alpha;
    w->visits = mw.visits; w->status = mw.status;
}
static const svg_layout_value *layout_value(svg_style style,unsigned kind,unsigned index) {
    svg_layout_list list = style.mask_layout[kind]; return list.count ? list.values+index%list.count : NULL;
}
static void mask_image(svg_walk *w,const svg_mask_source *source,unsigned index,unsigned subject,bool own,svg_matrix parent,svg_style style,unsigned mode,svg_surface *out) {
    svg_tile_style tile = {.repeat = {SVG_TILE_REPEAT,SVG_TILE_REPEAT}}; unsigned origin_kind = SVG_BOX_BORDER,clip_kind = SVG_BOX_BORDER;
    const svg_layout_value *value = layout_value(style,SVG_LAYOUT_POSITION,index); if (value) { tile.position[0] = value->position[0]; tile.position[1] = value->position[1]; }
    value = layout_value(style,SVG_LAYOUT_SIZE,index); if (value) { tile.size[0] = value->size.axis[0]; tile.size[1] = value->size.axis[1]; tile.sizing = value->size.sizing; }
    value = layout_value(style,SVG_LAYOUT_REPEAT,index); if (value) { tile.repeat[0] = value->repeat[0]; tile.repeat[1] = value->repeat[1]; }
    value = layout_value(style,SVG_LAYOUT_ORIGIN,index); if (value) origin_kind = value->box;
    value = layout_value(style,SVG_LAYOUT_CLIP,index); if (value) clip_kind = value->box;
    svg_box origin,clip; svg_font *o = w->owner;
    w->status = svg_mask_box(o,origin_kind,false,subject,own,parent,style,&w->visits,&origin); if (w->status != CLEARTTY_OK) return;
    w->status = svg_mask_box(o,clip_kind,true,subject,own,parent,style,&w->visits,&clip); if (w->status != CLEARTTY_OK) return;
    svg_tile_rect area = {origin.left,origin.top,origin.right-origin.left,origin.bottom-origin.top},painting = {clip.left,clip.top,clip.right-clip.left,clip.bottom-clip.top}; svg_tiles tiles;
    if (source->kind == SVG_SOURCE_LINEAR) {
        w->status = svg_tiles_layout_gradient(o,&tile,area,&tiles); if (w->status != CLEARTTY_OK) return;
        if (tiles.empty) { if (w->draw) { *out = w->surface; out->maximum = NULL; out->expression = UINT_MAX; out->pixels = surface_new(w); } return; }
        svg_linear_stop stops[SVG_STOPS]; svg_linear gradient;
        w->status = svg_css_linear_prepare(o,source->reference,tiles.axis[0].extent,tiles.axis[1].extent,style.color,stops,&gradient); if (w->status != CLEARTTY_OK || !w->draw) return;
        float *pixels = NULL; w->status = svg_tiles_linear_raster(o,&tiles,&gradient,parent,clip_kind == SVG_BOX_NONE ? NULL : &painting,w->surface.left,-w->surface.top,w->surface.width,w->surface.height,&pixels);
        if (w->status == CLEARTTY_OK) { *out = w->surface; out->maximum = NULL; out->expression = UINT_MAX; out->pixels = pixels; } return;
    }
    w->status = svg_tiles_layout(o,&tile,source->width,source->height,area,&tiles); if (w->status != CLEARTTY_OK || !w->draw) return;
    svg_tile_image image = {vstr_from_buf((const char *)source->pixels,(size_t)source->width*source->height*4u),source->width,source->height,style.image_nearest}; float *coverage = NULL;
    w->status = svg_tiles_raster(o,&tiles,&image,parent,clip_kind == SVG_BOX_NONE ? NULL : &painting,w->surface.left,-w->surface.top,w->surface.width,w->surface.height,mode != SVG_MASK_LUMINANCE,&coverage); if (w->status != CLEARTTY_OK) return;
    size_t pixels = (size_t)w->surface.width*w->surface.height;
    if (work(w,(uint64_t)pixels*4u)) {
        *out = w->surface; out->maximum = NULL; out->expression = UINT_MAX; out->pixels = surface_new(w);
        if (w->status == CLEARTTY_OK) for (size_t i = 0; i < pixels; ++i) { float *p = out->pixels+i*SVG_CHANNELS; p[0] = p[1] = p[2] = p[SVG_FIXED_WEIGHT] = coverage[i]; }
    }
    svg_storage_release(o,coverage,pixels*sizeof(float)); o->temp_bytes -= pixels*sizeof(float);
}
static void apply_masks(svg_walk *w,unsigned subject,bool own,svg_matrix parent,svg_style style,unsigned depth,unsigned clips) {
    if (!has_mask(style)) return;
    svg_surface combined = {0}; bool present = false;
    for (unsigned j = style.mask_count; j > 0u && w->status == CLEARTTY_OK;) {
        unsigned i = --j,mask = style.mask_sources[i].reference,mode = mask_mode(style,i); svg_surface current = {0}; bool alpha = false,ignored = false;
        if (style.mask_sources[i].kind == SVG_SOURCE_RASTER || style.mask_sources[i].kind == SVG_SOURCE_LINEAR) { mask_image(w,style.mask_sources+i,i,subject,own,parent,style,mode,&current); alpha = true; }
        else if (style.mask_sources[i].kind == SVG_SOURCE_LOCAL) mask_definition(w,mask,subject,own,parent,style,depth,clips,&current,&alpha,&ignored);
        else if (w->draw) { current = w->surface; current.maximum = NULL; current.expression = UINT_MAX; current.pixels = surface_new(w); }
        if (ignored) continue;
        if (w->draw && w->status == CLEARTTY_OK) {
            if (mode != SVG_MASK_MATCH) alpha = mode == SVG_MASK_ALPHA;
            if (style.mask_count == 1u) w->status = svg_surface_mask(w->owner,w->program,&w->surface,&current,alpha);
            else {
                w->status = svg_surface_coverage(w->owner,w->program,&current,alpha);
                if (w->status == CLEARTTY_OK) {
                    if (!present) { combined = current; current = (svg_surface){0}; present = true; }
                    else w->status = svg_surface_mask_composite(w->owner,w->program,&current,&combined,mask_composite(style,i));
                }
            }
        }
        if (w->draw) svg_surface_dispose(w->owner,&current);
    }
    if (w->draw && w->status == CLEARTTY_OK && present) w->status = svg_surface_mask(w->owner,w->program,&w->surface,&combined,true);
    svg_surface_dispose(w->owner,&combined);
}
static void marker_instance(svg_walk *w,unsigned marker,unsigned subject_index,svg_matrix subject,svg_style style,const svg_vertex *vertex,unsigned role,unsigned depth,unsigned clips) {
    svg_font *o = w->owner; const svg_node *n = &o->nodes[marker]; const svg_marker *definition = &n->marker;
    if (w->marker_active[marker]) { w->status = CLEARTTY_INVALID_DATA; return; }
    svg_marker_frame layout; w->status = svg_marker_layout(o,definition,style,&layout); if (w->status != CLEARTTY_OK || layout.empty) return;
    svg_viewport viewport = layout.viewport,saved_viewport = o->viewport;
    double units = layout.units;
    bool host = svg_vector_stroke(style) && definition->stroke_units;
    svg_matrix frame = subject,direction = subject;
    if (host) {
        double sx = (double)o->face->size->metrics.x_scale/(65536.*64.),sy = (double)o->face->size->metrics.y_scale/(65536.*64.);
        if (sx <= 0. || sy <= 0.) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return; }
        direction = (svg_matrix){subject.xx/sx,subject.xy/sx,subject.yx/sy,subject.yy/sy,0,0};
        frame = (svg_matrix){sx,0,0,sy,fma(subject.xx,vertex->x,fma(subject.xy,vertex->y,subject.dx)),fma(subject.yx,vertex->x,fma(subject.yy,vertex->y,subject.dy))};
    }
    double angle = definition->angle;
    if (definition->orient) {
        double incoming,outgoing; w->status = marker_angle(vertex->incoming,direction,host,&incoming); if (w->status != CLEARTTY_OK) return;
        w->status = marker_angle(vertex->outgoing,direction,host,&outgoing); if (w->status != CLEARTTY_OK) return;
        angle = (vertex->flags&SVG_SUBPATH_START) && !(vertex->flags&SVG_VERTEX_CLOSED) ? outgoing : (vertex->flags&SVG_SUBPATH_END) && !(vertex->flags&SVG_VERTEX_CLOSED) ? incoming : incoming+.5*remainder(outgoing-incoming,2.*acos(-1.));
        if (definition->orient == 2u && role == SVG_MARK_START) angle += acos(-1.);
    } else if (host) {
        w->status = marker_angle((svg_direction){cos(angle),sin(angle)},direction,true,&angle); if (w->status != CLEARTTY_OK) return;
    }
    double c = cos(angle)*units,s = sin(angle)*units;
    svg_matrix placement = {c,-s,s,c,host ? 0. : vertex->x,host ? 0. : vertex->y},view = svg_viewport_matrix(&viewport),base,content;
    double rx = layout.ref[0],ry = layout.ref[1];
    svg_matrix reference = svg_identity(); reference.dx = -fma(view.xx,rx,view.dx); reference.dy = -fma(view.yy,ry,view.dy);
    w->status = svg_multiply(frame,placement,&base); if (w->status != CLEARTTY_OK) return;
    w->status = svg_multiply(base,reference,&base); if (w->status != CLEARTTY_OK) return;
    w->status = svg_multiply(base,view,&content); if (w->status != CLEARTTY_OK) return;
    double det; w->status = svg_determinant(content,&det); if (w->status != CLEARTTY_OK) return;
    if (det == 0.) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return; }
    svg_style inherited = svg_definition_style(o,n->parent),computed = svg_merge_style(inherited,n->style);
    bool hidden = !computed.overflow_visible;
    if (hidden && clips == SVG_CLIPS) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return; }
    svg_surface saved = w->surface; bool isolated = w->draw && hidden;
    if (isolated && !surface_isolate(w)) return;
    svg_context context = context_source(w,subject_index,subject,style); const svg_context *saved_context = w->context;
    w->context = &context; o->viewport = viewport; w->marker_active[marker] = true;
    walk(w,marker,content,inherited,depth+1u,clips+(hidden ? 1u : 0u),true,NULL);
    w->marker_active[marker] = false; o->viewport = saved_viewport; w->context = saved_context;
    if (isolated) {
        svg_surface child = w->surface; w->surface = saved; uint8_t *mask = NULL;
        if (w->status == CLEARTTY_OK) mask = viewport_coverage(w,base,viewport.width,viewport.height);
        if (w->status == CLEARTTY_OK) w->status = svg_surface_merge(o,w->program,&w->surface,&child,mask,NULL,1.f);
        mask_free(w,mask); svg_surface_dispose(o,&child);
    }
}
static void paint_markers(svg_walk *w,unsigned index,const svg_geometry *geometry,svg_matrix matrix,svg_style style,unsigned depth,unsigned clips) {
    if (geometry->paint_empty || !geometry->vertex_count || (style.markers[0] == UINT_MAX && style.markers[1] == UINT_MAX && style.markers[2] == UINT_MAX)) return;
    double det; w->status = svg_determinant(matrix,&det); if (w->status != CLEARTTY_OK || det == 0.) return;
    for (unsigned phase = 0; phase < 3u && w->status == CLEARTTY_OK; ++phase) if (style.markers[phase] != UINT_MAX) {
        for (unsigned i = 0; i < geometry->vertex_count && w->status == CLEARTTY_OK; ++i) {
            if (!work(w,64u)) return;
            const svg_vertex *vertex = &geometry->vertices[i]; unsigned role = 1u<<phase;
            if (vertex->roles&role) marker_instance(w,style.markers[phase],index,matrix,style,vertex,role,depth,clips);
        }
    }
}
static void ordered_shape(svg_walk *w,unsigned index,svg_matrix matrix,svg_style style,unsigned depth,unsigned clips) {
    svg_primitive_storage storage; svg_geometry geometry;
    w->status = svg_geometry_get(w->owner,&w->owner->nodes[index],style,&storage,&geometry); if (w->status != CLEARTTY_OK) return;
    for (unsigned stage = 0; stage < 3u && w->status == CLEARTTY_OK; ++stage) {
        unsigned operation = (style.paint_order>>(stage*2u))&3u;
        if (operation == SVG_OP_MARKERS) paint_markers(w,index,&geometry,matrix,style,depth,clips);
        else paint_shape(w,index,&geometry,matrix,style,operation == SVG_OP_STROKE);
    }
}
static void use_instance(svg_walk *w,unsigned index,svg_matrix matrix,svg_style style,unsigned depth,unsigned clips) {
    svg_context context = context_source(w,index,matrix,style); const svg_context *saved = w->context;
    w->context = &context;
    const svg_node *n = &w->owner->nodes[index]; walk(w,n->reference,matrix,style,depth+1u,clips,true,n);
    w->context = saved;
}
static void walk_content(svg_walk *w,unsigned index,svg_matrix m,svg_style style,unsigned depth,unsigned clips,const svg_matrix *frame) {
    svg_font *o = w->owner; const svg_node *n = &o->nodes[index];
    if (frame) { if (clips == SVG_CLIPS) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return; } ++clips; }
    if (style.clip != UINT_MAX) {
        if (clips == SVG_CLIPS) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return; }
        ++clips;
        if (!w->draw) { (void)clip_mask(w,style.clip,m,index,false,style,0u,clips); if (w->status != CLEARTTY_OK) return; }
    }
    if (has_mask(style)) {
        if (clips == SVG_CLIPS) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return; }
        ++clips;
        if (!w->draw) { apply_masks(w,index,false,m,style,depth,clips); if (w->status != CLEARTTY_OK) return; }
    }
    if (!w->draw) {
        if (n->type == SVG_SHAPE) ordered_shape(w,index,m,style,depth,clips);
        if (n->type == SVG_IMAGE) paint_image(w,n,m,style);
        for (unsigned child = n->child; child != UINT_MAX; child = o->nodes[child].next) walk(w,child,m,style,depth+1u,clips,false,NULL);
        if (n->type == SVG_USE) use_instance(w,index,m,style,depth,clips);
        return;
    }
    uint64_t pixels = (uint64_t)w->surface.width*w->surface.height;
    if (!work(w,pixels)) return;
    double opacity = n->type == SVG_MASK_NODE ? 1. : style.opacity;
    svg_surface saved = w->surface; bool isolated = opacity != 1. || style.clip != UINT_MAX || has_mask(style) || frame;
    if (isolated && !surface_isolate(w)) return;
    if (n->type == SVG_SHAPE) ordered_shape(w,index,m,style,depth,clips);
    if (n->type == SVG_IMAGE) paint_image(w,n,m,style);
    for (unsigned child = n->child; child != UINT_MAX; child = o->nodes[child].next) walk(w,child,m,style,depth+1u,clips,false,NULL);
    if (n->type == SVG_USE) use_instance(w,index,m,style,depth,clips);
    if (isolated) {
        if (w->status == CLEARTTY_OK && has_mask(style)) apply_masks(w,index,false,m,style,depth,clips);
        svg_surface child = w->surface; w->surface = saved;
        uint8_t *mask = NULL,*viewport_mask = NULL;
        if (w->status == CLEARTTY_OK && style.clip != UINT_MAX) mask = clip_mask(w,style.clip,m,index,false,style,0u,clips);
        if (w->status == CLEARTTY_OK && frame) viewport_mask = viewport_coverage(w,*frame,o->viewport.width,o->viewport.height);
        if (w->status == CLEARTTY_OK) w->status = svg_surface_merge(o,w->program,&w->surface,&child,mask,viewport_mask,(float)opacity);
        mask_free(w,mask); mask_free(w,viewport_mask);
        svg_surface_dispose(o,&child);
    }
}
static void walk(svg_walk *w,unsigned index,svg_matrix parent,svg_style inherited,unsigned depth,unsigned clips,bool instance,const svg_node *use) {
    if (w->status != CLEARTTY_OK) return;
    if (depth >= SVG_DEPTH || w->visits == SVG_NODES) { w->status = CLEARTTY_CAPACITY_EXCEEDED; return; }
    ++w->visits; svg_font *o = w->owner; const svg_node *n = &o->nodes[index];
    if (n->type == SVG_DEFS || n->type == SVG_META || n->type == SVG_CLIP || n->type == SVG_LINEAR || n->type == SVG_RADIAL || n->type == SVG_STOP || ((n->type == SVG_MARKER || n->type == SVG_SYMBOL || n->type == SVG_MASK_NODE) && !instance)) return;
    if (!w->draw && !work(w,1u)) return;
    svg_style style = svg_merge_style(inherited,n->style); svg_matrix m = parent,frame;
    if (n->type != SVG_ROOT) w->status = svg_position(o,n,style,parent,&m);
    if (w->status != CLEARTTY_OK) return;
    svg_viewport saved = o->viewport; bool viewport = n->type == SVG_VIEWPORT || n->type == SVG_SYMBOL;
    if (viewport) {
        svg_viewport v; bool empty; w->status = svg_frame_view(o,n,style,use,use ? &inherited : NULL,&v,&empty); if (w->status != CLEARTTY_OK || empty) return;
        frame = m; w->status = svg_multiply(m,svg_viewport_matrix(&v),&m); if (w->status != CLEARTTY_OK) return;
        o->viewport = v;
    }
    if (n->type != SVG_ROOT) w->status = svg_vector_device(o,n,style,m,&m);
    if (w->status == CLEARTTY_OK && viewport && svg_vector_coordinates(n,style)) {
        svg_matrix inverse; cleartty_status frame_status = svg_take_work(o,16u);
        if (frame_status != CLEARTTY_OK) { w->status = frame_status; o->viewport = saved; return; }
        frame_status = svg_inverse(svg_viewport_matrix(&o->viewport),&inverse);
        if (frame_status != CLEARTTY_OK) { w->status = frame_status; o->viewport = saved; return; }
        w->status = svg_multiply(m,inverse,&frame);
    }
    if (w->status == CLEARTTY_OK) walk_content(w,index,m,style,depth,clips,viewport && !style.overflow_visible ? &frame : NULL);
    o->viewport = saved;
}
cleartty_status svg_render_document(svg_font *o,unsigned selected,uint32_t max_width,uint32_t max_height,svg_raster *out) {
    o->glyph_work = SVG_GLYPH_WORK; o->paint_mode = 0;
    svg_matrix view = svg_view_matrix(o);
    double sx = (double)o->face->size->metrics.x_scale/(65536.*64.),sy = (double)o->face->size->metrics.y_scale/(65536.*64.);
    /* Root transform is outside the viewport/viewBox transformation (SVG2 8.6). */
    svg_matrix scale = {sx,0,0,sy,0,0},base,root_matrix;
    cleartty_status status = svg_multiply(o->nodes[0].matrix,view,&root_matrix); if (status != CLEARTTY_OK) return status;
    status = svg_multiply(scale,root_matrix,&base); if (status != CLEARTTY_OK) return status;
    svg_style initial = svg_initial_style();
    svg_style root = svg_merge_style(initial,o->nodes[0].style),inherited = initial;
    status = svg_vector_device(o,&o->nodes[0],root,base,&base); if (status != CLEARTTY_OK) return status;
    if (selected != 0u) inherited = root;
    svg_program program = {0}; svg_walk w = {0}; w.owner = o; w.program = &program; w.status = CLEARTTY_OK;
    bool root_clip = selected != 0u && root.clip != UINT_MAX;
    bool root_mask = selected != 0u && has_mask(root);
    unsigned root_effects = (root_clip ? 1u : 0u)+(root_mask ? 1u : 0u);
    if (root_clip) { (void)clip_mask(&w,root.clip,base,selected,true,root,0u,root_effects); if (w.status != CLEARTTY_OK) return w.status; }
    if (root_mask) { apply_masks(&w,selected,true,base,root,0u,root_effects); if (w.status != CLEARTTY_OK) return w.status; }
    walk(&w,selected,base,inherited,0u,root_effects,true,NULL);
    if (w.status != CLEARTTY_OK || !w.ink) return w.status;
    int left = (int)floor((double)w.box.xMin/64.),right = (int)ceil((double)w.box.xMax/64.),bottom = (int)floor((double)w.box.yMin/64.),top = (int)ceil((double)w.box.yMax/64.);
    unsigned width = (unsigned)(right-left),height = (unsigned)(top-bottom);
    if (width > max_width || height > max_height || ((o->paint_mode&2u) && height > max_height/2u)) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!width || !height) return CLEARTTY_OK;
    program.width = width; program.height = height;
    w.surface = (svg_surface){.left = left,.top = top,.width = width,.height = height,.expression = UINT_MAX}; w.surface.pixels = surface_new(&w); if (!w.surface.pixels) return w.status;
    w.draw = true; w.visits = 0u; walk(&w,selected,base,inherited,0u,root_effects,true,NULL);
    uint8_t *mask = NULL;
    if (w.status == CLEARTTY_OK && root_mask) apply_masks(&w,selected,true,base,root,0u,root_effects);
    if (w.status == CLEARTTY_OK && root_clip) mask = clip_mask(&w,root.clip,base,selected,true,root,0u,root_effects);
    if (w.status == CLEARTTY_OK && selected != 0u) w.status = svg_surface_finish(o,&program,&w.surface,mask,NULL,(float)root.opacity);
    mask_free(&w,mask);
    if (w.status == CLEARTTY_OK && w.surface.expression != UINT_MAX) w.status = svg_surface_flush(o,&program,&w.surface);
    unsigned minx = width,miny = height,maxx = 0,maxy = 0;
    if (w.status == CLEARTTY_OK) for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x)
        if (svg_surface_alpha(&w.surface,(size_t)y*width+x) >= .5f/255.f) { if (x < minx) minx = x; if (y < miny) miny = y; if (x+1u > maxx) maxx = x+1u; if (y+1u > maxy) maxy = y+1u; }
    svg_raster result = {0};
    if (w.status == CLEARTTY_OK && maxx > minx && maxy > miny) {
        result.width = maxx-minx; result.height = maxy-miny; result.left = (int16_t)(left+(int)minx); result.top = (int16_t)(top-(int)miny); result.foreground = o->paint_mode == 2u;
        result.mixed = o->paint_mode == 3u;
        if (w.surface.expression != UINT_MAX) {
            result.foreground = result.mixed = false;
            w.status = svg_program_raster(o,&program,&w.surface,minx,miny,result.width,result.height,max_height,&result);
        } else {
            size_t plane_bytes = (size_t)result.width*result.height*4u,bytes = plane_bytes*(result.mixed ? 2u : 1u);
            if (bytes > SVG_TEMP_BYTES-o->temp_bytes) w.status = CLEARTTY_CAPACITY_EXCEEDED;
            else result.pixels = svg_storage(o,bytes,&w.status);
            if (result.pixels) for (unsigned y = 0; y < result.height; ++y) for (unsigned x = 0; x < result.width; ++x) {
                const float *p = w.surface.pixels+((size_t)(y+miny)*width+x+minx)*SVG_CHANNELS;
                uint8_t *q = result.pixels+((size_t)y*result.width+x)*4u;
                if (result.mixed) {
                    float a = pixel_alpha(p),fixed = p[SVG_FIXED_WEIGHT];
                    for (unsigned c = 0; c < 3u; ++c) q[c] = unit_byte(fixed > 0.f ? fminf(1.f,p[c]/fixed)*a : 0.f);
                    q[3] = unit_byte(a); uint8_t weight = unit_byte(a > 0.f ? p[SVG_FOREGROUND_WEIGHT]/a : 0.f);
                    for (unsigned c = 0; c < 4u; ++c) q[plane_bytes+c] = weight;
                } else if (result.foreground) {
                    for (unsigned c = 0; c < 4u; ++c) q[c] = unit_byte(p[SVG_FOREGROUND_WEIGHT]);
                } else {
                    for (unsigned c = 0; c < 3u; ++c) q[c] = unit_byte(p[c]);
                    q[3] = unit_byte(p[SVG_FIXED_WEIGHT]);
                }
            }
            if (result.pixels) { result.allocator = o->memory.allocator; result.pixel_bytes = bytes; }
        }
    }
    svg_surface_dispose(o,&w.surface); svg_program_dispose(o,&program);
    if (w.status == CLEARTTY_OK) *out = result; else svg_raster_destroy(&result);
    return w.status;
}
