#include "svg_surface.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>

static size_t area(const svg_surface *s) { return (size_t)s->width*s->height; }
static float alpha_at(const float *p) { return p[SVG_FIXED_WEIGHT]+p[SVG_FOREGROUND_WEIGHT]; }
static uint8_t byte(float x) { return (uint8_t)floorf(fminf(1.f,fmaxf(0.f,x))*255.f+.5f); }
static void *allocate(svg_font *o,size_t bytes,cleartty_status *status) {
    if (bytes > SVG_TEMP_BYTES-o->temp_bytes) { *status = CLEARTTY_CAPACITY_EXCEEDED; return NULL; }
    void *p = svg_storage(o,bytes,status); if (!p) return NULL;
    o->temp_bytes += bytes; return p;
}
void svg_surface_dispose(svg_font *o,svg_surface *s) {
    if (s->pixels) { size_t bytes = area(s)*SVG_CHANNELS*sizeof(float); o->temp_bytes -= bytes; svg_storage_release(o,s->pixels,bytes); }
    if (s->maximum) { size_t bytes = area(s)*sizeof(float); o->temp_bytes -= bytes; svg_storage_release(o,s->maximum,bytes); }
    s->pixels = s->maximum = NULL; s->expression = UINT_MAX;
}
void svg_program_dispose(svg_font *o,svg_program *p) {
    for (unsigned i = 0; i < p->plane_count; ++i) { size_t bytes = (size_t)p->width*p->height*4u; o->temp_bytes -= bytes; svg_storage_release(o,p->planes[i],bytes); }
    p->plane_count = p->count = 0u;
}
static cleartty_status envelope(svg_font *o,svg_surface *s) {
    if (s->maximum) return CLEARTTY_OK;
    cleartty_status status = CLEARTTY_OK; float *p = allocate(o,area(s)*sizeof(*p),&status); if (!p) return status;
    for (size_t i = 0; i < area(s); ++i) p[i] = fminf(1.f,ceilf(alpha_at(s->pixels+i*SVG_CHANNELS)*255.f)/255.f);
    s->maximum = p; return CLEARTTY_OK;
}
static cleartty_status operation(svg_program *p,cleartty_paint_instruction op,unsigned *out) {
    if (p->count == CLEARTTY_PAINT_MAX_OPS) return CLEARTTY_CAPACITY_EXCEEDED;
    *out = p->count; p->ops[p->count++] = op; return CLEARTTY_OK;
}
static cleartty_status plane(svg_font *o,svg_program *p,unsigned *index) {
    if (p->plane_count == CLEARTTY_PAINT_MAX_PLANES) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_status status = CLEARTTY_OK; uint8_t *bytes = allocate(o,(size_t)p->width*p->height*4u,&status); if (!bytes) return status;
    *index = p->plane_count; p->planes[p->plane_count++] = bytes; return CLEARTTY_OK;
}
cleartty_status svg_surface_flush(svg_font *o,svg_program *p,svg_surface *s) {
    bool ink = false,foreground = false;
    for (size_t i = 0; i < area(s); ++i) { const float *v = s->pixels+i*SVG_CHANNELS; ink |= alpha_at(v) > 0.f; foreground |= v[SVG_FOREGROUND_WEIGHT] > 0.f; }
    if (!ink) return CLEARTTY_OK;
    cleartty_status status = svg_take_work(o,area(s)*16u); if (status != CLEARTTY_OK) return status;
    status = envelope(o,s); if (status != CLEARTTY_OK) return status;
    unsigned fixed,weight = UINT_MAX; status = plane(o,p,&fixed); if (status != CLEARTTY_OK) return status;
    if (foreground) { status = plane(o,p,&weight); if (status != CLEARTTY_OK) return status; }
    for (size_t i = 0; i < area(s); ++i) {
        const float *v = s->pixels+i*SVG_CHANNELS; float a = alpha_at(v),af = v[SVG_FIXED_WEIGHT]; uint8_t *q = p->planes[fixed]+i*4u;
        for (unsigned c = 0; c < 3u; ++c) q[c] = byte(foreground ? af > 0.f ? fminf(1.f,v[c]/af)*a : 0.f : v[c]);
        q[3] = byte(a);
        if (foreground) { uint8_t k = byte(a > 0.f ? v[SVG_FOREGROUND_WEIGHT]/a : 0.f); for (unsigned c = 0; c < 4u; ++c) p->planes[weight][i*4u+c] = k; }
        /* Each encoded leaf can round alpha up. Keep cropping conservative. */
        if (a > 0.f) s->maximum[i] = fminf(1.f,s->maximum[i]+1.f/255.f);
    }
    unsigned value; status = operation(p,(cleartty_paint_instruction){CLEARTTY_PAINT_SRGB_SAMPLE,fixed,weight,0u},&value); if (status != CLEARTTY_OK) return status;
    if (s->expression != UINT_MAX) { status = operation(p,(cleartty_paint_instruction){CLEARTTY_PAINT_SVG_OVER,value,s->expression,0u},&value); if (status != CLEARTTY_OK) return status; }
    s->expression = value; memset(s->pixels,0,area(s)*SVG_CHANNELS*sizeof(float)); return CLEARTTY_OK;
}
cleartty_status svg_surface_filter(svg_font *o,svg_program *p,svg_surface *s,const float *factor) {
    cleartty_status status = svg_take_work(o,area(s)); if (status != CLEARTTY_OK) return status;
    if (s->expression == UINT_MAX) {
        for (size_t i = 0; i < area(s); ++i) for (unsigned c = 0; c < SVG_CHANNELS; ++c) s->pixels[i*SVG_CHANNELS+c] *= factor[i];
        return CLEARTTY_OK;
    }
    status = svg_surface_flush(o,p,s); if (status != CLEARTTY_OK) return status;
    unsigned mask; status = plane(o,p,&mask); if (status != CLEARTTY_OK) return status;
    for (size_t i = 0; i < area(s); ++i) { uint8_t q = byte(factor[i]); for (unsigned c = 0; c < 4u; ++c) p->planes[mask][i*4u+c] = q; s->maximum[i] *= q/255.f; }
    return operation(p,(cleartty_paint_instruction){CLEARTTY_PAINT_CLIP,s->expression,mask,0u},&s->expression);
}
cleartty_status svg_surface_finish(svg_font *o,svg_program *p,svg_surface *s,const uint8_t *clip,const uint8_t *viewport,float opacity) {
    if (opacity == 1.f && !clip && !viewport) return CLEARTTY_OK;
    cleartty_status status = svg_take_work(o,area(s)); if (status != CLEARTTY_OK) return status;
    if (s->expression == UINT_MAX) {
        for (size_t i = 0; i < area(s); ++i) {
            float factor = opacity*(clip ? clip[i]/255.f : 1.f)*(viewport ? viewport[i]/255.f : 1.f);
            for (unsigned c = 0; c < SVG_CHANNELS; ++c) s->pixels[i*SVG_CHANNELS+c] *= factor;
        }
        return CLEARTTY_OK;
    }
    float *factor = allocate(o,area(s)*sizeof(float),&status); if (!factor) return status;
    for (size_t i = 0; i < area(s); ++i) factor[i] = opacity*(clip ? clip[i]/255.f : 1.f)*(viewport ? viewport[i]/255.f : 1.f);
    status = svg_surface_filter(o,p,s,factor); o->temp_bytes -= area(s)*sizeof(float); svg_storage_release(o,factor,area(s)*sizeof(float)); return status;
}
cleartty_status svg_surface_merge(svg_font *o,svg_program *p,svg_surface *parent,svg_surface *child,const uint8_t *clip,const uint8_t *viewport,float opacity) {
    cleartty_status status = svg_take_work(o,area(parent)); if (status != CLEARTTY_OK) return status;
    if (child->expression == UINT_MAX) {
        for (size_t i = 0; i < area(parent); ++i) {
            float factor = opacity*(clip ? clip[i]/255.f : 1.f)*(viewport ? viewport[i]/255.f : 1.f),a = alpha_at(child->pixels+i*SVG_CHANNELS)*factor;
            for (unsigned c = 0; c < SVG_CHANNELS; ++c) parent->pixels[i*SVG_CHANNELS+c] = child->pixels[i*SVG_CHANNELS+c]*factor+parent->pixels[i*SVG_CHANNELS+c]*(1.f-a);
            if (parent->maximum) parent->maximum[i] = a+parent->maximum[i]*(1.f-a);
        }
        return CLEARTTY_OK;
    }
    status = svg_surface_finish(o,p,child,clip,viewport,opacity); if (status != CLEARTTY_OK) return status;
    status = svg_surface_flush(o,p,child); if (status != CLEARTTY_OK) return status;
    status = svg_surface_flush(o,p,parent); if (status != CLEARTTY_OK) return status;
    status = envelope(o,parent); if (status != CLEARTTY_OK) return status;
    unsigned value = child->expression;
    if (parent->expression != UINT_MAX) { status = operation(p,(cleartty_paint_instruction){CLEARTTY_PAINT_SVG_OVER,value,parent->expression,0u},&value); if (status != CLEARTTY_OK) return status; }
    for (size_t i = 0; i < area(parent); ++i) { float a = svg_surface_alpha(child,i); parent->maximum[i] = a+parent->maximum[i]*(1.f-a); }
    parent->expression = value; return CLEARTTY_OK;
}
cleartty_status svg_surface_mask(svg_font *o,svg_program *p,svg_surface *content,svg_surface *mask,bool alpha) {
    bool dynamic = mask->expression != UINT_MAX;
    if (!alpha) for (size_t i = 0; i < area(mask); ++i) dynamic |= mask->pixels[i*SVG_CHANNELS+SVG_FOREGROUND_WEIGHT] > 0.f;
    cleartty_status status = svg_take_work(o,area(mask)*16u); if (status != CLEARTTY_OK) return status;
    if (!dynamic) {
        float *factor = allocate(o,area(mask)*sizeof(float),&status); if (!factor) return status;
        for (size_t i = 0; i < area(mask); ++i) { const float *v = mask->pixels+i*SVG_CHANNELS; factor[i] = alpha ? alpha_at(v) : (float)(.2125*(double)v[0]+.7154*(double)v[1]+.0721*(double)v[2]); }
        status = svg_surface_filter(o,p,content,factor); o->temp_bytes -= area(mask)*sizeof(float); svg_storage_release(o,factor,area(mask)*sizeof(float)); return status;
    }
    status = svg_surface_flush(o,p,content); if (status != CLEARTTY_OK) return status;
    status = svg_surface_flush(o,p,mask); if (status != CLEARTTY_OK) return status;
    if (content->expression == UINT_MAX) return CLEARTTY_OK;
    if (mask->expression == UINT_MAX) return CLEARTTY_INVALID_STATE;
    status = operation(p,(cleartty_paint_instruction){CLEARTTY_PAINT_SVG_MASK,content->expression,mask->expression,alpha ? 0u : 1u},&content->expression); if (status != CLEARTTY_OK) return status;
    for (size_t i = 0; i < area(content); ++i) content->maximum[i] *= svg_surface_alpha(mask,i);
    return CLEARTTY_OK;
}
cleartty_status svg_surface_coverage(svg_font *o,svg_program *p,svg_surface *s,bool alpha) {
    cleartty_status status = svg_take_work(o,area(s)*16u); if (status != CLEARTTY_OK) return status;
    bool dynamic = s->expression != UINT_MAX;
    if (!alpha) for (size_t i = 0; i < area(s); ++i) dynamic |= s->pixels[i*SVG_CHANNELS+SVG_FOREGROUND_WEIGHT] > 0.f;
    if (!dynamic) {
        for (size_t i = 0; i < area(s); ++i) { float *v = s->pixels+i*SVG_CHANNELS,k = alpha ? alpha_at(v) : (float)(.2125*(double)v[0]+.7154*(double)v[1]+.0721*(double)v[2]); for (unsigned c = 0; c < 4u; ++c) v[c] = k; v[SVG_FOREGROUND_WEIGHT] = 0.f; if (s->maximum) s->maximum[i] = k; }
        return CLEARTTY_OK;
    }
    status = svg_surface_flush(o,p,s); if (status != CLEARTTY_OK || s->expression == UINT_MAX) return status;
    unsigned white,value; status = plane(o,p,&white); if (status != CLEARTTY_OK) return status;
    memset(p->planes[white],255,area(s)*4u);
    status = operation(p,(cleartty_paint_instruction){CLEARTTY_PAINT_SRGB_SAMPLE,white,UINT_MAX,0u},&value); if (status != CLEARTTY_OK) return status;
    return operation(p,(cleartty_paint_instruction){CLEARTTY_PAINT_SVG_MASK,value,s->expression,alpha ? 0u : 1u},&s->expression);
}
static float coverage_composite(float s,float d,unsigned op) {
    return op == SVG_MASK_ADD ? s+d*(1.f-s) : op == SVG_MASK_SUBTRACT ? s*(1.f-d) : op == SVG_MASK_INTERSECT ? s*d : s*(1.f-d)+d*(1.f-s);
}
cleartty_status svg_surface_mask_composite(svg_font *o,svg_program *p,svg_surface *source,svg_surface *destination,unsigned op) {
    if (op > SVG_MASK_EXCLUDE) return CLEARTTY_INVALID_DATA;
    cleartty_status status = svg_take_work(o,area(source)*16u); if (status != CLEARTTY_OK) return status;
    if (source->expression == UINT_MAX && destination->expression == UINT_MAX) {
        for (size_t i = 0; i < area(source); ++i) { float *v = destination->pixels+i*SVG_CHANNELS,k = coverage_composite(alpha_at(source->pixels+i*SVG_CHANNELS),alpha_at(v),op); for (unsigned c = 0; c < 4u; ++c) v[c] = k; v[SVG_FOREGROUND_WEIGHT] = 0.f; if (destination->maximum) destination->maximum[i] = k; }
        return CLEARTTY_OK;
    }
    status = svg_surface_flush(o,p,source); if (status != CLEARTTY_OK) return status;
    status = svg_surface_flush(o,p,destination); if (status != CLEARTTY_OK) return status;
    if (source->expression == UINT_MAX) {
        if (op == SVG_MASK_ADD || op == SVG_MASK_EXCLUDE) return CLEARTTY_OK;
        destination->expression = UINT_MAX; if (destination->maximum) memset(destination->maximum,0,area(destination)*sizeof(float)); return CLEARTTY_OK;
    }
    if (destination->expression == UINT_MAX) {
        if (op == SVG_MASK_INTERSECT) return CLEARTTY_OK;
        status = envelope(o,destination); if (status != CLEARTTY_OK) return status;
        for (size_t i = 0; i < area(source); ++i) destination->maximum[i] = svg_surface_alpha(source,i);
        destination->expression = source->expression; return CLEARTTY_OK;
    }
    static const unsigned modes[] = {FT_COLR_COMPOSITE_SRC_OVER,FT_COLR_COMPOSITE_SRC_OUT,FT_COLR_COMPOSITE_SRC_IN,FT_COLR_COMPOSITE_XOR};
    unsigned result; status = operation(p,(cleartty_paint_instruction){CLEARTTY_PAINT_COMPOSITE,source->expression,destination->expression,modes[op]},&result); if (status != CLEARTTY_OK) return status;
    for (size_t i = 0; i < area(source); ++i) { float s = svg_surface_alpha(source,i),d = svg_surface_alpha(destination,i); /* Subtract/exclude are not monotone in both bounds. */ destination->maximum[i] = op == SVG_MASK_SUBTRACT ? s : op == SVG_MASK_EXCLUDE ? fminf(1.f,s+d) : coverage_composite(s,d,op); }
    destination->expression = result; return CLEARTTY_OK;
}
static unsigned op_work(cleartty_paint_instruction op) { return op.kind == CLEARTTY_PAINT_SVG_OVER ? 32u : op.kind == CLEARTTY_PAINT_SRGB_SAMPLE || (op.kind == CLEARTTY_PAINT_SVG_MASK && op.c) ? 16u : 1u; }
cleartty_status svg_program_raster(svg_font *o,const svg_program *p,const svg_surface *s,unsigned minx,unsigned miny,unsigned width,unsigned height,unsigned max_height,svg_raster *out) {
    bool used[CLEARTTY_PAINT_MAX_OPS] = {false},planes[CLEARTTY_PAINT_MAX_PLANES] = {false}; unsigned registers[CLEARTTY_PAINT_MAX_OPS],mapping[CLEARTTY_PAINT_MAX_PLANES];
    used[s->expression] = true;
    for (unsigned j = s->expression+1u; j > 0u;) { unsigned i = --j; if (!used[i]) continue; cleartty_paint_instruction op = p->ops[i]; if (op.kind == CLEARTTY_PAINT_SRGB_SAMPLE) { planes[op.a] = true; if (op.b != UINT_MAX) planes[op.b] = true; } else { used[op.a] = true; if (op.kind == CLEARTTY_PAINT_CLIP) planes[op.b] = true; else used[op.b] = true; } }
    unsigned count = 0u,nplanes = 0u,work = 0u;
    for (unsigned i = 0; i < p->plane_count; ++i) if (planes[i]) mapping[i] = nplanes++;
    for (unsigned i = 0; i < p->count; ++i) if (used[i]) {
        cleartty_paint_instruction op = p->ops[i]; registers[i] = count++;
        if (op.kind == CLEARTTY_PAINT_SRGB_SAMPLE) { op.a = mapping[op.a]; if (op.b != UINT_MAX) op.b = mapping[op.b]; }
        else { op.a = registers[op.a]; op.b = op.kind == CLEARTTY_PAINT_CLIP ? mapping[op.b] : registers[op.b]; }
        out->instructions[count] = op; work += op_work(op);
    }
    if (!nplanes || height > max_height/nplanes) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_status status = svg_take_work(o,(uint64_t)width*height*nplanes); if (status != CLEARTTY_OK) return status;
    size_t bytes = (size_t)width*height*nplanes*4u;
    if (bytes > SVG_TEMP_BYTES-o->temp_bytes) return CLEARTTY_CAPACITY_EXCEEDED;
    uint8_t *pixels = svg_storage(o,bytes,&status); if (!pixels) return status;
    for (unsigned i = 0; i < p->plane_count; ++i) if (planes[i]) for (unsigned y = 0; y < height; ++y) memcpy(pixels+((size_t)mapping[i]*height+y)*width*4u,p->planes[i]+((size_t)(y+miny)*s->width+minx)*4u,(size_t)width*4u);
    out->pixels = pixels; out->allocator = o->memory.allocator; out->pixel_bytes = bytes;
    out->planes = nplanes; out->instruction_count = count+1u; out->instructions[0] = (cleartty_paint_instruction){CLEARTTY_PAINT_HEADER,count,nplanes,work}; return CLEARTTY_OK;
}
