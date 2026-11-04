#include "svg_surface.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>

static size_t area(const svg_surface *s) { return (size_t)s->width*s->height; }
static float alpha_at(const float *p) { return p[SVG_FIXED_WEIGHT]+p[SVG_FOREGROUND_WEIGHT]; }
static uint8_t byte(float x) { return (uint8_t)floorf(fminf(1.f,fmaxf(0.f,x))*255.f+.5f); }
static void *allocate(gty_svg_font *o,size_t bytes,gty_status *status) {
    if (bytes > GTY_SVG_TEMP_BYTES-o->temp_bytes) { *status = GTY_CAPACITY_EXCEEDED; return NULL; }
    void *p = gty_svg_storage(o,bytes,status); if (!p) return NULL;
    o->temp_bytes += bytes; return p;
}
void gty_svg_surface_dispose(gty_svg_font *o,svg_surface *s) {
    if (s->pixels) { size_t bytes = area(s)*SVG_CHANNELS*sizeof(float); o->temp_bytes -= bytes; gty_svg_storage_release(o,s->pixels,bytes); }
    if (s->maximum) { size_t bytes = area(s)*sizeof(float); o->temp_bytes -= bytes; gty_svg_storage_release(o,s->maximum,bytes); }
    s->pixels = s->maximum = NULL; s->expression = UINT_MAX;
}
void gty_svg_program_dispose(gty_svg_font *o,svg_program *p) {
    for (unsigned i = 0; i < p->plane_count; ++i) { size_t bytes = (size_t)p->width*p->height*4u; o->temp_bytes -= bytes; gty_svg_storage_release(o,p->planes[i],bytes); }
    p->plane_count = p->count = 0u;
}
static gty_status envelope(gty_svg_font *o,svg_surface *s) {
    if (s->maximum) return GTY_OK;
    gty_status status = GTY_OK; float *p = allocate(o,area(s)*sizeof(*p),&status); if (!p) return status;
    for (size_t i = 0; i < area(s); ++i) p[i] = fminf(1.f,ceilf(alpha_at(s->pixels+i*SVG_CHANNELS)*255.f)/255.f);
    s->maximum = p; return GTY_OK;
}
static gty_status operation(svg_program *p,gty_paint_instruction op,unsigned *out) {
    if (p->count == GTY_PAINT_MAX_OPS) return GTY_CAPACITY_EXCEEDED;
    *out = p->count; p->ops[p->count++] = op; return GTY_OK;
}
static gty_status plane(gty_svg_font *o,svg_program *p,unsigned *index) {
    if (p->plane_count == GTY_PAINT_MAX_PLANES) return GTY_CAPACITY_EXCEEDED;
    gty_status status = GTY_OK; uint8_t *bytes = allocate(o,(size_t)p->width*p->height*4u,&status); if (!bytes) return status;
    *index = p->plane_count; p->planes[p->plane_count++] = bytes; return GTY_OK;
}
gty_status gty_svg_surface_flush(gty_svg_font *o,svg_program *p,svg_surface *s) {
    bool ink = false,foreground = false;
    for (size_t i = 0; i < area(s); ++i) { const float *v = s->pixels+i*SVG_CHANNELS; ink |= alpha_at(v) > 0.f; foreground |= v[SVG_FOREGROUND_WEIGHT] > 0.f; }
    if (!ink) return GTY_OK;
    gty_status status = gty_svg_take_work(o,area(s)*16u); if (status != GTY_OK) return status;
    status = envelope(o,s); if (status != GTY_OK) return status;
    unsigned fixed,weight = UINT_MAX; status = plane(o,p,&fixed); if (status != GTY_OK) return status;
    if (foreground) { status = plane(o,p,&weight); if (status != GTY_OK) return status; }
    for (size_t i = 0; i < area(s); ++i) {
        const float *v = s->pixels+i*SVG_CHANNELS; float a = alpha_at(v),af = v[SVG_FIXED_WEIGHT]; uint8_t *q = p->planes[fixed]+i*4u;
        for (unsigned c = 0; c < 3u; ++c) q[c] = byte(foreground ? af > 0.f ? fminf(1.f,v[c]/af)*a : 0.f : v[c]);
        q[3] = byte(a);
        if (foreground) { uint8_t k = byte(a > 0.f ? v[SVG_FOREGROUND_WEIGHT]/a : 0.f); for (unsigned c = 0; c < 4u; ++c) p->planes[weight][i*4u+c] = k; }
        /* Each encoded leaf can round alpha up. Keep cropping conservative. */
        if (a > 0.f) s->maximum[i] = fminf(1.f,s->maximum[i]+1.f/255.f);
    }
    unsigned value; status = operation(p,(gty_paint_instruction){GTY_PAINT_SRGB_SAMPLE,fixed,weight,0u},&value); if (status != GTY_OK) return status;
    if (s->expression != UINT_MAX) { status = operation(p,(gty_paint_instruction){GTY_PAINT_SVG_OVER,value,s->expression,0u},&value); if (status != GTY_OK) return status; }
    s->expression = value; memset(s->pixels,0,area(s)*SVG_CHANNELS*sizeof(float)); return GTY_OK;
}
gty_status gty_svg_surface_filter(gty_svg_font *o,svg_program *p,svg_surface *s,const float *factor) {
    gty_status status = gty_svg_take_work(o,area(s)); if (status != GTY_OK) return status;
    if (s->expression == UINT_MAX) {
        for (size_t i = 0; i < area(s); ++i) for (unsigned c = 0; c < SVG_CHANNELS; ++c) s->pixels[i*SVG_CHANNELS+c] *= factor[i];
        return GTY_OK;
    }
    status = gty_svg_surface_flush(o,p,s); if (status != GTY_OK) return status;
    unsigned mask; status = plane(o,p,&mask); if (status != GTY_OK) return status;
    for (size_t i = 0; i < area(s); ++i) { uint8_t q = byte(factor[i]); for (unsigned c = 0; c < 4u; ++c) p->planes[mask][i*4u+c] = q; s->maximum[i] *= q/255.f; }
    return operation(p,(gty_paint_instruction){GTY_PAINT_CLIP,s->expression,mask,0u},&s->expression);
}
gty_status gty_svg_surface_finish(gty_svg_font *o,svg_program *p,svg_surface *s,const uint8_t *clip,const uint8_t *viewport,float opacity) {
    if (opacity == 1.f && !clip && !viewport) return GTY_OK;
    gty_status status = gty_svg_take_work(o,area(s)); if (status != GTY_OK) return status;
    if (s->expression == UINT_MAX) {
        for (size_t i = 0; i < area(s); ++i) {
            float factor = opacity*(clip ? clip[i]/255.f : 1.f)*(viewport ? viewport[i]/255.f : 1.f);
            for (unsigned c = 0; c < SVG_CHANNELS; ++c) s->pixels[i*SVG_CHANNELS+c] *= factor;
        }
        return GTY_OK;
    }
    float *factor = allocate(o,area(s)*sizeof(float),&status); if (!factor) return status;
    for (size_t i = 0; i < area(s); ++i) factor[i] = opacity*(clip ? clip[i]/255.f : 1.f)*(viewport ? viewport[i]/255.f : 1.f);
    status = gty_svg_surface_filter(o,p,s,factor); o->temp_bytes -= area(s)*sizeof(float); gty_svg_storage_release(o,factor,area(s)*sizeof(float)); return status;
}
gty_status gty_svg_surface_merge(gty_svg_font *o,svg_program *p,svg_surface *parent,svg_surface *child,const uint8_t *clip,const uint8_t *viewport,float opacity) {
    gty_status status = gty_svg_take_work(o,area(parent)); if (status != GTY_OK) return status;
    if (child->expression == UINT_MAX) {
        for (size_t i = 0; i < area(parent); ++i) {
            float factor = opacity*(clip ? clip[i]/255.f : 1.f)*(viewport ? viewport[i]/255.f : 1.f),a = alpha_at(child->pixels+i*SVG_CHANNELS)*factor;
            for (unsigned c = 0; c < SVG_CHANNELS; ++c) parent->pixels[i*SVG_CHANNELS+c] = child->pixels[i*SVG_CHANNELS+c]*factor+parent->pixels[i*SVG_CHANNELS+c]*(1.f-a);
            if (parent->maximum) parent->maximum[i] = a+parent->maximum[i]*(1.f-a);
        }
        return GTY_OK;
    }
    status = gty_svg_surface_finish(o,p,child,clip,viewport,opacity); if (status != GTY_OK) return status;
    status = gty_svg_surface_flush(o,p,child); if (status != GTY_OK) return status;
    status = gty_svg_surface_flush(o,p,parent); if (status != GTY_OK) return status;
    status = envelope(o,parent); if (status != GTY_OK) return status;
    unsigned value = child->expression;
    if (parent->expression != UINT_MAX) { status = operation(p,(gty_paint_instruction){GTY_PAINT_SVG_OVER,value,parent->expression,0u},&value); if (status != GTY_OK) return status; }
    for (size_t i = 0; i < area(parent); ++i) { float a = gty_svg_surface_alpha(child,i); parent->maximum[i] = a+parent->maximum[i]*(1.f-a); }
    parent->expression = value; return GTY_OK;
}
gty_status gty_svg_surface_mask(gty_svg_font *o,svg_program *p,svg_surface *content,svg_surface *mask,bool alpha) {
    bool dynamic = mask->expression != UINT_MAX;
    if (!alpha) for (size_t i = 0; i < area(mask); ++i) dynamic |= mask->pixels[i*SVG_CHANNELS+SVG_FOREGROUND_WEIGHT] > 0.f;
    gty_status status = gty_svg_take_work(o,area(mask)*16u); if (status != GTY_OK) return status;
    if (!dynamic) {
        float *factor = allocate(o,area(mask)*sizeof(float),&status); if (!factor) return status;
        for (size_t i = 0; i < area(mask); ++i) { const float *v = mask->pixels+i*SVG_CHANNELS; factor[i] = alpha ? alpha_at(v) : (float)(.2125*(double)v[0]+.7154*(double)v[1]+.0721*(double)v[2]); }
        status = gty_svg_surface_filter(o,p,content,factor); o->temp_bytes -= area(mask)*sizeof(float); gty_svg_storage_release(o,factor,area(mask)*sizeof(float)); return status;
    }
    status = gty_svg_surface_flush(o,p,content); if (status != GTY_OK) return status;
    status = gty_svg_surface_flush(o,p,mask); if (status != GTY_OK) return status;
    if (content->expression == UINT_MAX) return GTY_OK;
    if (mask->expression == UINT_MAX) return GTY_INVALID_STATE;
    status = operation(p,(gty_paint_instruction){GTY_PAINT_SVG_MASK,content->expression,mask->expression,alpha ? 0u : 1u},&content->expression); if (status != GTY_OK) return status;
    for (size_t i = 0; i < area(content); ++i) content->maximum[i] *= gty_svg_surface_alpha(mask,i);
    return GTY_OK;
}
gty_status gty_svg_surface_coverage(gty_svg_font *o,svg_program *p,svg_surface *s,bool alpha) {
    gty_status status = gty_svg_take_work(o,area(s)*16u); if (status != GTY_OK) return status;
    bool dynamic = s->expression != UINT_MAX;
    if (!alpha) for (size_t i = 0; i < area(s); ++i) dynamic |= s->pixels[i*SVG_CHANNELS+SVG_FOREGROUND_WEIGHT] > 0.f;
    if (!dynamic) {
        for (size_t i = 0; i < area(s); ++i) { float *v = s->pixels+i*SVG_CHANNELS,k = alpha ? alpha_at(v) : (float)(.2125*(double)v[0]+.7154*(double)v[1]+.0721*(double)v[2]); for (unsigned c = 0; c < 4u; ++c) v[c] = k; v[SVG_FOREGROUND_WEIGHT] = 0.f; if (s->maximum) s->maximum[i] = k; }
        return GTY_OK;
    }
    status = gty_svg_surface_flush(o,p,s); if (status != GTY_OK || s->expression == UINT_MAX) return status;
    unsigned white,value; status = plane(o,p,&white); if (status != GTY_OK) return status;
    memset(p->planes[white],255,area(s)*4u);
    status = operation(p,(gty_paint_instruction){GTY_PAINT_SRGB_SAMPLE,white,UINT_MAX,0u},&value); if (status != GTY_OK) return status;
    return operation(p,(gty_paint_instruction){GTY_PAINT_SVG_MASK,value,s->expression,alpha ? 0u : 1u},&s->expression);
}
static float coverage_composite(float s,float d,unsigned op) {
    return op == GTY_SVG_MASK_ADD ? s+d*(1.f-s) : op == GTY_SVG_MASK_SUBTRACT ? s*(1.f-d) : op == GTY_SVG_MASK_INTERSECT ? s*d : s*(1.f-d)+d*(1.f-s);
}
gty_status gty_svg_surface_mask_composite(gty_svg_font *o,svg_program *p,svg_surface *source,svg_surface *destination,unsigned op) {
    if (op > GTY_SVG_MASK_EXCLUDE) return GTY_INVALID_DATA;
    gty_status status = gty_svg_take_work(o,area(source)*16u); if (status != GTY_OK) return status;
    if (source->expression == UINT_MAX && destination->expression == UINT_MAX) {
        for (size_t i = 0; i < area(source); ++i) { float *v = destination->pixels+i*SVG_CHANNELS,k = coverage_composite(alpha_at(source->pixels+i*SVG_CHANNELS),alpha_at(v),op); for (unsigned c = 0; c < 4u; ++c) v[c] = k; v[SVG_FOREGROUND_WEIGHT] = 0.f; if (destination->maximum) destination->maximum[i] = k; }
        return GTY_OK;
    }
    status = gty_svg_surface_flush(o,p,source); if (status != GTY_OK) return status;
    status = gty_svg_surface_flush(o,p,destination); if (status != GTY_OK) return status;
    if (source->expression == UINT_MAX) {
        if (op == GTY_SVG_MASK_ADD || op == GTY_SVG_MASK_EXCLUDE) return GTY_OK;
        destination->expression = UINT_MAX; if (destination->maximum) memset(destination->maximum,0,area(destination)*sizeof(float)); return GTY_OK;
    }
    if (destination->expression == UINT_MAX) {
        if (op == GTY_SVG_MASK_INTERSECT) return GTY_OK;
        status = envelope(o,destination); if (status != GTY_OK) return status;
        for (size_t i = 0; i < area(source); ++i) destination->maximum[i] = gty_svg_surface_alpha(source,i);
        destination->expression = source->expression; return GTY_OK;
    }
    static const unsigned modes[] = {FT_COLR_COMPOSITE_SRC_OVER,FT_COLR_COMPOSITE_SRC_OUT,FT_COLR_COMPOSITE_SRC_IN,FT_COLR_COMPOSITE_XOR};
    unsigned result; status = operation(p,(gty_paint_instruction){GTY_PAINT_COMPOSITE,source->expression,destination->expression,modes[op]},&result); if (status != GTY_OK) return status;
    for (size_t i = 0; i < area(source); ++i) { float s = gty_svg_surface_alpha(source,i),d = gty_svg_surface_alpha(destination,i); /* Subtract/exclude are not monotone in both bounds. */ destination->maximum[i] = op == GTY_SVG_MASK_SUBTRACT ? s : op == GTY_SVG_MASK_EXCLUDE ? fminf(1.f,s+d) : coverage_composite(s,d,op); }
    destination->expression = result; return GTY_OK;
}
static unsigned op_work(gty_paint_instruction op) { return op.kind == GTY_PAINT_SVG_OVER ? 32u : op.kind == GTY_PAINT_SRGB_SAMPLE || (op.kind == GTY_PAINT_SVG_MASK && op.c) ? 16u : 1u; }
gty_status gty_svg_program_raster(gty_svg_font *o,const svg_program *p,const svg_surface *s,unsigned minx,unsigned miny,unsigned width,unsigned height,unsigned max_height,gty_svg_raster *out) {
    bool used[GTY_PAINT_MAX_OPS] = {false},planes[GTY_PAINT_MAX_PLANES] = {false}; unsigned registers[GTY_PAINT_MAX_OPS],mapping[GTY_PAINT_MAX_PLANES];
    used[s->expression] = true;
    for (unsigned j = s->expression+1u; j > 0u;) { unsigned i = --j; if (!used[i]) continue; gty_paint_instruction op = p->ops[i]; if (op.kind == GTY_PAINT_SRGB_SAMPLE) { planes[op.a] = true; if (op.b != UINT_MAX) planes[op.b] = true; } else { used[op.a] = true; if (op.kind == GTY_PAINT_CLIP) planes[op.b] = true; else used[op.b] = true; } }
    unsigned count = 0u,nplanes = 0u,work = 0u;
    for (unsigned i = 0; i < p->plane_count; ++i) if (planes[i]) mapping[i] = nplanes++;
    for (unsigned i = 0; i < p->count; ++i) if (used[i]) {
        gty_paint_instruction op = p->ops[i]; registers[i] = count++;
        if (op.kind == GTY_PAINT_SRGB_SAMPLE) { op.a = mapping[op.a]; if (op.b != UINT_MAX) op.b = mapping[op.b]; }
        else { op.a = registers[op.a]; op.b = op.kind == GTY_PAINT_CLIP ? mapping[op.b] : registers[op.b]; }
        out->instructions[count] = op; work += op_work(op);
    }
    if (!nplanes || height > max_height/nplanes) return GTY_CAPACITY_EXCEEDED;
    gty_status status = gty_svg_take_work(o,(uint64_t)width*height*nplanes); if (status != GTY_OK) return status;
    size_t bytes = (size_t)width*height*nplanes*4u;
    if (bytes > GTY_SVG_TEMP_BYTES-o->temp_bytes) return GTY_CAPACITY_EXCEEDED;
    uint8_t *pixels = gty_svg_storage(o,bytes,&status); if (!pixels) return status;
    for (unsigned i = 0; i < p->plane_count; ++i) if (planes[i]) for (unsigned y = 0; y < height; ++y) memcpy(pixels+((size_t)mapping[i]*height+y)*width*4u,p->planes[i]+((size_t)(y+miny)*s->width+minx)*4u,(size_t)width*4u);
    out->pixels = pixels; out->allocator = o->memory.allocator; out->pixel_bytes = bytes;
    out->planes = nplanes; out->instruction_count = count+1u; out->instructions[0] = (gty_paint_instruction){GTY_PAINT_HEADER,count,nplanes,work}; return GTY_OK;
}
