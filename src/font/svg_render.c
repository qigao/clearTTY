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
typedef struct svg_paint_source { gty_svg_paint paint; unsigned index; gty_svg_matrix matrix; gty_svg_viewport viewport; gty_svg_style style; } svg_paint_source;
typedef struct svg_context { svg_paint_source fill,stroke; } svg_context;
typedef struct svg_walk { gty_svg_font *owner; svg_program *program; svg_surface surface; FT_BBox box; const svg_context *context; bool ink,draw,clip_active[GTY_SVG_NODES],marker_active[GTY_SVG_NODES],mask_active[GTY_SVG_NODES]; unsigned visits; gty_status status; } svg_walk;
/* Each instance copies terminal sources before installing its own context. The
 * synchronous call owns the copy; nested references cannot retain stack borrows. */
static svg_paint_source paint_source(const svg_walk *w,unsigned index,gty_svg_matrix matrix,gty_svg_style style,gty_svg_paint paint) {
    if (paint.kind == GTY_SVG_CONTEXT_FILL || paint.kind == GTY_SVG_CONTEXT_STROKE) {
        if (w->context) return paint.kind == GTY_SVG_CONTEXT_FILL ? w->context->fill : w->context->stroke;
        paint = (gty_svg_paint){.kind = GTY_SVG_NONE}; /* Specified absent-context paint. */
    }
    if (paint.kind == GTY_SVG_CURRENT) paint = style.color;
    return (svg_paint_source){paint,index,matrix,w->owner->viewport,style};
}
static svg_context context_source(const svg_walk *w,unsigned index,gty_svg_matrix matrix,gty_svg_style style) {
    return (svg_context){paint_source(w,index,matrix,style,style.fill),paint_source(w,index,matrix,style,style.stroke)};
}
static bool work(svg_walk *w,uint64_t count) {
    w->status = gty_svg_take_work(w->owner,count); return w->status == GTY_OK;
}
static float *surface_new(svg_walk *w) {
    size_t bytes = (size_t)w->surface.width*w->surface.height*SVG_CHANNELS*sizeof(float);
    if (bytes > GTY_SVG_TEMP_BYTES-w->owner->temp_bytes) { w->status = GTY_CAPACITY_EXCEEDED; return NULL; }
    float *p = gty_svg_storage(w->owner,bytes,&w->status);
    if (!p) return NULL;
    w->owner->temp_bytes += bytes; return p;
}
static bool surface_isolate(svg_walk *w) {
    float *p = surface_new(w); if (!p) return false;
    w->surface.pixels = p; w->surface.maximum = NULL; w->surface.expression = UINT_MAX; return true;
}
typedef struct svg_spans { svg_surface *surface; svg_walk *walk; gty_svg_brush brush; float opacity; } svg_spans;
static void spans(int y,int count,const FT_Span *span,void *user) {
    svg_spans *s = user; svg_surface *t = s->surface; if (s->walk->status != GTY_OK) return;
    int row = t->top-1-y; if (row < 0 || (unsigned)row >= t->height) return;
    for (int i = 0; i < count; ++i) {
        int begin = span[i].x-t->left,end = begin+span[i].len;
        if (begin < 0) begin = 0;
        if (end > (int)t->width) end = (int)t->width;
        for (int x = begin; x < end; ++x) {
            gty_svg_color color; s->walk->status = gty_svg_sample_brush(&s->brush,(double)(x+t->left)+.5,-(double)y-.5,&color);
            if (s->walk->status != GTY_OK) return;
            float a = (float)color.alpha*s->opacity*span[i].coverage/255.f,k = (float)color.foreground;
            float *p = t->pixels+((size_t)(unsigned)row*t->width+(unsigned)x)*SVG_CHANNELS;
            for (unsigned c = 0; c < 3u; ++c) p[c] = (float)color.rgb[c]*a+p[c]*(1.f-a);
            p[SVG_FIXED_WEIGHT] = a*(1.f-k)+p[SVG_FIXED_WEIGHT]*(1.f-a);
            p[SVG_FOREGROUND_WEIGHT] = a*k+p[SVG_FOREGROUND_WEIGHT]*(1.f-a);
            if (t->maximum) { size_t at = (size_t)(unsigned)row*t->width+(unsigned)x; t->maximum[at] = a+t->maximum[at]*(1.f-a); }
        }
    }
}
static bool outline(svg_walk *w,gty_svg_path_view path,gty_svg_matrix m,FT_Outline *out) {
    gty_svg_font *o = w->owner;
    if (!work(w,path.point_count)) return false;
    for (unsigned i = 0; i < path.point_count; ++i) {
        gty_svg_point p = path.points[i]; double x = m.xx*p.x+m.xy*p.y+m.dx,y = -(m.yx*p.x+m.yy*p.y+m.dy);
        if (!isfinite(x) || !isfinite(y) || x < -32767. || x > 32767. || y < -32767. || y > 32767.) { w->status = GTY_CAPACITY_EXCEEDED; return false; }
        o->raster_points[i] = (FT_Vector){(FT_Pos)llround(x*64.),(FT_Pos)llround(y*64.)}; o->raster_tags[i] = (unsigned char)p.tag;
    }
    /* FreeType checks/rasterizes the contour array synchronously without
     * modifying it; its outline API predates const-qualified input spans. */
    *out = (FT_Outline){(unsigned short)path.contour_count,(unsigned short)path.point_count,o->raster_points,o->raster_tags,(unsigned short *)path.contours,0};
    if (FT_Outline_Check(out)) { w->status = GTY_INVALID_DATA; return false; }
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
static void mask_free(svg_walk *w,uint8_t *mask) { if (mask) { size_t bytes = (size_t)w->surface.width*w->surface.height; w->owner->temp_bytes -= bytes; gty_svg_storage_release(w->owner,mask,bytes); } }
static uint8_t *mask_allocate(svg_walk *w) {
    size_t bytes = (size_t)w->surface.width*w->surface.height;
    if (!work(w,bytes)) return NULL;
    if (bytes > GTY_SVG_TEMP_BYTES-w->owner->temp_bytes) { w->status = GTY_CAPACITY_EXCEEDED; return NULL; }
    uint8_t *pixels = gty_svg_storage(w->owner,bytes,&w->status); if (!pixels) return NULL;
    w->owner->temp_bytes += bytes;
    return pixels;
}
static uint8_t *clip_mask(svg_walk *w,unsigned clip,gty_svg_matrix parent,unsigned subject,bool own,gty_svg_style subject_style,unsigned depth,unsigned clips);
static bool clip_frame(svg_walk *w,unsigned clip,gty_svg_matrix *parent,unsigned subject,bool own,gty_svg_style style,bool *effect) {
    *effect = true;
    if (w->owner->nodes[clip].clip_object) {
        gty_svg_box box = {0}; w->status = gty_svg_geometry_bounds(w->owner,subject,own,*parent,style,&w->visits,&box); if (w->status != GTY_OK) return false;
        /* SVG defines no effect for object units on zero-extent geometry. */
        if (!box.present || box.right == box.left || box.bottom == box.top) { *effect = false; return true; }
        gty_svg_matrix map = {box.right-box.left,0,0,box.bottom-box.top,box.left,box.top};
        w->status = gty_svg_multiply(*parent,map,parent); if (w->status != GTY_OK) return false;
    }
    return true;
}
static bool region_definition(svg_walk *w,gty_svg_region *region,unsigned clip,gty_svg_matrix parent,unsigned subject,bool own,gty_svg_style subject_style,unsigned depth,unsigned clips,unsigned *out);
static bool region_geometry(svg_walk *w,gty_svg_region *region,unsigned index,gty_svg_matrix parent,gty_svg_style inherited,unsigned depth,unsigned clips,unsigned *out) {
    if (depth >= GTY_SVG_DEPTH || w->visits == GTY_SVG_NODES) { w->status = GTY_CAPACITY_EXCEEDED; return false; }
    ++w->visits; if (!work(w,1u)) return false;
    const gty_svg_node *n = &w->owner->nodes[index]; gty_svg_matrix matrix;
    gty_svg_style style = gty_svg_merge_style(inherited,n->style);
    w->status = gty_svg_position(w->owner,n,style,parent,&matrix); if (w->status != GTY_OK) return false;
    w->status = gty_svg_vector_device(w->owner,n,style,matrix,&matrix); if (w->status != GTY_OK) return false;
    if (style.clip != UINT_MAX) { if (clips == GTY_SVG_CLIPS) { w->status = GTY_CAPACITY_EXCEEDED; return false; } ++clips; }
    unsigned result = GTY_REGION_FALSE;
    if (n->type == GTY_SVG_SHAPE) {
        gty_svg_primitive_storage storage; gty_svg_geometry geometry;
        w->status = gty_svg_geometry_get(w->owner,n,style,&storage,&geometry); if (w->status != GTY_OK) return false;
        FT_Outline shape; if (!outline(w,geometry.path,matrix,&shape)) return false;
        w->status = gty_svg_region_outline(region,&shape,style.clip_evenodd,&result); if (w->status != GTY_OK) return false;
    } else if (n->type == GTY_SVG_USE) { if (!region_geometry(w,region,n->reference,matrix,style,depth+1u,clips,&result)) return false; }
    else if (n->type == GTY_SVG_CLIP) {
        for (unsigned child = n->child; child != UINT_MAX; child = w->owner->nodes[child].next) if (w->owner->nodes[child].type != GTY_SVG_META) {
            unsigned term; if (!region_geometry(w,region,child,matrix,style,depth+1u,clips,&term)) return false;
            w->status = gty_svg_region_combine(region,GTY_REGION_OR,result,term,&result); if (w->status != GTY_OK) return false;
        }
    } else { w->status = GTY_INVALID_DATA; return false; }
    if (style.clip != UINT_MAX) {
        unsigned nested; if (!region_definition(w,region,style.clip,matrix,index,false,style,depth+1u,clips,&nested)) return false;
        w->status = gty_svg_region_combine(region,GTY_REGION_AND,result,nested,&result); if (w->status != GTY_OK) return false;
    }
    *out = result; return true;
}
static gty_svg_viewport clip_viewport(const svg_walk *w,unsigned clip) {
    return w->owner->nodes[clip].clip_object ? (gty_svg_viewport){.width = 1.,.height = 1.} : w->owner->viewport;
}
static bool region_definition(svg_walk *w,gty_svg_region *region,unsigned clip,gty_svg_matrix parent,unsigned subject,bool own,gty_svg_style subject_style,unsigned depth,unsigned clips,unsigned *out) {
    if (w->clip_active[clip]) { w->status = GTY_INVALID_DATA; return false; }
    bool effect; if (!clip_frame(w,clip,&parent,subject,own,subject_style,&effect)) return false;
    if (!effect) { *out = GTY_REGION_TRUE; return true; }
    gty_svg_style inherited = gty_svg_definition_style(w->owner,w->owner->nodes[clip].parent);
    gty_svg_viewport saved = w->owner->viewport; w->owner->viewport = clip_viewport(w,clip);
    w->clip_active[clip] = true; bool result = region_geometry(w,region,clip,parent,inherited,depth,clips,out); w->clip_active[clip] = false;
    w->owner->viewport = saved; return result;
}
static uint8_t *region_mask(svg_walk *w,unsigned clip,gty_svg_matrix parent,unsigned subject,bool own,gty_svg_style subject_style,unsigned depth,unsigned clips) {
    if (w->clip_active[clip]) { w->status = GTY_INVALID_DATA; return NULL; }
    bool effect; if (!clip_frame(w,clip,&parent,subject,own,subject_style,&effect) || !effect) return NULL;
    gty_svg_region *region = NULL; uint8_t *mask = NULL;
    w->status = gty_svg_region_create(w->owner,w->draw ? w->surface.left : 0,w->draw ? w->surface.top : 0,w->draw ? w->surface.width : 0u,w->draw ? w->surface.height : 0u,&region); if (w->status != GTY_OK) return NULL;
    gty_svg_style inherited = gty_svg_definition_style(w->owner,w->owner->nodes[clip].parent);
    gty_svg_viewport saved = w->owner->viewport; w->owner->viewport = clip_viewport(w,clip);
    w->clip_active[clip] = true; unsigned root; if (region_geometry(w,region,clip,parent,inherited,depth,clips,&root) && w->draw) w->status = gty_svg_region_raster(region,root,&mask); w->clip_active[clip] = false;
    w->owner->viewport = saved; gty_svg_region_destroy(region); return mask;
}
static uint8_t *clip_geometry(svg_walk *w,unsigned index,gty_svg_matrix parent,gty_svg_style inherited,unsigned depth,unsigned clips) {
    if (depth >= GTY_SVG_DEPTH || w->visits == GTY_SVG_NODES) { w->status = GTY_CAPACITY_EXCEEDED; return NULL; }
    ++w->visits; if (!work(w,1u)) return NULL;
    const gty_svg_node *n = &w->owner->nodes[index]; gty_svg_matrix m;
    gty_svg_style style = gty_svg_merge_style(inherited,n->style);
    w->status = gty_svg_position(w->owner,n,style,parent,&m); if (w->status != GTY_OK) return NULL;
    w->status = gty_svg_vector_device(w->owner,n,style,m,&m); if (w->status != GTY_OK) return NULL;
    if (style.clip != UINT_MAX) {
        if (clips == GTY_SVG_CLIPS) { w->status = GTY_CAPACITY_EXCEEDED; return NULL; }
        ++clips;
    }
    uint8_t *pixels = NULL;
    if (n->type == GTY_SVG_SHAPE) {
        gty_svg_primitive_storage storage; gty_svg_geometry geometry;
        w->status = gty_svg_geometry_get(w->owner,n,style,&storage,&geometry); if (w->status != GTY_OK) return NULL;
        FT_Outline shape; if (!outline(w,geometry.path,m,&shape)) return NULL;
        if (style.clip_evenodd) shape.flags |= FT_OUTLINE_EVEN_ODD_FILL;
        if (w->draw) {
            pixels = mask_allocate(w); if (!pixels) return NULL;
            if (shape.n_points != 0u) {
                svg_mask target = {pixels,&w->surface}; FT_Raster_Params params = {0};
                params.flags = FT_RASTER_FLAG_AA|FT_RASTER_FLAG_DIRECT|FT_RASTER_FLAG_CLIP; params.gray_spans = mask_spans; params.user = &target;
                params.clip_box = (FT_BBox){w->surface.left,w->surface.top-(int)w->surface.height,w->surface.left+(int)w->surface.width,w->surface.top};
                FT_Error error = FT_Outline_Render(w->owner->face->glyph->library,&shape,&params);
                if (error) w->status = error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA;
            }
        }
    } else if (n->type == GTY_SVG_USE) pixels = clip_geometry(w,n->reference,m,style,depth+1u,clips);
    else if (n->clip_child != UINT_MAX) pixels = clip_geometry(w,n->clip_child,m,style,depth+1u,clips);
    else if (w->draw) pixels = mask_allocate(w);
    if (w->status == GTY_OK && style.clip != UINT_MAX) {
        uint8_t *nested = clip_mask(w,style.clip,m,index,false,style,depth+1u,clips);
        if (w->status == GTY_OK && w->draw && nested) {
            size_t bytes = (size_t)w->surface.width*w->surface.height;
            if (work(w,bytes)) for (size_t i = 0; i < bytes; ++i) pixels[i] = (uint8_t)(((unsigned)pixels[i]*nested[i]+127u)/255u);
        }
        mask_free(w,nested);
    }
    if (w->status != GTY_OK) { mask_free(w,pixels); return NULL; }
    return pixels;
}
static uint8_t *clip_mask(svg_walk *w,unsigned clip,gty_svg_matrix parent,unsigned subject,bool own,gty_svg_style subject_style,unsigned depth,unsigned clips) {
    const gty_svg_node *n = &w->owner->nodes[clip];
    if (n->clip_children > 1u) return region_mask(w,clip,parent,subject,own,subject_style,depth,clips);
    /* Explicit edges are checked in the document graph. Instance inheritance
     * can add an edge, so retain the active definition path through this call. */
    if (w->clip_active[clip]) { w->status = GTY_INVALID_DATA; return NULL; }
    bool effect; if (!clip_frame(w,clip,&parent,subject,own,subject_style,&effect) || !effect) return NULL;
    gty_svg_style inherited = gty_svg_definition_style(w->owner,n->parent);
    gty_svg_viewport saved = w->owner->viewport; w->owner->viewport = clip_viewport(w,clip);
    w->clip_active[clip] = true;
    uint8_t *pixels = clip_geometry(w,clip,parent,inherited,depth,clips);
    w->clip_active[clip] = false; w->owner->viewport = saved; return pixels;
}
static void paint_shape(svg_walk *w,unsigned index,const gty_svg_geometry *geometry,gty_svg_matrix matrix,gty_svg_style style,bool stroke) {
    svg_paint_source source = paint_source(w,index,matrix,style,stroke ? style.stroke : style.fill); gty_svg_paint paint = source.paint;
    if (stroke ? paint.kind == GTY_SVG_NONE || gty_svg_stroke_zero(style) : w->draw && (paint.kind == GTY_SVG_NONE || geometry->fill_empty)) return;
    FT_Outline shape;
    if (stroke) { w->status = gty_svg_stroke_outline(w->owner,index,style,matrix,&shape); if (w->status != GTY_OK) return; }
    else { if (!outline(w,geometry->path,matrix,&shape)) return; if (style.evenodd) shape.flags |= FT_OUTLINE_EVEN_ODD_FILL; }
    if (paint.kind == GTY_SVG_NONE || (!stroke && geometry->fill_empty)) return;
    if (!shape.n_points) return;
    FT_BBox bounds; FT_Outline_Get_CBox(&shape,&bounds);
    svg_spans target = {0}; target.surface = &w->surface; target.walk = w; target.opacity = (float)(stroke ? style.stroke_opacity : style.fill_opacity);
    gty_svg_viewport saved_viewport = w->owner->viewport; w->owner->viewport = source.viewport;
    w->status = gty_svg_prepare_brush(w->owner,source.index,paint,source.matrix,source.style,&bounds,&w->visits,&target.brush);
    w->owner->viewport = saved_viewport; if (w->status != GTY_OK) return;
    unsigned mode = target.brush.kind == GTY_SVG_NONE ? 0u : target.brush.kind == GTY_SVG_MIXED ? 3u : target.brush.kind == GTY_SVG_CURRENT ? 2u : 1u;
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
    if (paint.kind == GTY_SVG_GRADIENT && !work(w,pixels*(target.brush.radial ? GTY_SVG_RADIAL_WORK : GTY_SVG_LINEAR_WORK))) return;
    if (!mode) return;
    FT_Raster_Params params = {0}; params.flags = FT_RASTER_FLAG_AA|FT_RASTER_FLAG_DIRECT|FT_RASTER_FLAG_CLIP;
    params.gray_spans = spans; params.user = &target;
    params.clip_box = (FT_BBox){w->surface.left,w->surface.top-(int)w->surface.height,w->surface.left+(int)w->surface.width,w->surface.top};
    FT_Error error = FT_Outline_Render(w->owner->face->glyph->library,&shape,&params);
    if (error) w->status = error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA;
}
static void paint_image(svg_walk *w,const gty_svg_node *n,gty_svg_matrix matrix,gty_svg_style style) {
    svg_spans target = {0}; double quad[8]; bool empty;
    w->status = gty_svg_image_prepare(w->owner,n,matrix,style,&target.brush,quad,&empty); if (w->status != GTY_OK || empty) return;
    if (!work(w,4u*64u)) return;
    FT_Vector points[4]; unsigned char tags[4] = {FT_CURVE_TAG_ON,FT_CURVE_TAG_ON,FT_CURVE_TAG_ON,FT_CURVE_TAG_ON}; unsigned short contour = 3u;
    for (unsigned i = 0; i < 4u; ++i) {
        double x = quad[i*2u],y = -quad[i*2u+1u];
        if (!isfinite(x) || !isfinite(y) || fabs(x) > 32767. || fabs(y) > 32767.) { w->status = GTY_CAPACITY_EXCEEDED; return; }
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
    FT_Error error = FT_Outline_Render(w->owner->face->glyph->library,&shape,&params); if (error) w->status = error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA;
}
static void walk(svg_walk *w,unsigned index,gty_svg_matrix parent,gty_svg_style inherited,unsigned depth,unsigned clips,bool instance,const gty_svg_node *use);
static gty_status marker_angle(gty_svg_direction direction,gty_svg_matrix matrix,bool host,double *out) {
    double x = direction.x,y = direction.y;
    if (host) { x = fma(matrix.xx,direction.x,matrix.xy*direction.y); y = fma(matrix.yx,direction.x,matrix.yy*direction.y); }
    if (!isfinite(x) || !isfinite(y) || (x == 0. && y == 0.)) return GTY_CAPACITY_EXCEEDED;
    *out = atan2(y,x); return GTY_OK;
}
static uint8_t *viewport_coverage(svg_walk *w,gty_svg_matrix m,double width,double height) {
    if (!work(w,4u*64u)) return NULL;
    FT_Vector points[4]; unsigned char tags[4] = {FT_CURVE_TAG_ON,FT_CURVE_TAG_ON,FT_CURVE_TAG_ON,FT_CURVE_TAG_ON}; unsigned short contour = 3u;
    for (unsigned i = 0; i < 4u; ++i) {
        double x = i == 1u || i == 2u ? width : 0.,y = i >= 2u ? height : 0.;
        double px = fma(m.xx,x,fma(m.xy,y,m.dx)),py = -fma(m.yx,x,fma(m.yy,y,m.dy));
        if (!isfinite(px) || !isfinite(py) || fabs(px) > 32767. || fabs(py) > 32767.) { w->status = GTY_CAPACITY_EXCEEDED; return NULL; }
        points[i] = (FT_Vector){(FT_Pos)llround(px*64.),(FT_Pos)llround(py*64.)};
    }
    uint8_t *pixels = mask_allocate(w); if (!pixels) return NULL;
    svg_mask mask = {pixels,&w->surface}; FT_Outline shape = {1,4,points,tags,&contour,0}; FT_Raster_Params params = {0};
    params.flags = FT_RASTER_FLAG_AA|FT_RASTER_FLAG_DIRECT|FT_RASTER_FLAG_CLIP; params.gray_spans = mask_spans; params.user = &mask;
    params.clip_box = (FT_BBox){w->surface.left,w->surface.top-(int)w->surface.height,w->surface.left+(int)w->surface.width,w->surface.top};
    FT_Error error = FT_Outline_Render(w->owner->face->glyph->library,&shape,&params);
    if (error) { w->status = error == FT_Err_Out_Of_Memory ? GTY_OUT_OF_MEMORY : GTY_INVALID_DATA; mask_free(w,pixels); return NULL; }
    return pixels;
}
static bool has_mask(gty_svg_style style) {
    for (unsigned i = 0; i < style.mask_count; ++i) if (style.mask_sources[i].kind != GTY_SVG_SOURCE_NONE) return true;
    return false;
}
static unsigned mask_mode(gty_svg_style s,unsigned index) { return s.mask_mode_count ? s.mask_modes[index%s.mask_mode_count] : GTY_SVG_MASK_MATCH; }
static unsigned mask_composite(gty_svg_style s,unsigned index) { return s.mask_composite_count ? s.mask_composites[index%s.mask_composite_count] : GTY_SVG_MASK_ADD; }
/* Success transfers the drawn definition surface; bounds-only calls transfer no
 * storage. Ignore is the existing SVG zero-object-extent no-effect case. */
static void mask_definition(svg_walk *w,unsigned mask,unsigned subject,bool own,gty_svg_matrix parent,gty_svg_style subject_style,unsigned depth,unsigned clips,svg_surface *out,bool *alpha,bool *ignored) {
    *ignored = false;
    if (w->mask_active[mask]) { w->status = GTY_INVALID_DATA; return; }
    gty_svg_mask_frame frame;
    w->status = gty_svg_mask_region(w->owner,mask,subject,own,parent,subject_style,&w->visits,&frame); if (w->status != GTY_OK) return; if (frame.ignored) { *ignored = true; return; }
    svg_walk mw = *w; mw.ink = false; mw.context = NULL; mw.mask_active[mask] = true;
    if (w->draw && !surface_isolate(&mw)) { w->status = mw.status; return; }
    gty_svg_font *o = w->owner; gty_svg_viewport saved_viewport = o->viewport; unsigned saved_mode = o->paint_mode;
    gty_svg_style inherited = gty_svg_definition_style(o,o->nodes[mask].parent),computed = gty_svg_merge_style(inherited,o->nodes[mask].style);
    o->viewport = frame.viewport;
    walk(&mw,mask,frame.content,inherited,depth+1u,clips,true,NULL);
    o->viewport = saved_viewport; o->paint_mode = saved_mode;
    uint8_t *region = NULL;
    if (mw.status == GTY_OK && w->draw) {
        region = viewport_coverage(&mw,frame.region,frame.width,frame.height);
        if (mw.status == GTY_OK) mw.status = gty_svg_surface_finish(o,w->program,&mw.surface,region,NULL,1.f);
    }
    mask_free(&mw,region);
    if (w->draw) { if (mw.status == GTY_OK) *out = mw.surface; else gty_svg_surface_dispose(o,&mw.surface); }
    *alpha = computed.mask_alpha;
    w->visits = mw.visits; w->status = mw.status;
}
static const gty_svg_layout_value *layout_value(gty_svg_style style,unsigned kind,unsigned index) {
    gty_svg_layout_list list = style.mask_layout[kind]; return list.count ? list.values+index%list.count : NULL;
}
static void mask_image(svg_walk *w,const gty_svg_mask_source *source,unsigned index,unsigned subject,bool own,gty_svg_matrix parent,gty_svg_style style,unsigned mode,svg_surface *out) {
    gty_svg_tile_style tile = {.repeat = {GTY_SVG_TILE_REPEAT,GTY_SVG_TILE_REPEAT}}; unsigned origin_kind = GTY_SVG_BOX_BORDER,clip_kind = GTY_SVG_BOX_BORDER;
    const gty_svg_layout_value *value = layout_value(style,GTY_SVG_LAYOUT_POSITION,index); if (value) { tile.position[0] = value->position[0]; tile.position[1] = value->position[1]; }
    value = layout_value(style,GTY_SVG_LAYOUT_SIZE,index); if (value) { tile.size[0] = value->size.axis[0]; tile.size[1] = value->size.axis[1]; tile.sizing = value->size.sizing; }
    value = layout_value(style,GTY_SVG_LAYOUT_REPEAT,index); if (value) { tile.repeat[0] = value->repeat[0]; tile.repeat[1] = value->repeat[1]; }
    value = layout_value(style,GTY_SVG_LAYOUT_ORIGIN,index); if (value) origin_kind = value->box;
    value = layout_value(style,GTY_SVG_LAYOUT_CLIP,index); if (value) clip_kind = value->box;
    gty_svg_box origin,clip; gty_svg_font *o = w->owner;
    w->status = gty_svg_mask_box(o,origin_kind,false,subject,own,parent,style,&w->visits,&origin); if (w->status != GTY_OK) return;
    w->status = gty_svg_mask_box(o,clip_kind,true,subject,own,parent,style,&w->visits,&clip); if (w->status != GTY_OK) return;
    gty_svg_tile_rect area = {origin.left,origin.top,origin.right-origin.left,origin.bottom-origin.top},painting = {clip.left,clip.top,clip.right-clip.left,clip.bottom-clip.top}; gty_svg_tiles tiles;
    if (source->kind == GTY_SVG_SOURCE_LINEAR) {
        w->status = gty_svg_tiles_layout_gradient(o,&tile,area,&tiles); if (w->status != GTY_OK) return;
        if (tiles.empty) { if (w->draw) { *out = w->surface; out->maximum = NULL; out->expression = UINT_MAX; out->pixels = surface_new(w); } return; }
        gty_svg_linear_stop stops[GTY_SVG_STOPS]; gty_svg_linear gradient;
        w->status = gty_svg_css_linear_prepare(o,source->reference,tiles.axis[0].extent,tiles.axis[1].extent,style.color,stops,&gradient); if (w->status != GTY_OK || !w->draw) return;
        float *pixels = NULL; w->status = gty_svg_tiles_linear_raster(o,&tiles,&gradient,parent,clip_kind == GTY_SVG_BOX_NONE ? NULL : &painting,w->surface.left,-w->surface.top,w->surface.width,w->surface.height,&pixels);
        if (w->status == GTY_OK) { *out = w->surface; out->maximum = NULL; out->expression = UINT_MAX; out->pixels = pixels; } return;
    }
    w->status = gty_svg_tiles_layout(o,&tile,source->width,source->height,area,&tiles); if (w->status != GTY_OK || !w->draw) return;
    gty_svg_tile_image image = {vstr_from_buf((const char *)source->pixels,(size_t)source->width*source->height*4u),source->width,source->height,style.image_nearest}; float *coverage = NULL;
    w->status = gty_svg_tiles_raster(o,&tiles,&image,parent,clip_kind == GTY_SVG_BOX_NONE ? NULL : &painting,w->surface.left,-w->surface.top,w->surface.width,w->surface.height,mode != GTY_SVG_MASK_LUMINANCE,&coverage); if (w->status != GTY_OK) return;
    size_t pixels = (size_t)w->surface.width*w->surface.height;
    if (work(w,(uint64_t)pixels*4u)) {
        *out = w->surface; out->maximum = NULL; out->expression = UINT_MAX; out->pixels = surface_new(w);
        if (w->status == GTY_OK) for (size_t i = 0; i < pixels; ++i) { float *p = out->pixels+i*SVG_CHANNELS; p[0] = p[1] = p[2] = p[SVG_FIXED_WEIGHT] = coverage[i]; }
    }
    gty_svg_storage_release(o,coverage,pixels*sizeof(float)); o->temp_bytes -= pixels*sizeof(float);
}
static void apply_masks(svg_walk *w,unsigned subject,bool own,gty_svg_matrix parent,gty_svg_style style,unsigned depth,unsigned clips) {
    if (!has_mask(style)) return;
    svg_surface combined = {0}; bool present = false;
    for (unsigned j = style.mask_count; j > 0u && w->status == GTY_OK;) {
        unsigned i = --j,mask = style.mask_sources[i].reference,mode = mask_mode(style,i); svg_surface current = {0}; bool alpha = false,ignored = false;
        if (style.mask_sources[i].kind == GTY_SVG_SOURCE_RASTER || style.mask_sources[i].kind == GTY_SVG_SOURCE_LINEAR) { mask_image(w,style.mask_sources+i,i,subject,own,parent,style,mode,&current); alpha = true; }
        else if (style.mask_sources[i].kind == GTY_SVG_SOURCE_LOCAL) mask_definition(w,mask,subject,own,parent,style,depth,clips,&current,&alpha,&ignored);
        else if (w->draw) { current = w->surface; current.maximum = NULL; current.expression = UINT_MAX; current.pixels = surface_new(w); }
        if (ignored) continue;
        if (w->draw && w->status == GTY_OK) {
            if (mode != GTY_SVG_MASK_MATCH) alpha = mode == GTY_SVG_MASK_ALPHA;
            if (style.mask_count == 1u) w->status = gty_svg_surface_mask(w->owner,w->program,&w->surface,&current,alpha);
            else {
                w->status = gty_svg_surface_coverage(w->owner,w->program,&current,alpha);
                if (w->status == GTY_OK) {
                    if (!present) { combined = current; current = (svg_surface){0}; present = true; }
                    else w->status = gty_svg_surface_mask_composite(w->owner,w->program,&current,&combined,mask_composite(style,i));
                }
            }
        }
        if (w->draw) gty_svg_surface_dispose(w->owner,&current);
    }
    if (w->draw && w->status == GTY_OK && present) w->status = gty_svg_surface_mask(w->owner,w->program,&w->surface,&combined,true);
    gty_svg_surface_dispose(w->owner,&combined);
}
static void marker_instance(svg_walk *w,unsigned marker,unsigned subject_index,gty_svg_matrix subject,gty_svg_style style,const gty_svg_vertex *vertex,unsigned role,unsigned depth,unsigned clips) {
    gty_svg_font *o = w->owner; const gty_svg_node *n = &o->nodes[marker]; const gty_svg_marker *definition = &n->marker;
    if (w->marker_active[marker]) { w->status = GTY_INVALID_DATA; return; }
    gty_svg_marker_frame layout; w->status = gty_svg_marker_layout(o,definition,style,&layout); if (w->status != GTY_OK || layout.empty) return;
    gty_svg_viewport viewport = layout.viewport,saved_viewport = o->viewport;
    double units = layout.units;
    bool host = gty_svg_vector_stroke(style) && definition->stroke_units;
    gty_svg_matrix frame = subject,direction = subject;
    if (host) {
        double sx = (double)o->face->size->metrics.x_scale/(65536.*64.),sy = (double)o->face->size->metrics.y_scale/(65536.*64.);
        if (sx <= 0. || sy <= 0.) { w->status = GTY_CAPACITY_EXCEEDED; return; }
        direction = (gty_svg_matrix){subject.xx/sx,subject.xy/sx,subject.yx/sy,subject.yy/sy,0,0};
        frame = (gty_svg_matrix){sx,0,0,sy,fma(subject.xx,vertex->x,fma(subject.xy,vertex->y,subject.dx)),fma(subject.yx,vertex->x,fma(subject.yy,vertex->y,subject.dy))};
    }
    double angle = definition->angle;
    if (definition->orient) {
        double incoming,outgoing; w->status = marker_angle(vertex->incoming,direction,host,&incoming); if (w->status != GTY_OK) return;
        w->status = marker_angle(vertex->outgoing,direction,host,&outgoing); if (w->status != GTY_OK) return;
        angle = (vertex->flags&GTY_SVG_SUBPATH_START) && !(vertex->flags&GTY_SVG_VERTEX_CLOSED) ? outgoing : (vertex->flags&GTY_SVG_SUBPATH_END) && !(vertex->flags&GTY_SVG_VERTEX_CLOSED) ? incoming : incoming+.5*remainder(outgoing-incoming,2.*acos(-1.));
        if (definition->orient == 2u && role == GTY_SVG_MARK_START) angle += acos(-1.);
    } else if (host) {
        w->status = marker_angle((gty_svg_direction){cos(angle),sin(angle)},direction,true,&angle); if (w->status != GTY_OK) return;
    }
    double c = cos(angle)*units,s = sin(angle)*units;
    gty_svg_matrix placement = {c,-s,s,c,host ? 0. : vertex->x,host ? 0. : vertex->y},view = gty_svg_viewport_matrix(&viewport),base,content;
    double rx = layout.ref[0],ry = layout.ref[1];
    gty_svg_matrix reference = gty_svg_identity(); reference.dx = -fma(view.xx,rx,view.dx); reference.dy = -fma(view.yy,ry,view.dy);
    w->status = gty_svg_multiply(frame,placement,&base); if (w->status != GTY_OK) return;
    w->status = gty_svg_multiply(base,reference,&base); if (w->status != GTY_OK) return;
    w->status = gty_svg_multiply(base,view,&content); if (w->status != GTY_OK) return;
    double det; w->status = gty_svg_determinant(content,&det); if (w->status != GTY_OK) return;
    if (det == 0.) { w->status = GTY_CAPACITY_EXCEEDED; return; }
    gty_svg_style inherited = gty_svg_definition_style(o,n->parent),computed = gty_svg_merge_style(inherited,n->style);
    bool hidden = !computed.overflow_visible;
    if (hidden && clips == GTY_SVG_CLIPS) { w->status = GTY_CAPACITY_EXCEEDED; return; }
    svg_surface saved = w->surface; bool isolated = w->draw && hidden;
    if (isolated && !surface_isolate(w)) return;
    svg_context context = context_source(w,subject_index,subject,style); const svg_context *saved_context = w->context;
    w->context = &context; o->viewport = viewport; w->marker_active[marker] = true;
    walk(w,marker,content,inherited,depth+1u,clips+(hidden ? 1u : 0u),true,NULL);
    w->marker_active[marker] = false; o->viewport = saved_viewport; w->context = saved_context;
    if (isolated) {
        svg_surface child = w->surface; w->surface = saved; uint8_t *mask = NULL;
        if (w->status == GTY_OK) mask = viewport_coverage(w,base,viewport.width,viewport.height);
        if (w->status == GTY_OK) w->status = gty_svg_surface_merge(o,w->program,&w->surface,&child,mask,NULL,1.f);
        mask_free(w,mask); gty_svg_surface_dispose(o,&child);
    }
}
static void paint_markers(svg_walk *w,unsigned index,const gty_svg_geometry *geometry,gty_svg_matrix matrix,gty_svg_style style,unsigned depth,unsigned clips) {
    if (geometry->paint_empty || !geometry->vertex_count || (style.markers[0] == UINT_MAX && style.markers[1] == UINT_MAX && style.markers[2] == UINT_MAX)) return;
    double det; w->status = gty_svg_determinant(matrix,&det); if (w->status != GTY_OK || det == 0.) return;
    for (unsigned phase = 0; phase < 3u && w->status == GTY_OK; ++phase) if (style.markers[phase] != UINT_MAX) {
        for (unsigned i = 0; i < geometry->vertex_count && w->status == GTY_OK; ++i) {
            if (!work(w,64u)) return;
            const gty_svg_vertex *vertex = &geometry->vertices[i]; unsigned role = 1u<<phase;
            if (vertex->roles&role) marker_instance(w,style.markers[phase],index,matrix,style,vertex,role,depth,clips);
        }
    }
}
static void ordered_shape(svg_walk *w,unsigned index,gty_svg_matrix matrix,gty_svg_style style,unsigned depth,unsigned clips) {
    gty_svg_primitive_storage storage; gty_svg_geometry geometry;
    w->status = gty_svg_geometry_get(w->owner,&w->owner->nodes[index],style,&storage,&geometry); if (w->status != GTY_OK) return;
    for (unsigned stage = 0; stage < 3u && w->status == GTY_OK; ++stage) {
        unsigned operation = (style.paint_order>>(stage*2u))&3u;
        if (operation == GTY_SVG_OP_MARKERS) paint_markers(w,index,&geometry,matrix,style,depth,clips);
        else paint_shape(w,index,&geometry,matrix,style,operation == GTY_SVG_OP_STROKE);
    }
}
static void use_instance(svg_walk *w,unsigned index,gty_svg_matrix matrix,gty_svg_style style,unsigned depth,unsigned clips) {
    svg_context context = context_source(w,index,matrix,style); const svg_context *saved = w->context;
    w->context = &context;
    const gty_svg_node *n = &w->owner->nodes[index]; walk(w,n->reference,matrix,style,depth+1u,clips,true,n);
    w->context = saved;
}
static void walk_content(svg_walk *w,unsigned index,gty_svg_matrix m,gty_svg_style style,unsigned depth,unsigned clips,const gty_svg_matrix *frame) {
    gty_svg_font *o = w->owner; const gty_svg_node *n = &o->nodes[index];
    if (frame) { if (clips == GTY_SVG_CLIPS) { w->status = GTY_CAPACITY_EXCEEDED; return; } ++clips; }
    if (style.clip != UINT_MAX) {
        if (clips == GTY_SVG_CLIPS) { w->status = GTY_CAPACITY_EXCEEDED; return; }
        ++clips;
        if (!w->draw) { (void)clip_mask(w,style.clip,m,index,false,style,0u,clips); if (w->status != GTY_OK) return; }
    }
    if (has_mask(style)) {
        if (clips == GTY_SVG_CLIPS) { w->status = GTY_CAPACITY_EXCEEDED; return; }
        ++clips;
        if (!w->draw) { apply_masks(w,index,false,m,style,depth,clips); if (w->status != GTY_OK) return; }
    }
    if (!w->draw) {
        if (n->type == GTY_SVG_SHAPE) ordered_shape(w,index,m,style,depth,clips);
        if (n->type == GTY_SVG_IMAGE) paint_image(w,n,m,style);
        for (unsigned child = n->child; child != UINT_MAX; child = o->nodes[child].next) walk(w,child,m,style,depth+1u,clips,false,NULL);
        if (n->type == GTY_SVG_USE) use_instance(w,index,m,style,depth,clips);
        return;
    }
    uint64_t pixels = (uint64_t)w->surface.width*w->surface.height;
    if (!work(w,pixels)) return;
    double opacity = n->type == GTY_SVG_MASK ? 1. : style.opacity;
    svg_surface saved = w->surface; bool isolated = opacity != 1. || style.clip != UINT_MAX || has_mask(style) || frame;
    if (isolated && !surface_isolate(w)) return;
    if (n->type == GTY_SVG_SHAPE) ordered_shape(w,index,m,style,depth,clips);
    if (n->type == GTY_SVG_IMAGE) paint_image(w,n,m,style);
    for (unsigned child = n->child; child != UINT_MAX; child = o->nodes[child].next) walk(w,child,m,style,depth+1u,clips,false,NULL);
    if (n->type == GTY_SVG_USE) use_instance(w,index,m,style,depth,clips);
    if (isolated) {
        if (w->status == GTY_OK && has_mask(style)) apply_masks(w,index,false,m,style,depth,clips);
        svg_surface child = w->surface; w->surface = saved;
        uint8_t *mask = NULL,*viewport_mask = NULL;
        if (w->status == GTY_OK && style.clip != UINT_MAX) mask = clip_mask(w,style.clip,m,index,false,style,0u,clips);
        if (w->status == GTY_OK && frame) viewport_mask = viewport_coverage(w,*frame,o->viewport.width,o->viewport.height);
        if (w->status == GTY_OK) w->status = gty_svg_surface_merge(o,w->program,&w->surface,&child,mask,viewport_mask,(float)opacity);
        mask_free(w,mask); mask_free(w,viewport_mask);
        gty_svg_surface_dispose(o,&child);
    }
}
static void walk(svg_walk *w,unsigned index,gty_svg_matrix parent,gty_svg_style inherited,unsigned depth,unsigned clips,bool instance,const gty_svg_node *use) {
    if (w->status != GTY_OK) return;
    if (depth >= GTY_SVG_DEPTH || w->visits == GTY_SVG_NODES) { w->status = GTY_CAPACITY_EXCEEDED; return; }
    ++w->visits; gty_svg_font *o = w->owner; const gty_svg_node *n = &o->nodes[index];
    if (n->type == GTY_SVG_DEFS || n->type == GTY_SVG_META || n->type == GTY_SVG_CLIP || n->type == GTY_SVG_LINEAR || n->type == GTY_SVG_RADIAL || n->type == GTY_SVG_STOP || ((n->type == GTY_SVG_MARKER || n->type == GTY_SVG_SYMBOL || n->type == GTY_SVG_MASK) && !instance)) return;
    if (!w->draw && !work(w,1u)) return;
    gty_svg_style style = gty_svg_merge_style(inherited,n->style); gty_svg_matrix m = parent,frame;
    if (n->type != GTY_SVG_ROOT) w->status = gty_svg_position(o,n,style,parent,&m);
    if (w->status != GTY_OK) return;
    gty_svg_viewport saved = o->viewport; bool viewport = n->type == GTY_SVG_VIEWPORT || n->type == GTY_SVG_SYMBOL;
    if (viewport) {
        gty_svg_viewport v; bool empty; w->status = gty_svg_frame_view(o,n,style,use,use ? &inherited : NULL,&v,&empty); if (w->status != GTY_OK || empty) return;
        frame = m; w->status = gty_svg_multiply(m,gty_svg_viewport_matrix(&v),&m); if (w->status != GTY_OK) return;
        o->viewport = v;
    }
    if (n->type != GTY_SVG_ROOT) w->status = gty_svg_vector_device(o,n,style,m,&m);
    if (w->status == GTY_OK && viewport && gty_svg_vector_coordinates(n,style)) {
        gty_svg_matrix inverse; gty_status frame_status = gty_svg_take_work(o,16u);
        if (frame_status != GTY_OK) { w->status = frame_status; o->viewport = saved; return; }
        frame_status = gty_svg_inverse(gty_svg_viewport_matrix(&o->viewport),&inverse);
        if (frame_status != GTY_OK) { w->status = frame_status; o->viewport = saved; return; }
        w->status = gty_svg_multiply(m,inverse,&frame);
    }
    if (w->status == GTY_OK) walk_content(w,index,m,style,depth,clips,viewport && !style.overflow_visible ? &frame : NULL);
    o->viewport = saved;
}
gty_status gty_svg_render_document(gty_svg_font *o,unsigned selected,uint32_t max_width,uint32_t max_height,gty_svg_raster *out) {
    o->glyph_work = GTY_SVG_GLYPH_WORK; o->paint_mode = 0;
    gty_svg_matrix view = gty_svg_view_matrix(o);
    double sx = (double)o->face->size->metrics.x_scale/(65536.*64.),sy = (double)o->face->size->metrics.y_scale/(65536.*64.);
    /* Root transform is outside the viewport/viewBox transformation (SVG2 8.6). */
    gty_svg_matrix scale = {sx,0,0,sy,0,0},base,root_matrix;
    gty_status status = gty_svg_multiply(o->nodes[0].matrix,view,&root_matrix); if (status != GTY_OK) return status;
    status = gty_svg_multiply(scale,root_matrix,&base); if (status != GTY_OK) return status;
    gty_svg_style initial = gty_svg_initial_style();
    gty_svg_style root = gty_svg_merge_style(initial,o->nodes[0].style),inherited = initial;
    status = gty_svg_vector_device(o,&o->nodes[0],root,base,&base); if (status != GTY_OK) return status;
    if (selected != 0u) inherited = root;
    svg_program program = {0}; svg_walk w = {0}; w.owner = o; w.program = &program; w.status = GTY_OK;
    bool root_clip = selected != 0u && root.clip != UINT_MAX;
    bool root_mask = selected != 0u && has_mask(root);
    unsigned root_effects = (root_clip ? 1u : 0u)+(root_mask ? 1u : 0u);
    if (root_clip) { (void)clip_mask(&w,root.clip,base,selected,true,root,0u,root_effects); if (w.status != GTY_OK) return w.status; }
    if (root_mask) { apply_masks(&w,selected,true,base,root,0u,root_effects); if (w.status != GTY_OK) return w.status; }
    walk(&w,selected,base,inherited,0u,root_effects,true,NULL);
    if (w.status != GTY_OK || !w.ink) return w.status;
    int left = (int)floor((double)w.box.xMin/64.),right = (int)ceil((double)w.box.xMax/64.),bottom = (int)floor((double)w.box.yMin/64.),top = (int)ceil((double)w.box.yMax/64.);
    unsigned width = (unsigned)(right-left),height = (unsigned)(top-bottom);
    if (width > max_width || height > max_height || ((o->paint_mode&2u) && height > max_height/2u)) return GTY_CAPACITY_EXCEEDED;
    if (!width || !height) return GTY_OK;
    program.width = width; program.height = height;
    w.surface = (svg_surface){.left = left,.top = top,.width = width,.height = height,.expression = UINT_MAX}; w.surface.pixels = surface_new(&w); if (!w.surface.pixels) return w.status;
    w.draw = true; w.visits = 0u; walk(&w,selected,base,inherited,0u,root_effects,true,NULL);
    uint8_t *mask = NULL;
    if (w.status == GTY_OK && root_mask) apply_masks(&w,selected,true,base,root,0u,root_effects);
    if (w.status == GTY_OK && root_clip) mask = clip_mask(&w,root.clip,base,selected,true,root,0u,root_effects);
    if (w.status == GTY_OK && selected != 0u) w.status = gty_svg_surface_finish(o,&program,&w.surface,mask,NULL,(float)root.opacity);
    mask_free(&w,mask);
    if (w.status == GTY_OK && w.surface.expression != UINT_MAX) w.status = gty_svg_surface_flush(o,&program,&w.surface);
    unsigned minx = width,miny = height,maxx = 0,maxy = 0;
    if (w.status == GTY_OK) for (unsigned y = 0; y < height; ++y) for (unsigned x = 0; x < width; ++x)
        if (gty_svg_surface_alpha(&w.surface,(size_t)y*width+x) >= .5f/255.f) { if (x < minx) minx = x; if (y < miny) miny = y; if (x+1u > maxx) maxx = x+1u; if (y+1u > maxy) maxy = y+1u; }
    gty_svg_raster result = {0};
    if (w.status == GTY_OK && maxx > minx && maxy > miny) {
        result.width = maxx-minx; result.height = maxy-miny; result.left = (int16_t)(left+(int)minx); result.top = (int16_t)(top-(int)miny); result.foreground = o->paint_mode == 2u;
        result.mixed = o->paint_mode == 3u;
        if (w.surface.expression != UINT_MAX) {
            result.foreground = result.mixed = false;
            w.status = gty_svg_program_raster(o,&program,&w.surface,minx,miny,result.width,result.height,max_height,&result);
        } else {
            size_t plane_bytes = (size_t)result.width*result.height*4u,bytes = plane_bytes*(result.mixed ? 2u : 1u);
            if (bytes > GTY_SVG_TEMP_BYTES-o->temp_bytes) w.status = GTY_CAPACITY_EXCEEDED;
            else result.pixels = gty_svg_storage(o,bytes,&w.status);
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
    gty_svg_surface_dispose(o,&w.surface); gty_svg_program_dispose(o,&program);
    if (w.status == GTY_OK) *out = result; else gty_svg_raster_destroy(&result);
    return w.status;
}
