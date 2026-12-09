#include "../src/font/svg_region.h"
#include <tinytest.h>
#include <stdlib.h>
#include <math.h>
#include <limits.h>
#include FT_OUTLINE_H

static svg_font *owner;
static svg_region *region;
static uint8_t *mask;
static size_t pixels,reserved;
static void dispose(void) {
    if (mask) { free(mask); owner->temp_bytes -= pixels; mask = NULL; }
    svg_region_destroy(region); region = NULL;
}
static cleartty_status create(int x,int top,unsigned width,unsigned height) { pixels = (size_t)width*height; return svg_region_create(owner,x,top,width,height,&region); }
static svg_region_point mapped(int x,int y,unsigned rotation,bool reflection,int tx,int ty) {
    if (reflection) x = 4096-x;
    int a = x,b = y;
    if (rotation == 1u) { x = 4096-b; y = a; } else if (rotation == 2u) { x = 4096-a; y = 4096-b; } else if (rotation == 3u) { x = b; y = 4096-a; }
    return (svg_region_point){x+tx*REGION_SCALE,y+ty*REGION_SCALE};
}
static cleartty_status rectangle(double x0,double y0,double x1,double y1,bool reverse,unsigned rotation,bool reflection,int tx,int ty,unsigned *out) {
    svg_region_point p[4]; const int x[] = {(int)llround(x0*1024.),(int)llround(x1*1024.),(int)llround(x1*1024.),(int)llround(x0*1024.)},y[] = {(int)llround(y0*1024.),(int)llround(y0*1024.),(int)llround(y1*1024.),(int)llround(y1*1024.)};
    for (unsigned i = 0; i < 4u; ++i) { unsigned index = reverse ? 3u-i : i; p[i] = mapped(x[index],y[index],rotation,reflection,tx,ty); }
    const unsigned short end = 3u; return svg_region_shape(region,p,4u,&end,1u,false,out);
}
static double overlap(double x,double y,double x0,double y0,double x1,double y1) { return fmax(0.,fmin(x+1.,x1)-fmax(x,x0))*fmax(0.,fmin(y+1.,y1)-fmax(y,y0)); }
static unsigned byte(double area) { return (unsigned)floor(area*255.+.5); }
suite("SVG private Boolean region kernel") {
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = cleartty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; reserved = 0u; }
    after_each() { dispose(); check_equal(owner->temp_bytes,reserved); free(owner); owner = NULL; }
    for (unsigned operation = 0; operation < 2u; ++operation) for (unsigned rotation = 0; rotation < 4u; ++rotation) for (unsigned reflection = 0; reflection < 2u; ++reflection) for (unsigned translation = 0; translation < 3u; ++translation) for (unsigned reverse = 0; reverse < 2u; ++reverse) {
    it("integrates geometric rectangle OR/AND with independent areas op=%u rotation=%u reflection=%u translation=%u reverse=%u",operation,rotation,reflection,translation,reverse) {
        static const int translations[][2] = {{0,0},{32760,-32760},{-32760,32760}}; int tx = translations[translation][0],ty = translations[translation][1]; check_equal(create(tx,ty+4,4u,4u),CLEARTTY_OK); unsigned a,b,root;
        check_equal(rectangle(.125,.25,2.625,3.25,false,rotation,reflection != 0u,tx,ty,&a),CLEARTTY_OK); check_equal(rectangle(1.25,.75,3.875,2.5,reverse != 0u,rotation,reflection != 0u,tx,ty,&b),CLEARTTY_OK); check_equal(svg_region_combine(region,operation ? REGION_AND : REGION_OR,a,b,&root),CLEARTTY_OK); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK);
        for (unsigned row = 0; row < 4u; ++row) for (unsigned col = 0; col < 4u; ++col) {
            unsigned x = col,y = 3u-row,sx = x,sy = y;
            if (rotation == 1u) { sx = y; sy = 3u-x; } else if (rotation == 2u) { sx = 3u-x; sy = 3u-y; } else if (rotation == 3u) { sx = 3u-y; sy = x; } if (reflection) sx = 3u-sx;
            double aa = overlap(sx,sy,.125,.25,2.625,3.25),bb = overlap(sx,sy,1.25,.75,3.875,2.5),ab = overlap(sx,sy,1.25,.75,2.625,2.5),area = operation ? ab : aa+bb-ab; check_equal((unsigned)mask[row*4u+col],byte(area));
        }
    }
    }
    for (unsigned operation = 0; operation < 2u; ++operation) {
    it("keeps duplicate half-covered silhouettes idempotent instead of combining alpha op=%u",operation) {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); unsigned a,b,root; check_equal(rectangle(0.,0.,.5,1.,false,0u,false,0,0,&a),CLEARTTY_OK); check_equal(rectangle(0.,0.,.5,1.,true,0u,false,0,0,&b),CLEARTTY_OK); check_equal(svg_region_combine(region,operation ? REGION_AND : REGION_OR,a,b,&root),CLEARTTY_OK); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK); check_equal(mask[0],(uint8_t)128u);
    }
    }
    it("unions adjacent half-pixel shapes before antialiasing") {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); unsigned a,b,root; check_equal(rectangle(0.,0.,.5,1.,false,0u,false,0,0,&a),CLEARTTY_OK); check_equal(rectangle(.5,0.,1.,1.,true,0u,false,0,0,&b),CLEARTTY_OK); check_equal(svg_region_combine(region,REGION_OR,a,b,&root),CLEARTTY_OK); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK); check_equal(mask[0],(uint8_t)255u);
    }
    for (unsigned evenodd = 0; evenodd < 2u; ++evenodd) for (unsigned reverse = 0; reverse < 2u; ++reverse) {
    it("applies per-leaf winding and child intersections before sibling union evenodd=%u reverse=%u",evenodd,reverse) {
        check_equal(create(0,4,4u,4u),CLEARTTY_OK); svg_region_point p[8] = {{0,0},{4096,0},{4096,4096},{0,4096},{1024,1024},{3072,1024},{3072,3072},{1024,3072}};
        if (reverse) for (unsigned i = 0; i < 2u; ++i) { svg_region_point swap = p[4u+i]; p[4u+i] = p[7u-i]; p[7u-i] = swap; }
        const unsigned short ends[] = {3u,7u}; unsigned a,b,c,clipped,root;
        check_equal(svg_region_shape(region,p,8u,ends,2u,evenodd != 0u,&a),CLEARTTY_OK); check_equal(rectangle(1.5,1.,2.5,3.,true,0u,false,0,0,&b),CLEARTTY_OK); check_equal(rectangle(0.,0.,2.25,4.,false,0u,false,0,0,&c),CLEARTTY_OK); check_equal(svg_region_combine(region,REGION_AND,a,c,&clipped),CLEARTTY_OK); check_equal(svg_region_combine(region,REGION_OR,clipped,b,&root),CLEARTTY_OK); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK);
        bool hole = evenodd || reverse;
        for (unsigned row = 0; row < 4u; ++row) for (unsigned col = 0; col < 4u; ++col) { double x = col,y = 3u-row,aa = overlap(x,y,0.,0.,2.25,4.),bb = overlap(x,y,1.5,1.,2.5,3.); if (hole) aa -= overlap(x,y,1.,1.,2.25,3.); else aa -= overlap(x,y,1.5,1.,2.25,3.); check_equal((unsigned)mask[row*4u+col],byte(aa+bb)); }
    }
    }
    for (unsigned evenodd = 0; evenodd < 2u; ++evenodd) for (unsigned doubled = 0; doubled < 2u; ++doubled) {
    it("orders self intersections and coincident crossings with each fill rule evenodd=%u doubled=%u",evenodd,doubled) {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); const svg_region_point p[] = {{0,0},{1024,1024},{0,1024},{1024,0},{0,0},{1024,1024},{0,1024},{1024,0}}; const unsigned short ends[] = {3u,7u}; unsigned root;
        check_equal(svg_region_shape(region,p,doubled ? 8u : 4u,ends,doubled ? 2u : 1u,evenodd != 0u,&root),CLEARTTY_OK); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK); check_equal(mask[0],(uint8_t)(evenodd && doubled ? 0u : 128u));
    }
    }
    for (unsigned operation = 0; operation < 2u; ++operation) for (unsigned offset = 0; offset < 3u; ++offset) {
    it("compares large rational intersections with exact predicates and analytic area op=%u offset=%u",operation,offset) {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); const int32_t m = 32760*1024; static const int offsets[] = {0,1,17}; int d = offsets[offset]; const svg_region_point a[] = {{-m,-m},{m,m+d},{-m,m+d}},b[] = {{-m,m+1024},{m+1024,-m},{-m,-m}}; const unsigned short end = 2u; unsigned left,right,root;
        check_equal(svg_region_shape(region,a,3u,&end,1u,false,&left),CLEARTTY_OK); check_equal(svg_region_shape(region,b,3u,&end,1u,false,&right),CLEARTTY_OK); check_equal(svg_region_combine(region,operation ? REGION_AND : REGION_OR,left,right,&root),CLEARTTY_OK); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK);
        double slope = 1.+(double)d/(2.*m),intercept = d/(2.*1024.),area_a = (1.-intercept)*(1.-intercept)/(2.*slope),intersection = (1.-intercept)*(1.-intercept)/(2.*(slope+1.)),area = operation ? intersection : area_a+.5-intersection; check_within((double)mask[0],(double)byte(area),1.);
    }
    }
    for (unsigned cubic = 0; cubic < 2u; ++cubic) {
    it("flattens Q or exact degree-elevated C with independently integrated pixel areas cubic=%u",cubic) {
        check_equal(create(0,2,2u,2u),CLEARTTY_OK); FT_Vector p[] = {{0,0},{48,96},{96,0},{0,0}}; unsigned char tags[] = {FT_CURVE_TAG_ON,FT_CURVE_TAG_CONIC,FT_CURVE_TAG_ON,FT_CURVE_TAG_ON}; unsigned short end = 2u;
        if (cubic) { p[1] = (FT_Vector){32,64}; p[2] = (FT_Vector){64,64}; p[3] = (FT_Vector){96,0}; tags[1] = tags[2] = FT_CURVE_TAG_CUBIC; end = 3u; }
        FT_Outline outline = {1u,(unsigned short)(end+1u),p,tags,&end,0}; unsigned root; check_equal(svg_region_outline(region,&outline,false,&root),CLEARTTY_OK);
        /* The context copies the borrowed outline before the caller reuses it. */
        for (unsigned i = 0; i <= end; ++i) { p[i].x = INT32_MAX; tags[i] = 3u; }
        check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK); check_equal(mask[0],(uint8_t)0u); check_equal(mask[1],(uint8_t)0u); check_within((double)mask[2],(double)byte(5./9.),1.); check_within((double)mask[3],(double)byte(7./36.),1.);
    }
    }
    for (unsigned operation = 0; operation < 2u; ++operation) {
    it("computes the geometric OR/AND of overlapping quadratic arcs before coverage integration op=%u",operation) {
        check_equal(create(0,1,3u,1u),CLEARTTY_OK); FT_Vector p[] = {{0,0},{48,96},{96,0}}; unsigned char tags[] = {FT_CURVE_TAG_ON,FT_CURVE_TAG_CONIC,FT_CURVE_TAG_ON}; unsigned short end = 2u; FT_Outline outline = {1u,3u,p,tags,&end,0}; unsigned a,b,root;
        check_equal(svg_region_outline(region,&outline,false,&a),CLEARTTY_OK); for (unsigned i = 0; i < 3u; ++i) p[i].x += 48;
        check_equal(svg_region_outline(region,&outline,false,&b),CLEARTTY_OK); check_equal(svg_region_combine(region,operation ? REGION_AND : REGION_OR,a,b,&root),CLEARTTY_OK); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK); double area = (mask[0]+mask[1]+mask[2])/255.; check_within(area,operation ? 15./64. : 81./64.,3./255.);
    }
    }
    it("integrates a cubic corner against its analytic polynomial area rather than a sampled reference") {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); FT_Vector p[] = {{0,0},{64,0},{64,35},{35,64},{0,64}}; unsigned char tags[] = {1u,1u,2u,2u,1u}; unsigned short end = 4u; FT_Outline outline = {1u,5u,p,tags,&end,0}; unsigned root;
        check_equal(svg_region_outline(region,&outline,false,&root),CLEARTTY_OK); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK); double k = 35./64.,area = .5+.6*k-.15*k*k; check_within((double)mask[0],(double)byte(area),1.);
    }
    for (unsigned kind = 0; kind < 4u; ++kind) {
    it("rejects malformed or excessive canonical outlines without publishing a leaf kind=%u",kind) {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); FT_Vector p[] = {{0,0},{32,64},{64,0}}; unsigned char tags[] = {1u,0u,1u}; unsigned short end = 2u; FT_Outline outline = {1u,3u,p,tags,&end,0}; cleartty_status expected = CLEARTTY_INVALID_DATA;
        if (kind == 0u) tags[0] = 0u; else if (kind == 1u) tags[1] = 2u; else if (kind == 2u) tags[2] = 0u; else { p[1].x = 32768*64; expected = CLEARTTY_CAPACITY_EXCEEDED; }
        unsigned root = 888u; check_equal(svg_region_outline(region,&outline,false,&root),expected); check_equal(root,888u); check_equal(svg_region_raster(region,REGION_TRUE,&mask),expected); check_null(mask);
    }
    }
    it("preserves the exact empty region of a collinear overshooting curve") {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); FT_Vector p[] = {{0,0},{32700*64,0},{64,0}}; unsigned char tags[] = {1u,0u,1u}; unsigned short end = 2u; FT_Outline outline = {1u,3u,p,tags,&end,0}; unsigned root;
        check_equal(svg_region_outline(region,&outline,false,&root),CLEARTTY_OK); check_equal(root,(unsigned)REGION_FALSE); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK); check_equal(mask[0],(uint8_t)0u);
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("represents empty and constant regions without a manufactured shape kind=%u",kind) {
        check_equal(create(0,2,2u,2u),CLEARTTY_OK); unsigned root = kind ? REGION_TRUE : REGION_FALSE;
        if (kind == 2u) { const svg_region_point p[] = {{0,0},{1024,0},{2048,0}}; const unsigned short end = 2u; check_equal(svg_region_shape(region,p,3u,&end,1u,false,&root),CLEARTTY_OK); }
        check_equal(svg_region_raster(region,root,&mask),CLEARTTY_OK); for (unsigned i = 0; i < 4u; ++i) check_equal(mask[i],(uint8_t)(kind == 1u ? 255u : 0u));
    }
    }
    for (unsigned kind = 0; kind < 5u; ++kind) {
    it("poisons invalid input transactions and preserves unpublished outputs kind=%u",kind) {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); svg_region_point p[] = {{0,0},{1024,0},{0,1024}}; unsigned short end = kind == 0u ? 3u : 2u; unsigned root = 987u; cleartty_status expected = CLEARTTY_INVALID_DATA;
        if (kind == 1u) { p[1].x = INT32_MIN; expected = CLEARTTY_CAPACITY_EXCEEDED; }
        if (kind < 2u) check_equal(svg_region_shape(region,p,3u,&end,1u,false,&root),expected);
        else check_equal(svg_region_combine(region,kind == 2u ? (svg_region_op)99 : REGION_OR,kind == 3u ? 999u : REGION_FALSE,kind == 4u ? 999u : REGION_TRUE,&root),expected);
        check_equal(root,987u); uint8_t *sentinel = (uint8_t *)(uintptr_t)0x1234u,*output = sentinel; check_equal(svg_region_raster(region,REGION_TRUE,&output),expected); check_true(output == sentinel);
    }
    }
    it("validates geometry without a raster surface and refuses to publish a mask") {
        check_equal(create(0,0,0u,0u),CLEARTTY_OK); unsigned a,b,root; check_equal(rectangle(0.,0.,1.,1.,false,0u,false,0,0,&a),CLEARTTY_OK); check_equal(rectangle(.5,0.,1.5,1.,false,0u,false,0,0,&b),CLEARTTY_OK); check_equal(svg_region_combine(region,REGION_OR,a,b,&root),CLEARTTY_OK);
        uint8_t *sentinel = (uint8_t *)(uintptr_t)0x1234u,*output = sentinel; check_equal(svg_region_raster(region,root,&output),CLEARTTY_INVALID_STATE); check_true(output == sentinel);
    }
    it("seals successful regions and retains the transferred mask") {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); check_equal(svg_region_raster(region,REGION_TRUE,&mask),CLEARTTY_OK); unsigned root = 77u; check_equal(svg_region_combine(region,REGION_OR,0u,1u,&root),CLEARTTY_INVALID_STATE); check_equal(root,77u); check_equal(mask[0],(uint8_t)255u);
    }
    it("retains the empty constant after leaf capacity and bounds Boolean expression storage") {
        check_equal(create(0,1,1u,1u),CLEARTTY_OK); unsigned a,b,root; check_equal(rectangle(0.,0.,.5,1.,false,0u,false,0,0,&a),CLEARTTY_OK); check_equal(rectangle(.5,0.,1.,1.,false,0u,false,0,0,&b),CLEARTTY_OK); root = a;
        for (unsigned i = 4u; i < REGION_NODES; ++i) check_equal(svg_region_combine(region,REGION_OR,root,b,&root),CLEARTTY_OK);
        const unsigned short end = 2u; const svg_region_point flat[] = {{0,0},{1024,0},{2048,0}}; unsigned empty = 999u; check_equal(svg_region_shape(region,flat,3u,&end,1u,false,&empty),CLEARTTY_OK); check_equal(empty,(unsigned)REGION_FALSE);
        unsigned sentinel = 888u; check_equal(svg_region_combine(region,REGION_AND,root,a,&sentinel),CLEARTTY_CAPACITY_EXCEEDED); check_equal(sentinel,888u); check_equal(svg_region_raster(region,root,&mask),CLEARTTY_CAPACITY_EXCEEDED); check_null(mask);
    }
    for (unsigned kind = 0; kind < 4u; ++kind) {
    it("rejects bounded leaf/edge/event/temporary storage without publishing a mask kind=%u",kind) {
        check_equal(create(0,4,4u,4u),CLEARTTY_OK); unsigned root = 888u;
        if (kind == 0u) { for (unsigned i = 0; i < REGION_LEAVES; ++i) check_equal(rectangle(0.,0.,1.,1.,false,0u,false,0,0,&root),CLEARTTY_OK); check_equal(rectangle(0.,0.,1.,0.,false,0u,false,0,0,&root),CLEARTTY_OK); check_equal(root,(unsigned)REGION_FALSE); root = 888u; check_equal(rectangle(0.,0.,1.,1.,false,0u,false,0,0,&root),CLEARTTY_CAPACITY_EXCEEDED); check_equal(root,888u); }
        else if (kind == 1u) { static svg_region_point points[REGION_EDGES+2u]; for (unsigned i = 0; i < REGION_EDGES+2u; ++i) points[i] = (svg_region_point){(int32_t)i,(int32_t)(i&1u)*1024}; const unsigned short end = REGION_EDGES+1u; check_equal(svg_region_shape(region,points,REGION_EDGES+2u,&end,1u,false,&root),CLEARTTY_CAPACITY_EXCEEDED); check_equal(root,888u); }
        else if (kind == 2u) { svg_region_point points[200]; for (unsigned i = 0; i < 200u; ++i) { double angle = 2.*acos(-1.)*(double)((i*73u)%200u)/200.; points[i] = (svg_region_point){(int32_t)llround(2048.+1536.*cos(angle)),(int32_t)llround(2048.+1536.*sin(angle))}; } const unsigned short end = 199u; check_equal(svg_region_shape(region,points,200u,&end,1u,false,&root),CLEARTTY_OK); }
        else { check_equal(rectangle(0.,0.,1.,1.,false,0u,false,0,0,&root),CLEARTTY_OK); reserved = SVG_TEMP_BYTES-owner->temp_bytes-1u; owner->temp_bytes += reserved; }
        uint8_t *sentinel = (uint8_t *)(uintptr_t)0x1234u,*output = sentinel; check_equal(svg_region_raster(region,kind < 2u ? REGION_TRUE : root,&output),CLEARTTY_CAPACITY_EXCEEDED); check_true(output == sentinel);
    }
    }
    for (unsigned budget = 0; budget < 2u; ++budget) {
    it("charges measured work exactly and rejects one unit less without publication budget=%u",budget) {
        uint64_t used = 0u;
        for (unsigned run = 0; run < 3u; ++run) {
            owner->work_left = owner->glyph_work = UINT64_MAX; check_equal(create(0,4,4u,4u),CLEARTTY_OK); unsigned a,b,root; check_equal(rectangle(.125,.25,2.625,3.25,false,0u,false,0,0,&a),CLEARTTY_OK); check_equal(rectangle(1.25,.75,3.875,2.5,true,0u,false,0,0,&b),CLEARTTY_OK); check_equal(svg_region_combine(region,REGION_OR,a,b,&root),CLEARTTY_OK);
            if (run) { if (budget) owner->work_left = used-(run == 2u ? 1u : 0u); else owner->glyph_work = used-(run == 2u ? 1u : 0u); }
            uint64_t before = budget ? owner->work_left : owner->glyph_work; check_equal(svg_region_raster(region,root,&mask),run == 2u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
            if (!run) { used = before-(budget ? owner->work_left : owner->glyph_work); check_greater(used,UINT64_C(1)); } else if (run == 1u) check_equal(budget ? owner->work_left : owner->glyph_work,UINT64_C(0)); else check_null(mask);
            dispose(); check_equal(owner->temp_bytes,(size_t)0u);
        }
    }
    }
}
