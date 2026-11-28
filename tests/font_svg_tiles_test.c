#include "../src/font/svg_tiles.h"
#include "../src/font/svg_css.h"
#include <tinytest.h>
#include <core/fmt.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>

static gty_svg_font *owner;
static float *coverage;
static size_t count,reserved;
static const uint8_t white[] = {255,255,255,255},corner[] = {255,0,0,0,0,255,0,0,0,0,255,0,255,255,255,255};
static gty_svg_tile_rect rect(double x,double y,double width,double height) { return (gty_svg_tile_rect){x,y,width,height}; }
static gty_svg_tile_style style(double width,double height,unsigned repeat) {
    gty_svg_tile_style s = {0}; s.size[0] = (gty_svg_tile_length){.value = width, .unit = GTY_SVG_TILE_LENGTH}; s.size[1] = (gty_svg_tile_length){.value = height, .unit = GTY_SVG_TILE_LENGTH}; s.repeat[0] = s.repeat[1] = repeat; return s;
}
static void release(void) { if (coverage) { free(coverage); owner->temp_bytes -= count*sizeof(float); coverage = NULL; } }
static gty_status raster(const gty_svg_tiles *tiles,const uint8_t *data,unsigned iw,unsigned ih,bool nearest,gty_svg_matrix m,const gty_svg_tile_rect *clip,int x,int y,unsigned width,unsigned height,bool alpha) {
    count = (size_t)width*height; const gty_svg_tile_image image = {vstr_from_buf((const char *)data,(size_t)iw*ih*4u),iw,ih,nearest}; return gty_svg_tiles_raster(owner,tiles,&image,m,clip,x,y,width,height,alpha,&coverage);
}
static double primitive(double x,bool nearest) { if (x < 0.) x = 0.; if (x > 2.) x = 2.; return nearest ? fmax(0.,x-1.) : x <= .5 ? 0. : x <= 1.5 ? .5*(x-.5)*(x-.5) : x-1.; }
typedef struct size_case { const char *text; double width,height; unsigned units[2],sizing; double resolved[2]; } size_case;
static const size_case size_cases[] = {
    {"auto",0,0,{0,0},0,{4,2}},{"auto auto",0,0,{0,0},0,{4,2}},
    {"6px",6,0,{1,0},0,{6,3}},{"auto 8px",0,8,{0,1},0,{16,8}},
    {"6px 8px",6,8,{1,1},0,{6,8}},{"50%",.5,0,{2,0},0,{6,3}},
    {"auto 25%",0,.25,{0,2},0,{5,2.5}},{"50% 25%",.5,.25,{2,2},0,{6,2.5}},
    {"0",0,0,{1,0},0,{0,0}},{"+0 -0",0,0,{1,1},0,{0,0}},
    {".5PX 2e0px",.5,2,{1,1},0,{.5,2}},{" CoNtAiN ",0,0,{0,0},1,{12,6}},
    {"COVER",0,0,{0,0},2,{20,10}},{"\t6px\f\r8px\n",6,8,{1,1},0,{6,8}}
};
typedef struct position_case { const char *text; double x,length_x,y,length_y; } position_case;
static const position_case position_cases[] = {
    {"left",0,0,.5,0},{"right",1,0,.5,0},{"top",.5,0,0,0},{"bottom",.5,0,1,0},{"center",.5,0,.5,0},
    {"25%",.25,0,.5,0},{"-2px",0,-2,.5,0},{"0",0,0,.5,0},
    {"center left",0,0,.5,0},{"top center",.5,0,0,0},{"bottom right",1,0,1,0},{"left top",0,0,0,0},
    {"center center",.5,0,.5,0},{"10px 20%",0,10,.2,0},{"right -10px",1,0,0,-10},
    {"50% bottom",.5,0,1,0},{"center 25%",.5,0,.25,0},{"-25% 150%",-.25,0,1.5,0},
    {"right 10px top",1,-10,0,0},{"top right 10px",1,-10,0,0},{"bottom 20% left",0,0,.8,0},
    {"left bottom 20%",0,0,.8,0},{"center bottom 20px",.5,0,1,-20},{"right 10px center",1,-10,.5,0},
    {"bottom -5px right -25%",1.25,0,1,5},{"left 25% top 10px",.25,0,0,10},
    {"TOP 10px RIGHT 25%",.75,0,0,10},{"left -2px top -5%",0,-2,-.05,0}
};
suite("private CSS mask layout item parsing") {
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; }
    for (unsigned i = 0; i < sizeof(size_cases)/sizeof(*size_cases); ++i) {
    it("parses size and resolves natural aspect against independent expected extents case=%u",i) {
        const size_case *c = size_cases+i; gty_svg_tile_size parsed; check_equal(gty_svg_tile_parse_size(owner,vstr_from_cstr(c->text),&parsed),GTY_OK); check_equal(parsed.axis[0].value,c->width); check_equal(parsed.axis[1].value,c->height); check_equal(parsed.axis[0].unit,c->units[0]); check_equal(parsed.axis[1].unit,c->units[1]); check_equal(parsed.sizing,c->sizing);
        gty_svg_tile_style s = {0}; s.sizing = parsed.sizing; memcpy(s.size,parsed.axis,sizeof(s.size)); gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,4u,2u,rect(0,0,12,10),&t),GTY_OK); check_equal(t.axis[0].extent,c->resolved[0]); check_equal(t.axis[1].extent,c->resolved[1]);
    }
    }
    for (unsigned i = 0; i < sizeof(position_cases)/sizeof(*position_cases); ++i) {
    it("parses one/two/reordered/edge-offset positions and resolves area-minus-image fractions case=%u",i) {
        const position_case *c = position_cases+i; gty_svg_tile_style s = style(4,2,GTY_SVG_TILE_NONE); check_equal(gty_svg_tile_parse_position(owner,vstr_from_cstr(c->text),s.position),GTY_OK); check_equal(s.position[0].fraction,c->x); check_equal(s.position[0].length,c->length_x); check_equal(s.position[1].fraction,c->y); check_equal(s.position[1].length,c->length_y);
        gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,4u,2u,rect(10,20,12,10),&t),GTY_OK); check_equal(t.axis[0].origin,10.+8.*c->x+c->length_x); check_equal(t.axis[1].origin,20.+8.*c->y+c->length_y);
    }
    }
    for (unsigned x = 0; x < 4u; ++x) for (unsigned y = 0; y < 4u; ++y) {
    it("keeps independent two-axis repeat modes x=%u y=%u",x,y) {
        static const char *words[] = {"no-repeat","repeat","space","round"}; tstr text = tstr_new(); check_not_null(text); text = tstr_append_format(text,"{} {}",words[x],words[y]); check_not_null(text);
        unsigned actual[2]; check_equal(gty_svg_tile_parse_repeat(tstr_to_v(text),actual),GTY_OK); check_equal(actual[0],x); check_equal(actual[1],y); tstr_free(text);
    }
    }
    for (unsigned i = 0; i < 6u; ++i) {
    it("expands single repeat keywords and aliases case=%u",i) {
        static const char *words[] = {"no-repeat","repeat","space","round","repeat-x","REPEAT-Y"}; unsigned actual[2]; check_equal(gty_svg_tile_parse_repeat(vstr_from_cstr(words[i]),actual),GTY_OK); check_equal(actual[0],i < 4u ? i : i == 4u ? 1u : 0u); check_equal(actual[1],i < 4u ? i : i == 5u ? 1u : 0u);
    }
    }
    for (unsigned kind = 0; kind < 7u; ++kind) for (unsigned clipping = 0; clipping < 2u; ++clipping) {
    it("maps reference box names and admits no-clip only for painting areas kind=%u clipping=%u",kind,clipping) {
        static const char *words[] = {"content-box","padding-box","BORDER-BOX","fill-box","stroke-box","view-box","no-clip"}; unsigned actual = 1234u; bool valid = clipping || kind < 6u; check_equal(gty_svg_tile_parse_box(vstr_from_cstr(words[kind]),clipping != 0u,&actual),valid ? GTY_OK : GTY_INVALID_DATA); check_equal(actual,valid ? kind : 1234u);
    }
    }
    for (unsigned i = 0; i < 21u; ++i) {
    it("rejects malformed or unadmitted size syntax without changing output case=%u",i) {
        static const char *bad[] = {""," ","auto auto auto","contain auto","auto cover","-1px","-1%","1","1.px","1.e2px","1 px","calc(1px + 1)","1em","auto,auto","inherit","initial","unset","\"auto\"","1e301px","10000001px","1e-301%"}; gty_svg_tile_size actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); check_equal(gty_svg_tile_parse_size(owner,vstr_from_cstr(bad[i]),&actual),i >= 18u ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_DATA); check_equal(&actual,&original,sizeof(actual));
    }
    }
    for (unsigned i = 0; i < 25u; ++i) {
    it("rejects invalid position axes/offset grammar without changing either output axis case=%u",i) {
        static const char *bad[] = {"","left right","top bottom","50% left","top 10px","10px left","center 10px top","left center 10px","left 1px right 2px","top 1px bottom 2px","left 1px 2px","10px top left","left top center","left 1px top 2px extra","left,top","inherit","initial","unset","1em","1.","right 1.px top","right calc(10px + 1) top","right 1e301px top","1e-301%","right 1e-300% top"}; gty_svg_tile_position actual[2],original[2]; memset(actual,0x5a,sizeof(actual)); memcpy(original,actual,sizeof(actual)); check_equal(gty_svg_tile_parse_position(owner,vstr_from_cstr(bad[i]),actual),i >= 22u ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_DATA); check_equal(actual,original,sizeof(actual));
    }
    }
    for (unsigned i = 0; i < 10u; ++i) {
    it("rejects invalid repeat syntax atomically case=%u",i) {
        static const char *bad[] = {"","repeat-x repeat","space repeat-y","repeat repeat round","repeat,space","none","inherit","initial","unset","\"repeat\""}; unsigned actual[2] = {1234u,5678u}; check_equal(gty_svg_tile_parse_repeat(vstr_from_cstr(bad[i]),actual),GTY_INVALID_DATA); check_equal(actual[0],1234u); check_equal(actual[1],5678u);
    }
    }
    for (unsigned i = 0; i < 6u; ++i) {
    it("rejects invalid or unsupported geometry box syntax atomically case=%u",i) {
        static const char *bad[] = {"","fill-box stroke-box","view-box,fill-box","inherit","none","margin-box"}; unsigned actual = 1234u; check_equal(gty_svg_tile_parse_box(vstr_from_cstr(bad[i]),true,&actual),GTY_INVALID_DATA); check_equal(actual,1234u);
    }
    }
    for (unsigned kind = 0; kind < 4u; ++kind) {
    it("bounds each private layout item's input before inspecting storage kind=%u",kind) {
        vstr oversized = vstr_from_buf("",GTY_SVG_XML+1u); gty_svg_tile_size size_value; gty_svg_tile_position position[2]; unsigned pair[2]; gty_status status = kind == 0u ? gty_svg_tile_parse_size(owner,oversized,&size_value) : kind == 1u ? gty_svg_tile_parse_position(owner,oversized,position) : kind == 2u ? gty_svg_tile_parse_repeat(oversized,pair) : gty_svg_tile_parse_box(oversized,true,pair); check_equal(status,GTY_CAPACITY_EXCEEDED);
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("bounds balanced function nesting before interpreting a layout value kind=%u",kind) {
        char nested[2u*(GTY_SVG_DEPTH+1u)+1u]; memset(nested,'(',GTY_SVG_DEPTH+1u); memset(nested+GTY_SVG_DEPTH+1u,')',GTY_SVG_DEPTH+1u); vstr input = vstr_from_buf(nested,sizeof(nested)-1u); gty_svg_tile_size size_value; gty_svg_tile_position position[2]; unsigned pair[2]; check_equal(kind == 0u ? gty_svg_tile_parse_size(owner,input,&size_value) : kind == 1u ? gty_svg_tile_parse_position(owner,input,position) : gty_svg_tile_parse_repeat(input,pair),GTY_CAPACITY_EXCEEDED);
    }
    }
    it("shares a balanced CSS scanner that preserves quoted data delimiters and escapes") {
        vstr input = vstr_from_cstr("url('data:image/png;x,\\'y') center, none"); vstr item; bool more; check_equal(gty_svg_css_take(&input,',',&item,&more),GTY_OK); check_true(more); check_true(vstr_eq(item,vstr_from_cstr("url('data:image/png;x,\\'y') center"))); check_true(vstr_eq(input,vstr_from_cstr("none"))); check_equal(gty_svg_css_take(&input,',',&item,&more),GTY_OK); check_false(more); check_true(vstr_eq(item,vstr_from_cstr("none"))); check_equal(input.len,(size_t)0u);
    }
    for (unsigned i = 0; i < 5u; ++i) {
    it("rejects unbalanced CSS scanner inputs without committing slices case=%u",i) {
        static const char *bad[] = {"url(a","a)","'unterminated","\"unterminated","'escape\\"}; vstr input = vstr_from_cstr(bad[i]),original = input,item = vstr_from_cstr("sentinel"); bool more = true; check_equal(gty_svg_css_take(&input,',',&item,&more),GTY_INVALID_DATA); check_true(vstr_eq(input,original)); check_true(vstr_eq(item,vstr_from_cstr("sentinel"))); check_true(more);
    }
    }
}
suite("private CSS mask image tile layout and area integration") {
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; reserved = count = 0u; }
    after_each() { release(); check_equal(owner->temp_bytes,reserved); free(owner); owner = NULL; }
    for (unsigned sizing = 0; sizing < 3u; ++sizing) for (unsigned mode = 0; mode < 5u; ++mode) {
    it("resolves natural/percentage/aspect/contain/cover sizing and position fractions sizing=%u mode=%u",sizing,mode) {
        gty_svg_tile_style s = {0}; s.sizing = sizing; if (!sizing && mode) { s.size[0] = (gty_svg_tile_length){.value = mode < 3u ? 6. : .5, .unit = mode < 3u ? GTY_SVG_TILE_LENGTH : GTY_SVG_TILE_PERCENT}; if (!(mode&1u)) s.size[1] = (gty_svg_tile_length){.value = mode == 2u ? 7. : .25, .unit = mode == 2u ? GTY_SVG_TILE_LENGTH : GTY_SVG_TILE_PERCENT}; }
        s.position[0] = (gty_svg_tile_position){.fraction = 1.25, .length = -2.}; s.position[1] = (gty_svg_tile_position){.fraction = -.25, .length = 3.}; gty_svg_tiles tiles; check_equal(gty_svg_tiles_layout(owner,&s,4u,2u,rect(10.,20.,12.,10.),&tiles),GTY_OK);
        double w = sizing == 1u ? 12. : sizing == 2u ? 20. : mode == 0u ? 4. : 6.,h = sizing == 1u ? 6. : sizing == 2u ? 10. : mode == 0u ? 2. : mode == 2u ? 7. : mode == 4u ? 2.5 : 3.; check_equal(tiles.axis[0].extent,w); check_equal(tiles.axis[1].extent,h); check_equal(tiles.axis[0].origin,10.+(12.-w)*1.25-2.); check_equal(tiles.axis[1].origin,20.+(10.-h)*-.25+3.); check_false(tiles.empty);
    }
    }
    for (unsigned rx = 0; rx < 4u; ++rx) for (unsigned ry = 0; ry < 4u; ++ry) {
    it("derives repeat/space/round intervals independently on both axes rx=%u ry=%u",rx,ry) {
        gty_svg_tile_style s = style(3.,2.,rx); s.repeat[1] = ry; s.position[0].fraction = .5; s.position[1].fraction = 1.; gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,3u,2u,rect(-10.,5.,11.,9.),&t),GTY_OK);
        double w = rx == GTY_SVG_TILE_ROUND ? 11./4. : 3.,h = ry == GTY_SVG_TILE_ROUND ? 9./5. : 2.; check_equal(t.axis[0].extent,w); check_equal(t.axis[1].extent,h); check_equal(t.axis[0].origin,rx == GTY_SVG_TILE_SPACE ? -10. : -10.+(11.-w)*.5); check_equal(t.axis[1].origin,ry == GTY_SVG_TILE_SPACE ? 5. : 5.+9.-h); check_equal(t.axis[0].stride,rx == GTY_SVG_TILE_SPACE ? 4. : rx ? w : 0.); check_equal(t.axis[1].stride,ry == GTY_SVG_TILE_SPACE ? 7./3. : ry ? h : 0.);
    }
    }
    for (unsigned axis = 0; axis < 2u; ++axis) for (unsigned other_auto = 0; other_auto < 2u; ++other_auto) {
    it("restores natural aspect only when the opposite dimension is auto after round axis=%u auto=%u",axis,other_auto) {
        gty_svg_tile_style s = style(3.,2.,GTY_SVG_TILE_NONE); s.repeat[axis] = GTY_SVG_TILE_ROUND; if (other_auto) s.size[1u-axis] = (gty_svg_tile_length){.value = 0., .unit = GTY_SVG_TILE_AUTO}; gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,3u,2u,rect(0.,0.,11.,9.),&t),GTY_OK);
        check_equal(t.axis[axis].extent,axis ? 9./5. : 11./4.); check_within(t.axis[1u-axis].extent,other_auto ? axis ? (9./5.)*1.5 : (11./4.)/1.5 : axis ? 3. : 2.,1e-14);
    }
    }
    for (unsigned kind = 0; kind < 4u; ++kind) {
    it("retains specified zero-size transparency and zero positioning extents without manufacturing intrinsic sizes kind=%u",kind) {
        gty_svg_tile_style s = {0}; if (kind == 0u) s.size[0] = (gty_svg_tile_length){.value = 0., .unit = GTY_SVG_TILE_LENGTH}; if (kind == 1u) s.sizing = GTY_SVG_TILE_CONTAIN; if (kind == 2u) s.size[0] = (gty_svg_tile_length){.value = .5, .unit = GTY_SVG_TILE_PERCENT}; gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,2u,1u,rect(0.,0.,0.,2.),&t),GTY_OK); check_equal(t.empty,kind != 3u); check_equal(raster(&t,white,1u,1u,false,gty_svg_identity(),NULL,0,0,2u,1u,true),GTY_OK); if (t.empty) { check_equal(coverage[0],0.f); check_equal(coverage[1],0.f); } else { check_equal(coverage[0],1.f); check_equal(coverage[1],1.f); }
    }
    }
    for (unsigned nearest = 0; nearest < 2u; ++nearest) for (unsigned alpha = 0; alpha < 2u; ++alpha) {
    it("integrates fractional bilinear/nearest source patches against independent separable primitives nearest=%u alpha=%u",nearest,alpha) {
        gty_svg_tile_style s = style(1.75,1.5,GTY_SVG_TILE_NONE); s.position[0].length = .125; s.position[1].length = .25; gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,2u,2u,rect(0.,0.,2.,2.),&t),GTY_OK); check_equal(raster(&t,corner,2u,2u,nearest != 0u,gty_svg_identity(),NULL,0,0,2u,2u,alpha != 0u),GTY_OK);
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { double ax = primitive(((double)x+1.-.125)*2./1.75,nearest != 0u)-primitive(((double)x-.125)*2./1.75,nearest != 0u),ay = primitive(((double)y+1.-.25)*2./1.5,nearest != 0u)-primitive(((double)y-.25)*2./1.5,nearest != 0u); check_within((double)coverage[y*2u+x],ax*ay*1.75*1.5/4.,3e-8); }
    }
    }
    for (unsigned rotation = 0; rotation < 4u; ++rotation) for (unsigned reflection = 0; reflection < 2u; ++reflection) for (unsigned translation = 0; translation < 3u; ++translation) {
    it("integrates affine bilinear triangles against rational analytic areas rotation=%u reflection=%u translation=%u",rotation,reflection,translation) {
        static const gty_svg_matrix rotations[] = {{1,0,0,1,0,0},{0,-1,1,0,2,0},{-1,0,0,-1,2,2},{0,1,-1,0,0,2}}; static const int offsets[][2] = {{0,0},{32760,-32760},{-32760,32760}}; const gty_svg_matrix base = {1,1,0,1,-1,0},mirror = {-1,0,0,1,2,0}; gty_svg_matrix m = base; if (reflection) check_equal(gty_svg_multiply(mirror,m,&m),GTY_OK); check_equal(gty_svg_multiply(rotations[rotation],m,&m),GTY_OK); m.dx += offsets[translation][0]; m.dy += offsets[translation][1];
        gty_svg_tile_style s = style(2.,2.,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,2u,2u,rect(0.,0.,2.,2.),&t),GTY_OK); const gty_svg_tile_rect clip = {.5,.5,1.,1.}; check_equal(raster(&t,corner,2u,2u,false,m,&clip,offsets[translation][0],offsets[translation][1],2u,2u,true),GTY_OK);
        static const double expected[] = {11./384.,13./384.,5./384.,67./384.}; for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { unsigned sx = x,sy = y; if (rotation == 1u) { sx = y; sy = 1u-x; } else if (rotation == 2u) { sx = 1u-x; sy = 1u-y; } else if (rotation == 3u) { sx = 1u-y; sy = x; } if (reflection) sx = 1u-sx; check_within((double)coverage[y*2u+x],expected[sy*2u+sx],3e-8); }
    }
    }
    for (unsigned mode = 0; mode < 5u; ++mode) for (unsigned nearest = 0; nearest < 2u; ++nearest) {
    it("integrates tiny repeat tiles and space/round patterns beyond positioning bounds mode=%u nearest=%u",mode,nearest) {
        gty_svg_tile_style s = style(mode ? 1. : .125,mode ? 1. : .125,mode == 0u ? GTY_SVG_TILE_REPEAT : mode == 3u ? GTY_SVG_TILE_ROUND : GTY_SVG_TILE_SPACE); s.position[0].fraction = s.position[1].fraction = .5; gty_svg_tiles t; double extent = mode == 4u ? 1.5 : mode ? 3.5 : 1.; check_equal(gty_svg_tiles_layout(owner,&s,1u,1u,rect(0.,0.,extent,extent),&t),GTY_OK); if (mode == 4u) { check_false(t.axis[0].repeat); check_equal(t.axis[0].origin,.25); }
        double size = mode == 2u ? 5. : extent; const gty_svg_matrix m = {1./size,0.,0.,1./size,0.,0.}; const gty_svg_tile_rect clip = {0.,0.,size,size}; const uint8_t *image = mode ? white : corner; check_equal(raster(&t,image,mode ? 1u : 2u,mode ? 1u : 2u,nearest != 0u,m,&clip,0,0,1u,1u,true),GTY_OK); check_within((double)coverage[0],mode == 0u ? .25 : mode == 1u ? 36./49. : mode == 2u ? .64 : mode == 3u ? 1. : 4./9.,4e-8);
    }
    }
    for (unsigned translated = 0; translated < 3u; ++translated) for (unsigned coordinates = 0; coordinates < 2u; ++coordinates) for (unsigned size = 0; size < 3u; ++size) {
    it("keeps opaque repeated coverage equal to one under noninteger affine maps and either coordinate translation translated=%u coordinates=%u size=%u",translated,coordinates,size) {
        static const int offsets[][2] = {{0,0},{32760,-32760},{-32760,32760}}; static const double sizes[] = {.125,.7,1.3}; int tx = offsets[translated][0],ty = offsets[translated][1]; gty_svg_tile_style s = style(sizes[size],sizes[2u-size],GTY_SVG_TILE_REPEAT); s.position[0].length = .13; s.position[1].length = -.27; gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,1u,1u,rect(coordinates ? tx : 0,coordinates ? ty : 0,10.,10.),&t),GTY_OK); gty_svg_matrix m = {1.25,.3,-.2,.85,.123,-.387}; if (coordinates) { m.dx -= m.xx*tx+m.xy*ty; m.dy -= m.yx*tx+m.yy*ty; } else { m.dx += tx; m.dy += ty; }
        check_equal(raster(&t,white,1u,1u,false,m,NULL,coordinates ? 0 : tx,coordinates ? 0 : ty,2u,2u,true),GTY_OK); for (unsigned i = 0; i < 4u; ++i) check_equal(coverage[i],1.f);
    }
    }
    for (unsigned alpha = 0; alpha < 2u; ++alpha) for (unsigned nearest = 0; nearest < 2u; ++nearest) {
    it("integrates premultiplied sRGB source values before luminance and rejects transparent RGB halos alpha=%u nearest=%u",alpha,nearest) {
        uint8_t data[16]; memcpy(data,corner,sizeof(data)); data[12] = 64u; data[13] = 192u; data[14] = 128u; data[15] = 128u; gty_svg_tile_style s = style(2.,2.,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,2u,2u,rect(0.,0.,2.,2.),&t),GTY_OK); const gty_svg_matrix m = {.5,0,0,.5,0,0}; check_equal(raster(&t,data,2u,2u,nearest != 0u,m,NULL,0,0,1u,1u,alpha != 0u),GTY_OK); double expected = .25*128./255.*(alpha ? 1. : (.2125*64.+.7154*192.+.0721*128.)/255.); check_within((double)coverage[0],expected,3e-8);
    }
    }
    for (unsigned shape = 0; shape < 5u; ++shape) for (unsigned nearest = 0; nearest < 2u; ++nearest) for (unsigned alpha = 0; alpha < 2u; ++alpha) {
    it("integrates complete nonsymmetric images to their exact mean including4096px dimensions shape=%u nearest=%u alpha=%u",shape,nearest,alpha) {
        static const unsigned shapes[][2] = {{3u,2u},{7u,9u},{64u,64u},{4096u,1u},{1u,4096u}}; static uint8_t data[4096u*4u]; unsigned iw = shapes[shape][0],ih = shapes[shape][1]; double expected = 0.;
        for (unsigned i = 0; i < iw*ih; ++i) { uint8_t *p = data+i*4u; p[0] = (uint8_t)(i*17u+23u); p[1] = (uint8_t)(i*41u+197u); p[2] = (uint8_t)(i*73u+13u); p[3] = (uint8_t)(i*29u); expected += p[3]/255.*(alpha ? 1. : (.2125*p[0]+.7154*p[1]+.0721*p[2])/255.); } expected /= (double)iw*ih;
        gty_svg_tile_style s = style(iw,ih,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,iw,ih,rect(0.,0.,iw,ih),&t),GTY_OK); const gty_svg_matrix m = {1./iw,0.,0.,1./ih,0.,0.}; check_equal(raster(&t,data,iw,ih,nearest != 0u,m,NULL,0,0,1u,1u,alpha != 0u),GTY_OK); check_within((double)coverage[0],expected,3e-8);
    }
    }
    it("does not turn a positive subnormal round/aspect result into specified zero transparency") {
        gty_svg_tile_style s = {0}; s.repeat[0] = GTY_SVG_TILE_ROUND; gty_svg_tiles t,original; memset(&t,0x5a,sizeof(t)); memcpy(&original,&t,sizeof(t)); check_equal(gty_svg_tiles_layout(owner,&s,4096u,1u,rect(0.,0.,1e-320,1.),&t),GTY_CAPACITY_EXCEEDED); check_equal(&t,&original,sizeof(t));
    }
    for (unsigned kind = 0; kind < 8u; ++kind) {
    it("rejects invalid or unresolvable layout atomically kind=%u",kind) {
        gty_svg_tile_style s = style(1.,1.,GTY_SVG_TILE_NONE); gty_svg_tile_rect area = {0.,0.,2.,2.}; gty_status expected = GTY_INVALID_DATA;
        if (kind == 0u) s.sizing = 99u; if (kind == 1u) s.size[0].value = -1.; if (kind == 2u) s.position[0].fraction = NAN; if (kind == 3u) s.repeat[0] = 99u; if (kind == 4u) area.width = -1.; if (kind == 5u) { s.repeat[0] = GTY_SVG_TILE_ROUND; s.size[0].value = 1e-9; expected = GTY_CAPACITY_EXCEEDED; } if (kind == 6u) { s.size[0] = (gty_svg_tile_length){.value = 1e-300, .unit = GTY_SVG_TILE_PERCENT}; area.width = 1e-300; expected = GTY_CAPACITY_EXCEEDED; } if (kind == 7u) { s.position[0].length = 1e12; s.size[0].value = 1e-9; expected = GTY_CAPACITY_EXCEEDED; }
        gty_svg_tiles t,original; memset(&t,0x5a,sizeof(t)); memcpy(&original,&t,sizeof(t)); check_equal(gty_svg_tiles_layout(owner,&s,2u,2u,area,&t),expected); check_equal(&t,&original,sizeof(t));
    }
    }
    for (unsigned kind = 0; kind < 9u; ++kind) {
    it("rejects malformed raster geometry/image/canvas without publishing output kind=%u",kind) {
        gty_svg_tile_style s = style(1.,1.,GTY_SVG_TILE_REPEAT); gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,1u,1u,rect(0.,0.,1.,1.),&t),GTY_OK); gty_svg_matrix m = gty_svg_identity(); gty_svg_tile_image image = {vstr_from_buf((const char *)white,4u),1u,1u,false}; gty_svg_tile_rect clip = {0.,0.,1.,1.}; unsigned width = 1u; gty_status expected = GTY_INVALID_DATA;
        if (kind == 0u) image.rgba.len = 3u; if (kind == 1u) image.width = 0u; if (kind == 2u) clip.width = -1.; if (kind == 3u) t.axis[0].stride = .5; if (kind == 4u) t.empty = true; if (kind == 5u) { m.xx = 0.; expected = GTY_CAPACITY_EXCEEDED; } if (kind == 6u) { m.yy = 1e-300; expected = GTY_CAPACITY_EXCEEDED; } if (kind == 7u) { width = 4097u; expected = GTY_CAPACITY_EXCEEDED; } if (kind == 8u) { t.axis[0].extent = t.axis[0].stride = 1./(4.*(double)GTY_SVG_TILE_INDEX_LIMIT); expected = GTY_CAPACITY_EXCEEDED; }
        float *sentinel = (float *)(uintptr_t)0x1234u,*out = sentinel; check_equal(gty_svg_tiles_raster(owner,&t,&image,m,&clip,0,0,width,1u,true,&out),expected); check_true(out == sentinel); check_equal(owner->temp_bytes,(size_t)0u);
    }
    }
    it("bounds visited tile/patch items independently of unlimited owner work") {
        gty_svg_tile_style s = style(1./512.,1./512.,GTY_SVG_TILE_REPEAT); gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,1u,1u,rect(0.,0.,1.,1.),&t),GTY_OK); check_equal(raster(&t,white,1u,1u,true,gty_svg_identity(),NULL,0,0,1u,1u,true),GTY_CAPACITY_EXCEEDED); check_null(coverage); check_equal(owner->temp_bytes,(size_t)0u); check_less(UINT64_MAX-owner->glyph_work,UINT64_C(1000000000));
    }
    it("rejects insufficient temporary storage without publishing a coverage array") {
        gty_svg_tile_style s = style(1.,1.,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,1u,1u,rect(0.,0.,1.,1.),&t),GTY_OK); reserved = owner->temp_bytes = GTY_SVG_TEMP_BYTES-3u; check_equal(raster(&t,white,1u,1u,false,gty_svg_identity(),NULL,0,0,1u,1u,true),GTY_CAPACITY_EXCEEDED); check_null(coverage); check_equal(owner->temp_bytes,reserved);
    }
    for (unsigned budget = 0; budget < 2u; ++budget) {
    it("admits measured exact work and fails one less without publishing a partial raster budget=%u",budget) {
        uint64_t used = 0u; for (unsigned run = 0; run < 3u; ++run) { owner->glyph_work = owner->work_left = UINT64_MAX; gty_svg_tile_style s = style(1.75,1.5,GTY_SVG_TILE_NONE); gty_svg_tiles t; check_equal(gty_svg_tiles_layout(owner,&s,2u,2u,rect(0.,0.,2.,2.),&t),GTY_OK); if (run) { if (budget) owner->work_left = used-(run == 2u ? 1u : 0u); else owner->glyph_work = used-(run == 2u ? 1u : 0u); } uint64_t before = budget ? owner->work_left : owner->glyph_work;
            check_equal(raster(&t,corner,2u,2u,false,gty_svg_identity(),NULL,0,0,2u,2u,true),run == 2u ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (!run) used = before-(budget ? owner->work_left : owner->glyph_work); else if (run == 1u) check_equal(budget ? owner->work_left : owner->glyph_work,UINT64_C(0)); else check_null(coverage); release(); check_equal(owner->temp_bytes,(size_t)0u);
        }
    }
    }
}
