#include "../src/font/svg_linear.h"
#include "../src/font/svg_math.h"
#include <tinytest.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>
#include <core/fmt.h>

static gty_svg_font *owner;
static float *paint;
static size_t pixels,reserved;
static gty_svg_tile_rect rect(double x,double y,double width,double height) { return (gty_svg_tile_rect){x,y,width,height}; }
static gty_svg_tile_style style(double width,double height,unsigned repeat) { gty_svg_tile_style s = {0}; s.size[0] = (gty_svg_tile_length){.value = width, .unit = GTY_SVG_TILE_LENGTH}; s.size[1] = (gty_svg_tile_length){.value = height, .unit = GTY_SVG_TILE_LENGTH}; s.repeat[0] = s.repeat[1] = repeat; return s; }
static gty_svg_color color(double r,double g,double b,double foreground,double alpha) { return (gty_svg_color){{r,g,b},foreground,alpha}; }
static gty_status raster(const gty_svg_tiles *tiles,const gty_svg_linear *linear,gty_svg_matrix matrix,const gty_svg_tile_rect *clip,int left,int top,unsigned width,unsigned height) { pixels = (size_t)width*height; return gty_svg_tiles_linear_raster(owner,tiles,linear,matrix,clip,left,top,width,height,&paint); }
static void release(void) { if (paint) { free(paint); owner->temp_bytes -= pixels*SVG_CHANNELS*sizeof(float); paint = NULL; } }
static double primitive(double t,double first,double period) { double v = (t-first)/period,n = floor(v),q = v-n; return period*(n*.5+q*q*.5); }
typedef struct direction_case { const char *prefix; double x,y; } direction_case;
static const direction_case directions[] = {
    {"",0,1},{"to top,",0,-1},{"to right,",1,0},{"to bottom,",0,1},{"to left,",-1,0},
    {"to top right,",1,-2},{"to right bottom,",1,2},{"to bottom left,",-1,2},{"to left top,",-1,-2},
    {"0,",0,-1},{"90deg,",1,0},{"-270deg,",1,0},{"100grad,",1,0},{".25turn,",1,0},
    {"1.5707963267948966rad,",1,0},{"90e0DEG,",1,0},{"-90deg,",-1,0},{"450deg,",1,0},
    {"calc(45deg + .125turn),",1,0},{"min(100grad,.5turn),",1,0},{"max(-90deg,-.5turn),",-1,0},
    {"clamp(0deg,.5turn,100grad),",1,0},{"clamp(none,100grad,none),",1,0},
    {"calc(30deg),",1,-1.7320508075688772},{"calc(0deg),",0,-1}
};
typedef struct fixup_case { const char *text; unsigned count; double offsets[4]; } fixup_case;
static const fixup_case fixups[] = {
    {"red,blue",2,{0,1}},{"red 40%,white,black,blue",4,{.4,.6,.8,1}},
    {"red -50%,white,blue",3,{-.5,.25,1}},{"red -50px,white,blue",3,{-.25,.375,1}},
    {"red 20px,white 0px,blue 40px",3,{.1,.1,.2}},
    {"red,white -50%,black 150%,blue",4,{0,0,1.5,1.5}},
    {"red 50%,white,blue 20%",3,{.5,.5,.5}},
    {"red,white calc(100% - 40px),blue",3,{0,.8,1}},
    {"red 0% 20%,blue 80% 100%",4,{0,.2,.8,1}}
};
suite("CSS linear gradient declarations and used stop preparation") {
    static tstr text;
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; tstr_free(text); text = NULL; }
    for (unsigned i = 0; i < sizeof(directions)/sizeof(*directions); ++i) {
    it("resolves default/side/corner/angle direction in a nonsquare box case=%u",i) {
        text = tstr_format("LINEAR-GRADIENT({}red,blue)",directions[i].prefix); check_not_null(text); unsigned index = UINT_MAX; check_equal(gty_svg_css_linear_parse(owner,tstr_to_v(text),&index),GTY_OK); check_equal(index,0u); gty_svg_linear_stop scratch[GTY_SVG_STOPS]; gty_svg_linear out; gty_svg_paint current = {.kind = GTY_SVG_CURRENT,.alpha = 1.}; check_equal(gty_svg_css_linear_prepare(owner,index,200.,100.,current,scratch,&out),GTY_OK); double length = hypot(directions[i].x,directions[i].y); check_within(out.x,directions[i].x/length,1e-15); check_within(out.y,directions[i].y/length,1e-15); check_true(out.stops == scratch); check_equal(out.count,2u); check_false(out.repeat);
    }
    }
    for (unsigned i = 0; i < sizeof(fixups)/sizeof(*fixups); ++i) {
    it("applies default/monotone/omitted-run and double-position stop fixup in order case=%u",i) {
        text = tstr_format("linear-gradient(90deg,{})",fixups[i].text); check_not_null(text); unsigned index; check_equal(gty_svg_css_linear_parse(owner,tstr_to_v(text),&index),GTY_OK); gty_svg_linear_stop scratch[GTY_SVG_STOPS]; gty_svg_linear out; gty_svg_paint current = {.kind = GTY_SVG_CURRENT,.alpha = 1.}; check_equal(gty_svg_css_linear_prepare(owner,index,200.,100.,current,scratch,&out),GTY_OK); check_equal(out.count,fixups[i].count); for (unsigned j = 0; j < out.count; ++j) check_within(out.stops[j].offset,fixups[i].offsets[j],1e-15);
    }
    }
    for (unsigned width = 0; width < 2u; ++width) {
    it("re-resolves typed stop positions and their ordering against each actual gradient line width=%u",width) {
        unsigned index; check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(90deg,red calc(50% - 10px),blue max(50%,80px))"),&index),GTY_OK); gty_svg_linear_stop scratch[GTY_SVG_STOPS]; gty_svg_linear out; gty_svg_paint current = {.kind = GTY_SVG_CURRENT,.alpha = 1.}; check_equal(gty_svg_css_linear_prepare(owner,index,width ? 200. : 100.,50.,current,scratch,&out),GTY_OK); check_equal(out.stops[0].offset,width ? .45 : .4); check_equal(out.stops[1].offset,width ? .5 : .8);
    }
    }
    it("binds currentColor at use without mutating the immutable declaration or prior prepared colors") {
        unsigned index; check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(currentColor,rgba(255,0,0,.5))"),&index),GTY_OK); gty_svg_linear_stop a[GTY_SVG_STOPS],b[GTY_SVG_STOPS]; gty_svg_linear first,second; gty_svg_paint current = {.kind = GTY_SVG_CURRENT,.alpha = 1.}; check_equal(gty_svg_css_linear_prepare(owner,index,100.,100.,current,a,&first),GTY_OK); current = (gty_svg_paint){.kind = GTY_SVG_FIXED,.rgb = {.2,.4,.6},.alpha = .25}; check_equal(gty_svg_css_linear_prepare(owner,index,100.,100.,current,b,&second),GTY_OK); check_equal(first.stops[0].color.foreground,1.); check_equal(first.stops[0].color.alpha,1.); check_equal(second.stops[0].color.foreground,0.); check_equal(second.stops[0].color.rgb[0],.2); check_equal(second.stops[0].color.alpha,.25); check_equal(second.stops[1].color.rgb[0],1.); check_equal(second.stops[1].color.alpha,.5); check_equal(owner->css_stops[0].color.kind,GTY_SVG_CURRENT);
    }
    static const char *bad_angles[] = {"calc(0)","calc(0 + 90deg)","calc(90deg/0)","calc(90deg*1deg)","calc(90deg/1deg)","min(90deg,0%)","max(90deg,1px)","clamp(0,90deg,none)","calc(var(--angle))","calc(90deg+90deg)","calc(90deg) extra"};
    for (unsigned i = 0; i < sizeof(bad_angles)/sizeof(*bad_angles); ++i) {
    it("rejects invalid gradient angle expressions without publishing sources stops or corrupting old math case=%u",i) {
        gty_svg_tile_length prior; check_equal(gty_svg_math_length(owner,vstr_from_cstr("calc(50% + 1px)"),&prior),GTY_OK); unsigned checkpoint = owner->math_count,index = 1234u; text = tstr_format("linear-gradient({},red calc(25% + 1px),blue)",bad_angles[i]); check_not_null(text); check_equal(gty_svg_css_linear_parse(owner,tstr_to_v(text),&index),GTY_INVALID_DATA); check_equal(index,1234u); check_equal(owner->css_linear_count,0u); check_equal(owner->css_stop_count,0u); check_equal(owner->math_count,checkpoint); double result; check_equal(gty_svg_math_evaluate(owner,prior.math,8.,&result),GTY_OK); check_equal(result,5.);
    }
    }
    static const char *hinted[] = {"red,25%,blue","red,50%,blue","red,0%,blue","red,100%,blue","red 60%,20%,blue","red,75%,blue 50%,white","red,white,25%,blue","red,25%,blue,75%,white","red 0% 20%,40%,blue 80% 100%","red,calc(10% + 30px),blue"};
    for (unsigned i = 0; i < sizeof(hinted)/sizeof(*hinted); ++i) {
    it("fixes hints together with omitted and double-position stops before preparing power intervals case=%u",i) {
        static const unsigned counts[] = {2,2,2,2,2,3,3,3,4,2},intervals[] = {0,0,0,0,0,0,1,0,1,0};
        static const double powers[] = {.5,1,0,-1,0,-1,.35620718710802218,1,.6309297535714574,.5};
        text = tstr_format("linear-gradient(90deg,{})",hinted[i]); check_not_null(text); unsigned index; check_equal(gty_svg_css_linear_parse(owner,tstr_to_v(text),&index),GTY_OK);
        gty_svg_linear_stop scratch[GTY_SVG_STOPS]; gty_svg_linear out; gty_svg_paint current = {.kind = GTY_SVG_CURRENT,.alpha = 1.}; check_equal(gty_svg_css_linear_prepare(owner,index,200.,100.,current,scratch,&out),GTY_OK); check_equal(out.count,counts[i]); check_true(out.stops[intervals[i]].hinted); check_within(out.stops[intervals[i]].power,powers[i],1e-14); check_false(out.stops[out.count-1u].hinted);
        if (i == 5u) { check_equal(out.stops[1].offset,.75); check_equal(out.stops[2].offset,1.); } if (i == 6u) check_equal(out.stops[1].offset,.125); if (i == 7u) { check_equal(out.stops[1].offset,.5); check_true(out.stops[1].hinted); check_equal(out.stops[1].power,1.); }
        if (i == 9u) { check_equal(gty_svg_css_linear_prepare(owner,index,100.,100.,current,scratch,&out),GTY_OK); check_within(out.stops[0].power,.7564707973660301,1e-14); }
    }
    }
    it("retains only stop bytecode beside a reduced constant angle and rolls back later stop failures") {
        unsigned index; check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(calc(45deg + .125turn),red calc(25% + 1px),blue)"),&index),GTY_OK); check_equal(owner->css_linear[0].angle,90.); check_equal(owner->math_count,3u); unsigned original = index; check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(clamp(none,90deg,none),red calc(10% + 1px),blue calc(1px/0))"),&index),GTY_INVALID_DATA); check_equal(index,original); check_equal(owner->math_count,3u); check_equal(owner->css_linear_count,1u); check_equal(owner->css_stop_count,2u);
    }
    it("resolves CPAL color stops through the same document color boundary") {
        FT_Color palette[] = {{30u,20u,10u,128u}}; owner->palette = palette; owner->palette_entries = 1u; unsigned index; check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(var(--color0),white)"),&index),GTY_OK); gty_svg_paint p = owner->css_stops[0].color; check_equal(p.kind,GTY_SVG_FIXED); check_equal(p.rgb[0],10./255.); check_equal(p.rgb[1],20./255.); check_equal(p.rgb[2],30./255.); check_equal(p.alpha,128./255.); unsigned before = owner->css_linear_count; check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(var(--color1),white)"),&index),GTY_INVALID_DATA); check_equal(owner->css_linear_count,before);
    }
static const char *invalid[] = {"linear-gradient()","linear-gradient(red)","linear-gradient(red 0% 100%)","linear-gradient(red,)","linear-gradient(,red,blue)","linear-gradient(90,red,blue)","linear-gradient(1.deg,red,blue)","linear-gradient(to,red,blue)","linear-gradient(to center,red,blue)","linear-gradient(to left right,red,blue)","linear-gradient(to top bottom,red,blue)","linear-gradient(to left top right,red,blue)","linear-gradient(red,50%,75%,blue)","linear-gradient(in oklab,red,blue)","linear-gradient(none,red)","linear-gradient(context-fill,red)","linear-gradient(red auto,blue)","linear-gradient(red calc(10% + 1px),unknown)","linear-gradient(red 0% 1% 2%,blue)","linear-gradient(red calc(1px/0),blue)","linear-gradient(red var(--x),blue)","linear-gradient(red,blue))","linear-gradient(red,rgb(1,2,3)","linear-gradient(red,var(--color0,red))","radial-gradient(red,blue)","linear-gradient(25%,red,blue)","linear-gradient(red,25%)","linear-gradient(red,25%,50%,blue)","linear-gradient(red,calc(90deg),blue)","linear-gradient(red,25% 30%,blue)","linear-gradient(red,calc(1px/0),blue)"};
    for (unsigned i = 0; i < sizeof(invalid)/sizeof(*invalid); ++i) {
    it("rejects invalid or unadmitted declaration syntax without committing any pool or output case=%u",i) {
        unsigned index = 1234u; check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr(invalid[i]),&index),GTY_INVALID_DATA); check_equal(index,1234u); check_equal(owner->css_linear_count,0u); check_equal(owner->css_stop_count,0u); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned double_stop = 0; double_stop < 2u; ++double_stop) for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds expanded stops at64 while requiring two syntactic colors double_stop=%u excess=%u",double_stop,excess) {
        text = tstr_dup("linear-gradient("); check_not_null(text); for (unsigned i = 0; i < (double_stop ? 32u : 64u); ++i) { text = tstr_append_format(text,"{}{}",i ? "," : "",double_stop ? "red 0% 100%" : "red"); check_not_null(text); } if (excess) { text = tstr_cat(text,",blue"); check_not_null(text); } text = tstr_cat(text,")"); check_not_null(text); unsigned index = 1234u; check_equal(gty_svg_css_linear_parse(owner,tstr_to_v(text),&index),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(owner->css_stop_count,excess ? 0u : 64u); check_equal(index,excess ? 1234u : 0u);
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("charges hint records against the same bounded stop pool and rejects overflow atomically excess=%u",excess) {
        text = tstr_dup("linear-gradient(red"); check_not_null(text); for (unsigned i = 0; i < 31u; ++i) { text = tstr_cat(text,",calc(25% + 1px),blue"); check_not_null(text); } text = tstr_cat(text,excess ? ",25%,white)" : ",white)"); check_not_null(text); unsigned index = 1234u; check_equal(gty_svg_css_linear_parse(owner,tstr_to_v(text),&index),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(index,excess ? 1234u : 0u); check_equal(owner->css_stop_count,excess ? 0u : 64u); check_equal(owner->math_count,excess ? 0u : 93u);
    }
    }
    it("admits the exact aggregate stop pool and preserves prior declarations on one-more rejection") {
        unsigned first,last; check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(red,blue)"),&first),GTY_OK); last = first;
        for (unsigned i = 1; i < GTY_SVG_CSS_STOPS/2u; ++i) check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(red,blue)"),&last),GTY_OK);
        unsigned original = last; check_equal(owner->css_stop_count,(unsigned)GTY_SVG_CSS_STOPS); check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(red,blue)"),&last),GTY_CAPACITY_EXCEEDED); check_equal(last,original); check_equal(owner->css_linear_count,(unsigned)GTY_SVG_CSS_STOPS/2u); gty_svg_linear_stop scratch[GTY_SVG_STOPS]; gty_svg_linear out; gty_svg_paint current = {.kind = GTY_SVG_CURRENT,.alpha = 1.}; check_equal(gty_svg_css_linear_prepare(owner,first,2.,2.,current,scratch,&out),GTY_OK); check_equal(out.stops[0].color.rgb[0],1.); check_equal(out.stops[1].color.rgb[2],1.);
    }
    it("fails a full declaration record pool before publishing stops") {
        owner->css_linear_count = GTY_SVG_CSS_GRADIENTS; unsigned index = 1234u; check_equal(gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(red,blue)"),&index),GTY_CAPACITY_EXCEEDED); check_equal(index,1234u); check_equal(owner->css_stop_count,0u);
    }
    for (unsigned budget = 0; budget < 3u; ++budget) {
    it("admits exact parse/prepare work and rejects one less without publication budget=%u",budget) {
        uint64_t used = 0u; for (unsigned run = 0; run < 3u; ++run) {
            owner->work_left = owner->glyph_work = UINT64_MAX; owner->css_linear_count = owner->css_stop_count = owner->math_count = 0u; if (!budget && run) owner->work_left = used-(run == 2u ? 1u : 0u); unsigned index = 1234u; uint64_t before = owner->work_left; gty_status status = gty_svg_css_linear_parse(owner,vstr_from_cstr("linear-gradient(90deg,red calc(10% + 1px),calc(25% + 1px),currentColor)"),&index);
            if (!budget) { check_equal(status,run == 2u ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (!run) used = before-owner->work_left; else if (run == 1u) check_equal(owner->work_left,UINT64_C(0)); else { check_equal(index,1234u); check_equal(owner->math_count,0u); check_equal(owner->css_linear_count,0u); } }
            else { check_equal(status,GTY_OK); if (run) { if (budget == 1u) owner->glyph_work = used-(run == 2u ? 1u : 0u); else owner->work_left = used-(run == 2u ? 1u : 0u); } gty_svg_linear_stop scratch[GTY_SVG_STOPS]; gty_svg_linear out,original; memset(&out,0x5a,sizeof(out)); memcpy(&original,&out,sizeof(out)); gty_svg_paint current = {.kind = GTY_SVG_CURRENT,.alpha = 1.}; before = budget == 1u ? owner->glyph_work : owner->work_left;
                check_equal(gty_svg_css_linear_prepare(owner,index,200.,100.,current,scratch,&out),run == 2u ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (!run) used = before-(budget == 1u ? owner->glyph_work : owner->work_left); else if (run == 1u) check_equal(budget == 1u ? owner->glyph_work : owner->work_left,UINT64_C(0)); else check_equal(&out,&original,sizeof(out)); }
        }
    }
    }
}
suite("private CSS linear gradient area integration") {
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; pixels = reserved = 0u; }
    after_each() { release(); check_equal(owner->temp_bytes,reserved); free(owner); owner = NULL; }
    for (unsigned sizing = 0; sizing < 3u; ++sizing) for (unsigned form = 0; form < 5u; ++form) {
    it("resolves gradients without an invented intrinsic aspect ratio sizing=%u form=%u",sizing,form) {
        gty_svg_tile_style s = {0}; s.sizing = sizing;
        if (!sizing && form == 1u) s.size[0] = (gty_svg_tile_length){.value = 6, .unit = GTY_SVG_TILE_LENGTH}; if (!sizing && form == 2u) s.size[1] = (gty_svg_tile_length){.value = 2, .unit = GTY_SVG_TILE_LENGTH};
        if (!sizing && form == 3u) { s.size[0] = (gty_svg_tile_length){.value = .5, .unit = GTY_SVG_TILE_PERCENT}; s.size[1] = (gty_svg_tile_length){.value = .25, .unit = GTY_SVG_TILE_PERCENT}; }
        if (!sizing && form == 4u) { gty_svg_tile_size parsed; check_equal(gty_svg_tile_parse_size(owner,vstr_from_cstr("calc(50% + 1px)"),&parsed),GTY_OK); memcpy(s.size,parsed.axis,sizeof(s.size)); }
        s.position[0].fraction = .5; s.position[1].fraction = 1.; gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(10,20,12,10),&t),GTY_OK);
        double width = sizing ? 12. : form == 1u || form == 3u ? 6. : form == 4u ? 7. : 12.,height = sizing ? 10. : form == 2u ? 2. : form == 3u ? 2.5 : 10.; check_equal(t.axis[0].extent,width); check_equal(t.axis[1].extent,height); check_equal(t.axis[0].origin,10.+(12.-width)*.5); check_equal(t.axis[1].origin,30.-height);
    }
    }
    for (unsigned axis = 0; axis < 2u; ++axis) {
    it("does not restore an absent ratio into the other auto dimension after round axis=%u",axis) {
        gty_svg_tile_style s = {0}; s.size[axis] = (gty_svg_tile_length){.value = 3, .unit = GTY_SVG_TILE_LENGTH}; s.repeat[axis] = GTY_SVG_TILE_ROUND; gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,11,9),&t),GTY_OK); check_equal(t.axis[axis].extent,axis ? 3. : 11./4.); check_equal(t.axis[1u-axis].extent,axis ? 11. : 9.);
    }
    }
    for (unsigned sizing = 0; sizing < 3u; ++sizing) for (unsigned dimension = 0; dimension < 2u; ++dimension) {
    it("preserves specified empty auto/contain/cover gradient dimensions sizing=%u dimension=%u",sizing,dimension) {
        gty_svg_tile_style s = {0}; s.sizing = sizing; gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,dimension ? 8 : 0,dimension ? 0 : 8),&t),GTY_OK); check_true(t.empty); check_equal(t.axis[dimension].extent,0.); check_equal(t.axis[1u-dimension].extent,8.);
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) for (unsigned rotation = 0; rotation < 4u; ++rotation) for (unsigned reflection = 0; reflection < 2u; ++reflection) for (unsigned translation = 0; translation < 3u; ++translation) {
    it("integrates premultiplied and dynamic linear paint against rational affine triangle areas kind=%u rotation=%u reflection=%u translation=%u",kind,rotation,reflection,translation) {
        static const gty_svg_matrix rotations[] = {{1,0,0,1,0,0},{0,-1,1,0,2,0},{-1,0,0,-1,2,2},{0,1,-1,0,0,2}}; static const int offsets[][2] = {{0,0},{32760,-32760},{-32760,32760}}; const gty_svg_matrix base = {1,1,0,1,-1,0},mirror = {-1,0,0,1,2,0}; gty_svg_matrix m = base; if (reflection) check_equal(gty_svg_multiply(mirror,m,&m),GTY_OK); check_equal(gty_svg_multiply(rotations[rotation],m,&m),GTY_OK); m.dx += offsets[translation][0]; m.dy += offsets[translation][1];
        gty_svg_linear_stop stops[2] = {{.offset = 0},{.offset = 1}}; stops[0].color = color(kind != 1u ? 1. : 0.,0,0,0,kind == 2u ? 1. : 0.); stops[1].color = color(0,0,kind == 0u ? 1. : 0.,kind ? 1. : 0.,1.); gty_svg_linear g = {1,0,stops,2u,false}; gty_svg_tile_style s = style(2,2,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,2),&t),GTY_OK); check_equal(raster(&t,&g,m,NULL,offsets[translation][0],offsets[translation][1],2u,2u),GTY_OK);
        static const double area[] = {1,.5,.5,1},parameter[] = {.5,5./12.,1./12.,.5};
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { unsigned sx = x,sy = y; if (rotation == 1u) { sx = y; sy = 1u-x; } else if (rotation == 2u) { sx = 1u-x; sy = 1u-y; } else if (rotation == 3u) { sx = 1u-y; sy = x; } if (reflection) sx = 1u-sx; unsigned at = sy*2u+sx; const float *p = paint+(y*2u+x)*SVG_CHANNELS; double fixed = kind == 2u ? area[at]-parameter[at] : kind == 0u ? parameter[at] : 0.; check_within((double)p[0],kind == 2u ? fixed : 0.,3e-8); check_equal(p[1],0.f); check_within((double)p[2],kind == 0u ? parameter[at] : 0.,3e-8); check_within((double)p[SVG_FIXED_WEIGHT],fixed,3e-8); check_within((double)p[SVG_FOREGROUND_WEIGHT],kind ? parameter[at] : 0.,3e-8); }
    }
    }
    for (unsigned curve = 0; curve < 7u; ++curve) for (unsigned reverse = 0; reverse < 2u; ++reverse) for (unsigned repeating = 0; repeating < 2u; ++repeating) {
    it("integrates hinted power curves and endpoint limits against independent cell primitives curve=%u reverse=%u repeat=%u",curve,reverse,repeating) {
        static const double powers[] = {.5,1,2,3,0,-1,1000}; double k = powers[curve];
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = repeating ? .25 : 1.}}; stops[0].hinted = true; stops[0].power = k; stops[0].color = color(1,0,0,0,.5); stops[1].color = color(0,0,0,1,1);
        gty_svg_linear g = {reverse ? -1. : 1.,0,stops,2u,repeating != 0u}; gty_svg_tile_style s = style(2,2,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,2),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,2u,2u),GTY_OK);
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { unsigned at = reverse ? 1u-x : x; double integral = k == -1. ? 0. : repeating ? 1./(k+1.) : 2.*(pow((at+1.)*.5,k+1.)-pow(at*.5,k+1.))/(k+1.); const float *p = paint+(y*2u+x)*SVG_CHANNELS; check_within((double)p[0],.5*(1.-integral),3e-8); check_within((double)p[SVG_FIXED_WEIGHT],.5*(1.-integral),3e-8); check_within((double)p[SVG_FOREGROUND_WEIGHT],integral,3e-8); }
    }
    }
    for (unsigned power = 2u; power <= 3u; ++power) for (unsigned sign = 0; sign < 4u; ++sign) {
    it("integrates oblique nonlinear hinted color with exact square moments power=%u sign=%u",power,sign) {
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = 1}}; stops[0].hinted = true; stops[0].power = power; stops[0].color = color(1,0,0,0,1); stops[1].color = color(0,0,0,1,1);
        gty_svg_linear g = {sign&1u ? -1. : 1.,sign&2u ? -1. : 1.,stops,2u,false}; gty_svg_tile_style s = style(2,2,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,2),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,2u,2u),GTY_OK);
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { unsigned a = sign&1u ? 1u-x : x,b = sign&2u ? 1u-y : y; double v = power == 2u ? a+b == 0u ? 7./96. : a+b == 2u ? 55./96. : 25./96. : a+b == 0u ? 3./128. : a+b == 2u ? 57./128. : 9./64.; const float *p = paint+(y*2u+x)*SVG_CHANNELS; check_within((double)p[0],1.-v,3e-8); check_within((double)p[SVG_FOREGROUND_WEIGHT],v,3e-8); }
    }
    }
    for (unsigned power = 2u; power <= 3u; ++power) for (unsigned rotation = 0; rotation < 4u; ++rotation) for (unsigned reflection = 0; reflection < 2u; ++reflection) for (unsigned translation = 0; translation < 3u; ++translation) {
    it("integrates hinted powers over affine triangle intersections and translated reflected tiles power=%u rotation=%u reflection=%u translation=%u",power,rotation,reflection,translation) {
        static const gty_svg_matrix rotations[] = {{1,0,0,1,0,0},{0,-1,1,0,2,0},{-1,0,0,-1,2,2},{0,1,-1,0,0,2}}; static const int offsets[][2] = {{0,0},{32760,-32760},{-32760,32760}}; const gty_svg_matrix base = {1,1,0,1,-1,0},mirror = {-1,0,0,1,2,0}; gty_svg_matrix m = base; if (reflection) check_equal(gty_svg_multiply(mirror,m,&m),GTY_OK); check_equal(gty_svg_multiply(rotations[rotation],m,&m),GTY_OK); m.dx += offsets[translation][0]; m.dy += offsets[translation][1];
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = 1}}; stops[0].hinted = true; stops[0].power = power; stops[0].color = color(1,0,0,0,.5); stops[1].color = color(0,0,0,1,1); gty_svg_linear g = {1,0,stops,2u,false}; gty_svg_tile_style s = style(2,2,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,2),&t),GTY_OK); check_equal(raster(&t,&g,m,NULL,offsets[translation][0],offsets[translation][1],2u,2u),GTY_OK);
        static const double areas[] = {1,.5,.5,1},second[] = {7./24.,17./48.,1./48.,7./24.},third[] = {3./16.,49./160.,1./160.,3./16.};
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { unsigned sx = x,sy = y; if (rotation == 1u) { sx = y; sy = 1u-x; } else if (rotation == 2u) { sx = 1u-x; sy = 1u-y; } else if (rotation == 3u) { sx = 1u-y; sy = x; } if (reflection) sx = 1u-sx; unsigned at = sy*2u+sx; double value = power == 2u ? second[at] : third[at]; const float *p = paint+(y*2u+x)*SVG_CHANNELS; check_within((double)p[0],.5*(areas[at]-value),3e-8); check_within((double)p[SVG_FOREGROUND_WEIGHT],value,3e-8); }
    }
    }
    for (unsigned curve = 0; curve < 4u; ++curve) {
    it("resolves narrow projected power intervals without subtracting nearly equal primitives curve=%u",curve) {
        static const double powers[] = {.001,.5,2,10000}; double k = powers[curve],n = 100000.; gty_svg_linear_stop stops[] = {{.offset = -n},{.offset = 1}}; stops[0].hinted = true; stops[0].power = k; stops[0].color = color(0,0,0,0,0); stops[1].color = color(0,0,0,1,1); gty_svg_linear g = {1,0,stops,2u,false}; gty_svg_tile_style s = style(1,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,1,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,1u,1u),GTY_OK); double expected = -expm1((k+1.)*log1p(-1./(n+1.)))*(n+1.)/(k+1.); check_within((double)paint[SVG_FOREGROUND_WEIGHT],expected,3e-8);
    }
    }
    for (unsigned band = 0; band < 4u; ++band) for (unsigned sign = 0; sign < 4u; ++sign) {
    it("clips nonbinary hinted intervals before nonlinear oblique integration band=%u sign=%u",band,sign) {
        static const double edges[][2] = {{.1,.7},{.3,.7},{-.1,.7},{.3,1.1}}; double a = edges[band][0],b = edges[band][1]; gty_svg_linear_stop stops[] = {{.offset = a},{.offset = b}}; stops[0].hinted = true; stops[0].power = 2.; stops[0].color = color(0,0,0,0,0); stops[1].color = color(0,0,0,1,1); gty_svg_linear g = {sign&1u ? -1. : 1.,sign&2u ? -1. : 1.,stops,2u,false}; gty_svg_tile_style s = style(1,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,1,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,1u,1u),GTY_OK);
        double expected = b < 1. ? 2.*(1.-b)*(1.-b) : 0.; for (unsigned half = 0; half < 2u; ++half) { double low = fmax(a,half ? .5 : 0.),high = fmin(b,half ? 1. : .5),v0 = low-a,v1 = high-a; if (high > low) { double cubes = (v1*v1*v1-v0*v0*v0)/3.,fourth = (v1*v1*v1*v1-v0*v0*v0*v0)/4.; expected += 4.*(half ? (1.-a)*cubes-fourth : fourth+a*cubes)/((b-a)*(b-a)); } } check_within((double)paint[SVG_FOREGROUND_WEIGHT],expected,3e-8);
    }
    }
    for (unsigned hard = 0; hard < 2u; ++hard) for (unsigned sign = 0; sign < 4u; ++sign) {
    it("clips oblique smooth/hard stop bands before area integration hard=%u sign=%u",hard,sign) {
        gty_svg_linear_stop stops[4] = {{.offset = 0},{.offset = .5},{.offset = .5},{.offset = 1}}; for (unsigned i = 0; i < 4u; ++i) stops[i].color = i < 2u ? color(1,0,0,0,1) : color(0,0,0,1,1);
        if (!hard) { stops[0].offset = .25; stops[0].color = color(0,0,0,0,0); stops[1] = (gty_svg_linear_stop){.offset = .75, .color = color(1,1,1,0,1)}; }
        gty_svg_linear g = {sign&1u ? -1. : 1.,sign&2u ? -1. : 1.,stops,hard ? 4u : 2u,false}; gty_svg_tile_style s = style(2,2,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,2),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,2u,2u),GTY_OK);
        static const double smooth[] = {1./12.,.5,.5,11./12.},edge[] = {0,.5,.5,1}; for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { unsigned at = (sign&2u ? 1u-y : y)*2u+(sign&1u ? 1u-x : x); double value = hard ? edge[at] : smooth[at]; const float *p = paint+(y*2u+x)*SVG_CHANNELS; check_within((double)p[0],hard ? 1.-value : value,3e-8); check_within((double)p[SVG_FIXED_WEIGHT],hard ? 1.-value : value,3e-8); check_within((double)p[SVG_FOREGROUND_WEIGHT],hard ? value : 0.,3e-8); }
    }
    }
    for (unsigned repeat = 0; repeat < 4u; ++repeat) for (unsigned reverse = 0; reverse < 2u; ++reverse) {
    it("integrates finite repeating gradients with tile repeat/space/round against independent antiderivatives repeat=%u reverse=%u",repeat,reverse) {
        gty_svg_linear_stop stops[] = {{.offset = .1},{.offset = .5}}; stops[0].color = color(1,0,0,0,0); stops[1].color = color(0,1,0,0,1); gty_svg_linear g = {reverse ? -1. : 1.,0,stops,2u,true}; gty_svg_tile_style s = style(1.,1.,repeat); s.position[0].fraction = .25; s.position[0].length = .13; gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,3.5,1),&t),GTY_OK); const gty_svg_tile_rect clip = {0,0,4,1}; check_equal(raster(&t,&g,gty_svg_identity(),&clip,0,0,4u,1u),GTY_OK);
        double extent = repeat == GTY_SVG_TILE_ROUND ? .875 : 1.,stride = repeat == GTY_SVG_TILE_SPACE ? 1.25 : extent,origin = repeat == GTY_SVG_TILE_SPACE ? 0. : (3.5-extent)*.25+.13;
        for (unsigned x = 0; x < 4u; ++x) { double expected = 0.; for (int i = repeat ? -10 : 0; i <= (repeat ? 10 : 0); ++i) { double begin = origin+i*stride,left = fmax((double)x,begin),right = fmin((double)x+1.,begin+extent); if (right > left) { double a = (left-begin)/extent,b = (right-begin)/extent; expected += extent*(reverse ? primitive(1.-a,.1,.4)-primitive(1.-b,.1,.4) : primitive(b,.1,.4)-primitive(a,.1,.4)); } } const float *p = paint+x*SVG_CHANNELS; check_within((double)p[1],expected,3e-8); check_within((double)p[SVG_FIXED_WEIGHT],expected,3e-8); check_equal(p[0],0.f); check_equal(p[2],0.f); }
    }
    }
    for (unsigned transform = 0; transform < 4u; ++transform) for (unsigned size = 0; size < 3u; ++size) for (unsigned translated = 0; translated < 3u; ++translated) {
    it("retains complete opaque coverage across fractional affine repeat seams and translated user coordinates transform=%u size=%u translated=%u",transform,size,translated) {
        static const gty_svg_matrix maps[] = {{1.25,.3,-.2,.85,.123,-.387},{.71,-.43,.59,.83,-.031,.147},{-1.17,.29,.37,.93,.193,-.217},{.04,.007,-.003,.03,.173,.119}}; static const double sizes[] = {.125,.7,1.3}; static const int offsets[][2] = {{0,0},{32760,-32760},{-32760,32760}};
        gty_svg_tile_style s = style(sizes[size],sizes[2u-size],GTY_SVG_TILE_REPEAT); s.position[0].length = .13; s.position[1].length = -.27; gty_svg_tiles t; int tx = offsets[translated][0],ty = offsets[translated][1]; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(tx,ty,10,10),&t),GTY_OK); gty_svg_matrix m = maps[transform]; m.dx -= m.xx*tx+m.xy*ty; m.dy -= m.yx*tx+m.yy*ty;
        gty_svg_linear_stop stops[] = {{.offset = .15},{.offset = .5},{.offset = .5},{.offset = .85}}; stops[0].color = stops[1].color = color(1,0,0,0,1); stops[2].color = stops[3].color = color(0,0,0,1,1); gty_svg_linear g = {1,1,stops,4u,false}; check_equal(raster(&t,&g,m,NULL,0,0,2u,2u),GTY_OK);
        for (unsigned i = 0; i < 4u; ++i) { const float *p = paint+i*SVG_CHANNELS; check_within((double)p[SVG_FIXED_WEIGHT]+p[SVG_FOREGROUND_WEIGHT],1.,9e-8); check_equal(p[0],p[SVG_FIXED_WEIGHT]); check_equal(p[1],0.f); check_equal(p[2],0.f); }
    }
    }
    for (unsigned rotated = 0; rotated < 2u; ++rotated) {
    it("rejects extreme affine tiling when tile/stop visits exceed the existing item budget rotated=%u",rotated) {
        gty_svg_linear_stop stops[] = {{.offset = .15},{.offset = .5},{.offset = .5},{.offset = .85}}; stops[0].color = stops[1].color = color(1,0,0,0,1); stops[2].color = stops[3].color = color(0,0,0,1,1); gty_svg_linear g = {1,1,stops,4u,false}; gty_svg_tile_style s = style(rotated ? 1.3 : .125,rotated ? .125 : 1.3,GTY_SVG_TILE_REPEAT); s.position[0].length = .13; s.position[1].length = -.27; gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,10,10),&t),GTY_OK); const gty_svg_matrix m = {.02,.007,-.003,.015,.173,.119}; check_equal(raster(&t,&g,m,NULL,0,0,2u,2u),GTY_CAPACITY_EXCEEDED); check_null(paint); check_greater(UINT64_MAX-owner->glyph_work,(uint64_t)GTY_SVG_TILE_ITEM_LIMIT*16u);
    }
    }
    for (unsigned repeat = 0; repeat < 2u; ++repeat) {
    it("integrates the maximum64 resolved stops without dark seams or a point-sampled replacement repeat=%u",repeat) {
        gty_svg_linear_stop stops[GTY_SVG_STOPS]; for (unsigned i = 0; i < GTY_SVG_STOPS; ++i) { double t = (double)i/(GTY_SVG_STOPS-1u); stops[i] = (gty_svg_linear_stop){.offset = t*(repeat ? .125 : 1.), .color = color(t,0,0,0,1)}; }
        gty_svg_linear g = {1,0,stops,GTY_SVG_STOPS,repeat != 0u}; gty_svg_tile_style s = style(2,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,2u,1u),GTY_OK); for (unsigned i = 0; i < 2u; ++i) { check_within((double)paint[i*SVG_CHANNELS],repeat ? .5 : i ? .75 : .25,3e-8); check_equal(paint[i*SVG_CHANNELS+SVG_FIXED_WEIGHT],1.f); }
    }
    }
    it("clips painting geometry before integrating fractional gradient coverage") {
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = 1}}; stops[0].color = color(1,0,0,0,1); stops[1].color = color(0,0,0,1,1); gty_svg_linear g = {1,0,stops,2u,false}; gty_svg_tile_style s = style(2,2,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,2),&t),GTY_OK); const gty_svg_tile_rect clip = {.5,.5,1,1}; check_equal(raster(&t,&g,gty_svg_identity(),&clip,0,0,2u,2u),GTY_OK); for (unsigned i = 0; i < 4u; ++i) { const float *p = paint+i*SVG_CHANNELS; check_within((double)p[SVG_FOREGROUND_WEIGHT],i%2u ? 5./32. : 3./32.,3e-8); check_within((double)p[SVG_FIXED_WEIGHT],i%2u ? 3./32. : 5./32.,3e-8); }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("extends endpoint colors from stops outside the gradient box without normalizing their offsets kind=%u",kind) {
        gty_svg_linear_stop stops[] = {{.offset = kind == 2u ? 2. : -1.},{.offset = kind == 0u ? 2. : kind == 2u ? 2. : -1.}}; stops[0].color = color(1,0,0,0,0); stops[1].color = color(0,1,0,0,1); gty_svg_linear g = {1,0,stops,2u,false}; gty_svg_tile_style s = style(2,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,2u,1u),GTY_OK); for (unsigned i = 0; i < 2u; ++i) { double expected = kind == 1u ? 1. : kind == 2u ? 0. : i ? 7./12. : 5./12.; check_within((double)paint[i*SVG_CHANNELS+1u],expected,3e-8); check_within((double)paint[i*SVG_CHANNELS+SVG_FIXED_WEIGHT],expected,3e-8); }
    }
    }
    for (unsigned kind = 0; kind < 2u; ++kind) {
    it("retains zero coverage for empty gradient layout or empty painting geometry kind=%u",kind) {
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = 1}}; stops[0].color = stops[1].color = color(1,1,1,0,1); gty_svg_linear g = {1,1,stops,2u,false}; gty_svg_tile_style s = {0}; gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,kind ? 2 : 0,2),&t),GTY_OK); const gty_svg_tile_rect clip = {1,0,0,2}; check_equal(raster(&t,&g,gty_svg_identity(),kind ? &clip : NULL,0,0,2u,2u),GTY_OK); for (unsigned i = 0; i < 4u*SVG_CHANNELS; ++i) check_equal(paint[i],0.f);
    }
    }
    it("integrates a tiny nonzero period and its partial last cycle without replacing it by the whole-period mean") {
        const double period = .000011; gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = period}}; stops[0].color = color(1,0,0,0,0); stops[1].color = color(0,0,0,1,1); gty_svg_linear g = {1,0,stops,2u,true}; gty_svg_tile_style s = style(1,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,1,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,1u,1u),GTY_OK); double expected = primitive(1.,0.,period)-primitive(0.,0.,period); check_greater(fabs(expected-.5),1e-7); check_within((double)paint[SVG_FOREGROUND_WEIGHT],expected,3e-8); check_equal(paint[SVG_FIXED_WEIGHT],0.f);
    }
    for (unsigned axis = 0; axis < 3u; ++axis) {
    it("retains representable subpixel color near the starting corner of a large gradient axis=%u",axis) {
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = 1}}; stops[0].color = color(1,0,0,0,0); stops[1].color = color(0,0,0,1,1); gty_svg_linear g = {axis == 1u ? 0. : 1.,axis == 0u ? 0. : 1.,stops,2u,false}; gty_svg_tile_style s = style(1e12,1e12,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,1e12,1e12),&t),GTY_OK); const gty_svg_matrix m = {1e12,0,0,1e12,0,0}; check_equal(raster(&t,&g,m,NULL,0,0,1u,1u),GTY_OK); check_within((double)paint[SVG_FOREGROUND_WEIGHT],5e-25,3e-32); check_equal(paint[SVG_FIXED_WEIGHT],0.f); check_greater(paint[SVG_FOREGROUND_WEIGHT],0.f);
    }
    }
    for (unsigned dynamic = 0; dynamic < 2u; ++dynamic) {
    it("uses the specified equal-spacing premultiplied average only for an exactly zero repeating period dynamic=%u",dynamic) {
        gty_svg_linear_stop stops[] = {{.offset = .5},{.offset = .5},{.offset = .5}}; stops[0].color = color(1,0,0,0,1); stops[1].color = dynamic ? color(0,0,0,1,.5) : color(1,1,1,0,1); stops[2].color = color(0,0,1,0,dynamic ? 0. : 1.); gty_svg_linear g = {1,0,stops,3u,true}; gty_svg_tile_style s = style(2,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,2u,1u),GTY_OK);
        for (unsigned x = 0; x < 2u; ++x) { const float *p = paint+x*SVG_CHANNELS; check_equal(p[0],dynamic ? .25f : .75f); check_equal(p[1],dynamic ? 0.f : .5f); check_equal(p[2],dynamic ? 0.f : .75f); check_equal(p[SVG_FIXED_WEIGHT],dynamic ? .25f : 1.f); check_equal(p[SVG_FOREGROUND_WEIGHT],dynamic ? .25f : 0.f); }
    }
    }
    for (unsigned magic = 0; magic < 2u; ++magic) {
    it("projects directional gradients using physical tile aspect rather than normalized image pixels magic=%u",magic) {
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = 1}}; stops[0].color = color(0,0,1,0,0); stops[1].color = color(0,0,1,0,1); gty_svg_linear g = {1,magic ? 2. : 1.,stops,2u,false}; gty_svg_tile_style s = style(2,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,2u,1u),GTY_OK); for (unsigned x = 0; x < 2u; ++x) check_within((double)paint[x*SVG_CHANNELS+SVG_FIXED_WEIGHT],magic ? x ? .625 : .375 : x ? 2./3. : 1./3.,3e-8);
    }
    }
    for (unsigned repeat = 0; repeat < 2u; ++repeat) {
    it("distinguishes nonrepeating equal-position hard edges from repeating equal-position averages repeat=%u",repeat) {
        gty_svg_linear_stop stops[] = {{.offset = .5},{.offset = .5}}; stops[0].color = color(1,0,0,0,1); stops[1].color = color(0,0,0,1,1); gty_svg_linear g = {1,0,stops,2u,repeat != 0u}; gty_svg_tile_style s = style(2,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,2u,1u),GTY_OK); for (unsigned x = 0; x < 2u; ++x) { check_equal(paint[x*SVG_CHANNELS],repeat ? .5f : x ? 0.f : 1.f); check_equal(paint[x*SVG_CHANNELS+SVG_FOREGROUND_WEIGHT],repeat ? .5f : x ? 1.f : 0.f); }
    }
    }
    for (unsigned kind = 0; kind < 15u; ++kind) {
    it("rejects malformed resolved gradient sources without retaining output kind=%u",kind) {
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = 1}}; stops[0].color = stops[1].color = color(1,1,1,0,1); gty_svg_linear g = {1,0,stops,2u,false}; gty_status expected = GTY_INVALID_DATA;
        if (kind == 0u) g.count = 1u; if (kind == 1u) { g.count = GTY_SVG_STOPS+1u; expected = GTY_CAPACITY_EXCEEDED; } if (kind == 2u) g.stops = NULL; if (kind == 3u) g.x = 0.; if (kind == 4u) g.x = NAN; if (kind == 5u) stops[1].offset = -1.; if (kind == 6u) stops[1].offset = NAN; if (kind == 7u) stops[0].color.alpha = -1.; if (kind == 8u) stops[1].color.foreground = 1.1; if (kind == 9u) stops[1].color.rgb[0] = NAN; if (kind == 10u) stops[1].color.foreground = .5;
        if (kind == 11u) { stops[0].hinted = true; stops[0].power = NAN; } if (kind == 12u) { stops[0].hinted = true; stops[0].power = -2.; } if (kind == 13u) stops[1].hinted = true; if (kind == 14u) stops[0].power = .5;
        gty_svg_tile_style s = style(1,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,1,1),&t),GTY_OK); float *sentinel = (float *)(uintptr_t)0x1234u,*output = sentinel; check_equal(gty_svg_tiles_linear_raster(owner,&t,&g,gty_svg_identity(),NULL,0,0,1u,1u,&output),expected); check_true(output == sentinel); check_equal(owner->temp_bytes,(size_t)0u);
    }
    }
    it("charges all five output channels to temporary storage and releases a rejected allocation") {
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = 1}}; stops[0].color = stops[1].color = color(1,1,1,0,1); gty_svg_linear g = {1,0,stops,2u,false}; gty_svg_tile_style s = style(1,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,1,1),&t),GTY_OK); reserved = owner->temp_bytes = GTY_SVG_TEMP_BYTES-SVG_CHANNELS*sizeof(float)+1u; check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,1u,1u),GTY_CAPACITY_EXCEEDED); check_null(paint);
    }
    it("bounds period intersections independently of unlimited glyph and face work") {
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = 1e-6}}; stops[0].color = color(1,0,0,0,0); stops[1].color = color(0,1,0,0,1); gty_svg_linear g = {1,0,stops,2u,true}; gty_svg_tile_style s = style(1,1,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,1,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,1u,1u),GTY_CAPACITY_EXCEEDED); check_null(paint); check_equal(owner->temp_bytes,(size_t)0u); check_greater(UINT64_MAX-owner->glyph_work,(uint64_t)GTY_SVG_TILE_ITEM_LIMIT*64u); check_less(UINT64_MAX-owner->glyph_work,UINT64_C(1000000000));
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("rejects unresolved direction/area/period numeric domains without retained paint kind=%u",kind) {
        gty_svg_linear_stop stops[] = {{.offset = 0},{.offset = kind == 2u ? 1e-8 : 1.}}; stops[0].color = color(1,0,0,0,0); stops[1].color = color(0,0,0,1,1); gty_svg_linear g = {kind == 0u ? 1e-320 : 1.,kind == 0u ? 1e12 : 0.,stops,2u,kind == 2u}; gty_svg_tile_style s = style(kind == 1u ? 1e-300 : 1.,kind == 1u ? 1e-300 : 1.,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,1,1),&t),GTY_OK); check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,1u,1u),GTY_CAPACITY_EXCEEDED); check_null(paint); check_equal(owner->temp_bytes,(size_t)0u);
    }
    }
    for (unsigned budget = 0; budget < 2u; ++budget) {
    it("admits exact measured work and rejects one less without partial paint publication budget=%u",budget) {
        gty_svg_linear_stop stops[] = {{.offset = .25},{.offset = .75}}; stops[0].hinted = true; stops[0].power = .5; stops[0].color = color(0,0,1,0,0); stops[1].color = color(0,0,0,1,1); gty_svg_linear g = {1,1,stops,2u,false}; uint64_t used = 0u;
        for (unsigned run = 0; run < 3u; ++run) { owner->glyph_work = owner->work_left = UINT64_MAX; gty_svg_tile_style s = style(2,2,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout_gradient(owner,&s,rect(0,0,2,2),&t),GTY_OK); if (run) { if (budget) owner->work_left = used-(run == 2u ? 1u : 0u); else owner->glyph_work = used-(run == 2u ? 1u : 0u); } uint64_t before = budget ? owner->work_left : owner->glyph_work;
            check_equal(raster(&t,&g,gty_svg_identity(),NULL,0,0,2u,2u),run == 2u ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (!run) used = before-(budget ? owner->work_left : owner->glyph_work); else if (run == 1u) check_equal(budget ? owner->work_left : owner->glyph_work,UINT64_C(0)); else check_null(paint); release(); check_equal(owner->temp_bytes,(size_t)0u);
        }
    }
    }
}
