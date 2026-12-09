#include <cleartty/font.h>
#include "../src/font/svg_math.h"
#include <cleartty/terminal.h>
#include <tinytest.h>
#include "svg_mask_fixture.h"
#include "raster_fixture.h"
#include "svg_image_mask_fixture.h"
#include "svg_linear_mask_fixture.h"
#include "../src/font/svg_surface.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>

static cleartty_status create(hb_blob_t *blob,unsigned height,cleartty_font **out) {
    unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
    const cleartty_font_options options = {16u,128u,height,8u,true};
    return cleartty_font_create(cleartty_heap_allocator(), vstr_from_buf(bytes,length),&options,out);
}
static const uint8_t *plane(const cleartty_font_atlas *atlas,const cleartty_cell_text *cell,unsigned p,unsigned x,unsigned y) {
    return atlas->pixels+((size_t)(cell->glyph_y+p*cell->glyph_h+y)*atlas->width+cell->glyph_x+x)*4u;
}
/* Test-side evaluator keeps premultiplied sRGB throughout; the GPU uses linear
 * registers with transfer functions at SVG boundaries. These are independent
 * representations of the public immutable tape contract. */
static bool sample(const cleartty_font_atlas *atlas,const cleartty_cell_text *cell,const cleartty_paint_instruction *tape,unsigned total,unsigned x,unsigned y,double rgba[4]) {
    if ((cell->flags&CLEARTTY_CELL_PAINT_GRAPH) != CLEARTTY_CELL_PAINT_GRAPH) {
        const uint8_t *v = plane(atlas,cell,0u,x,y); double a = v[3]/255.;
        if (cell->flags&CLEARTTY_CELL_LAYERED_COLOR) { v = plane(atlas,cell,1u,x,y); a = v[3]/255.; for (unsigned c = 0; c < 3u; ++c) rgba[c] = a*cell->color[c]/255.; }
        else for (unsigned c = 0; c < 3u; ++c) rgba[c] = v[c]/255.;
        rgba[3] = a; return true;
    }
    unsigned base = cell->padding[0]+((unsigned)cell->padding[1]<<8u);
    if (base >= total || tape[base].kind != CLEARTTY_PAINT_HEADER || !tape[base].a || tape[base].a > CLEARTTY_PAINT_MAX_OPS || tape[base].a >= total-base) return false;
    const cleartty_paint_instruction *header = tape+base; double values[CLEARTTY_PAINT_MAX_OPS][4];
    for (unsigned i = 0; i < header->a; ++i) {
        cleartty_paint_instruction op = header[i+1u]; double *r = values[i];
        if (op.kind == CLEARTTY_PAINT_SRGB_SAMPLE) {
            if (op.a >= header->b || (op.b != UINT_MAX && op.b >= header->b)) return false;
            const uint8_t *v = plane(atlas,cell,op.a,x,y); double a = v[3]/255.,k = op.b == UINT_MAX ? 0. : plane(atlas,cell,op.b,x,y)[3]/255.;
            for (unsigned c = 0; c < 3u; ++c) r[c] = (a != 0. ? v[c]/255./a : 0.)*(1.-k)*a+cell->color[c]/255.*k*a;
            r[3] = a;
        } else {
            if (op.a >= i) return false;
            const double *s = values[op.a];
            if (op.kind == CLEARTTY_PAINT_CLIP) {
                if (op.b >= header->b) return false;
                double k = plane(atlas,cell,op.b,x,y)[3]/255.; for (unsigned c = 0; c < 4u; ++c) r[c] = s[c]*k;
            } else {
                if (op.b >= i) return false;
                const double *b = values[op.b];
                if (op.kind == CLEARTTY_PAINT_SVG_MASK) { double k = op.c ? .2125*b[0]+.7154*b[1]+.0721*b[2] : b[3]; for (unsigned c = 0; c < 4u; ++c) r[c] = s[c]*k; }
                else if (op.kind == CLEARTTY_PAINT_SVG_OVER) for (unsigned c = 0; c < 4u; ++c) r[c] = s[c]+b[c]*(1.-s[3]);
                else if (op.kind == CLEARTTY_PAINT_COMPOSITE && (op.c == 3u || op.c == 5u || op.c == 7u || op.c == 11u)) { double a = op.c == 3u ? 1. : op.c == 5u ? b[3] : 1.-b[3],d = op.c == 3u || op.c == 11u ? 1.-s[3] : 0.; for (unsigned c = 0; c < 4u; ++c) r[c] = s[c]*a+b[c]*d; }
                else return false;
            }
        }
    }
    for (unsigned c = 0; c < 4u; ++c) rgba[c] = values[header->a-1u][c]; return true;
}
suite("SVG alpha and dynamic luminance masks") {
    static hb_blob_t *blob; static cleartty_font *font; static cleartty_terminal terminal; static cleartty_render_state state; static tstr xml,uri;
    before_each() { check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal,2u,8u),CLEARTTY_OK); check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state,2u,8u),CLEARTTY_OK); }
    after_each() { cleartty_font_destroy(font); font = NULL; if (blob) hb_blob_destroy(blob); blob = NULL; tstr_free(xml); xml = NULL; tstr_free(uri); uri = NULL; cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal); }
    for (unsigned variant = 0; variant < 2u; ++variant) for (unsigned kind = 0; kind < (variant ? 6u : TEST_LINEAR_MASK_CASES); ++kind) for (unsigned mode = 0; mode < 3u; ++mode) for (unsigned syntax = 0; syntax < 3u; ++syntax) {
    it("renders CSS linear mask declarations through full fonts and immutable SGR cache variant=%u kind=%u mode=%u syntax=%u",variant,kind,mode,syntax) {
        unsigned actual = variant ? 9u : kind,context = variant ? kind+1u : 0u;
        xml = test_svg_linear_mask_document(actual,mode,syntax,context); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); uint64_t hash = 0u;
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x0060ffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_less_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); uint32_t ink = stage == 2u ? cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current) : cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current); const uint8_t color[] = {(uint8_t)(ink>>24u),(uint8_t)(ink>>16u),(uint8_t)(ink>>8u),(uint8_t)ink};
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                double rgba[4] = {0},expected = test_svg_linear_mask_expected(actual,mode,context,color,x,y);
                if (count) { int sx = (int)x-cells[0].bearing_x+1,sy = (int)y-cells[0].bearing_y; if (sx >= 0 && sy >= 0 && sx < (int)cells[0].glyph_w && sy < (int)cells[0].glyph_h) check_true(sample(&atlas,cells,ops,total,(unsigned)sx,(unsigned)sy,rgba)); }
                check_within(rgba[0],expected,4./255.); check_within(rgba[3],expected,4./255.); check_equal(rgba[1],0.); check_equal(rgba[2],0.);
            }
            uint64_t now = UINT64_C(14695981039346656037); for (size_t i = 0; i < (size_t)atlas.width*atlas.height*4u; ++i) now = (now^atlas.pixels[i])*UINT64_C(1099511628211); if (stage) check_equal(now,hash); else hash = now;
        }
    }
    }
    for (unsigned operation = 0; operation < 4u; ++operation) for (unsigned mode = 0; mode < 3u; ++mode) for (unsigned order = 0; order < 4u; ++order) for (unsigned shorthand = 0; shorthand < 2u; ++shorthand) {
    it("composes gradient raster local and none masks in the same computed list op=%u mode=%u order=%u shorthand=%u",operation,mode,order,shorthand) {
        xml = test_svg_linear_mask_layers_document(operation,mode,order,shorthand != 0u); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x0060ffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_less_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); uint32_t ink = stage == 2u ? cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current) : cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current); const uint8_t color[] = {(uint8_t)(ink>>24u),(uint8_t)(ink>>16u),(uint8_t)(ink>>8u),(uint8_t)ink};
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                double rgba[4] = {0},expected = test_svg_linear_mask_layers_expected(operation,mode,order,color,x,y);
                if (count) { int sx = (int)x-cells[0].bearing_x+1,sy = (int)y-cells[0].bearing_y; if (sx >= 0 && sy >= 0 && sx < (int)cells[0].glyph_w && sy < (int)cells[0].glyph_h) check_true(sample(&atlas,cells,ops,total,(unsigned)sx,(unsigned)sy,rgba)); }
                check_within(rgba[0],expected,5./255.); check_within(rgba[3],expected,5./255.); check_equal(rgba[1],0.); check_equal(rgba[2],0.);
            }
        }
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("propagates used-value zero sign divisors from mask sizes positions and gradient offsets kind=%u",kind) {
        static const char *styles[] = {"mask-image:linear-gradient(red,blue);mask-size:calc(128px/sign(50% - 64px))", "mask-image:linear-gradient(red,blue);mask-size:128px;mask-position:calc(1px/sign(25%))", "mask-image:linear-gradient(90deg,red calc(1px/sign(50% - 64px)),blue)"}; xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='{}'/>" TEST_SVG_END,styles[kind]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned function = 0; function < 7u; ++function) {
    it("constructs typed trigonometric zero masks and rejects invalid domains or types without publishing a font function=%u",function) {
        static const char *zero[] = {"calc(sin(0deg)*1px)","calc(cos(90deg)*1px)","calc(tan(180deg)*1px)","calc(sin(asin(0))*1px)","calc(cos(acos(0))*1px)","calc(tan(atan(0))*1px)","calc(sin(atan2(0px,1px))*1px)"},*bad[] = {"calc(sin(asin(2 + sign(50% - 64px)))*128px)","calc(cos(acos(2 + sign(50% - 64px)))*128px)","calc(tan(asin(sign(50% - 63px)))*128px)","calc(sin(atan2(25%,1deg))*128px)","calc(pi%*1px)","calc(sin(asin(1deg))*128px)","calc(tan(pi/2)*128px)"};
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-image:linear-gradient(red,blue);mask-size:{}'/>" TEST_SVG_END,zero[function]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u); cleartty_font_destroy(font); font = NULL; hb_blob_destroy(blob); blob = NULL; tstr_free(xml);
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-image:linear-gradient(red,blue);mask-size:{}'/>" TEST_SVG_END,bad[function]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),function == 6u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned function = 0; function < 4u; ++function) {
    it("accepts mathematical exponent zeros as empty mask sizes while rejecting used domain and range failures function=%u",function) {
        static const char *zero[] = {"calc(pow(0,2)*1px)","calc(sqrt(0)*1px)","calc(log(1)*1px)","calc((exp(0) - 1)*1px)"},*bad[] = {"calc(pow(-2,sign(50% - 64px) + .5)*1px)","calc(sqrt(sign(50% - 64px) - 1)*1px)","calc(log(sign(50% - 64px))*1px)","calc(exp(1000*sign(50% - 63px))*1px)"};
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-image:linear-gradient(red,blue);mask-size:{}'/>" TEST_SVG_END,zero[function]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u); cleartty_font_destroy(font); font = NULL; hb_blob_destroy(blob); blob = NULL; tstr_free(xml);
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-image:linear-gradient(red,blue);mask-size:{}'/>" TEST_SVG_END,bad[function]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),function == 3u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned function = 0; function < 4u; ++function) {
    it("accepts specified zero-size norm and stepped masks without emitting a drawable glyph function=%u",function) {
        static const char *sizes[] = {"hypot(0px,0px)","round(.1px,1px)","mod(128px,64px)","rem(128px,64px)"}; xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-image:linear-gradient(red,blue);mask-size:{}'/>" TEST_SVG_END,sizes[function]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u);
    }
    }
    for (unsigned function = 0; function < 3u; ++function) for (unsigned position = 0; position < 2u; ++position) {
    it("rejects actual zero percentage steps from round mod and rem while constructing the whole font function=%u position=%u",function,position) {
        static const char *functions[] = {"round","mod","rem"}; xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-image:linear-gradient(red,blue);mask-size:128px;{}:{}(128px,{})'/>" TEST_SVG_END,position ? "mask-position" : "mask-size",functions[function],position ? "25%" : "50% - 64px"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned i = 0; i < 16u; ++i) for (unsigned unused = 0; unused < 3u; ++unused) {
    it("rejects malformed and unsupported gradient declarations even when unused or superseded case=%u unused=%u",i,unused) {
        static const char *bad[] = {"linear-gradient(red)","linear-gradient(red 0% 100%)","linear-gradient(90,red,blue)","linear-gradient(red,50%,75%,blue)","linear-gradient(in oklab,red,blue)","linear-gradient(red calc(1px/0),blue)","radial-gradient(red,blue)","conic-gradient(red,blue)","linear-gradient(calc(0),red,blue)","linear-gradient(calc(0 + 90deg),red,blue)","linear-gradient(calc(90deg/0),red,blue)","linear-gradient(calc(90deg*1deg),red,blue)","linear-gradient(min(90deg,0%),red,blue)","linear-gradient(max(90deg,1px),red,blue)","linear-gradient(clamp(0,90deg,none),red,blue)","linear-gradient(calc(90deg+90deg),red,blue)"};
        xml = unused ? tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "<defs><g style='mask-image:{};{}'/></defs>" TEST_SVG_END,bad[i],unused == 2u ? "mask-image:none" : "") : tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-image:{}'/>" TEST_SVG_END,bad[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits exactly the document mathematical operation pool or rejects the whole font on overflow excess=%u",excess) {
        tstr expression = tstr_dup("calc("); check_not_null(expression); for (unsigned i = 0; i < 64u; ++i) { expression = tstr_append_format(expression,"{}1px",i ? " + " : ""); check_not_null(expression); } expression = tstr_cat(expression,")"); check_not_null(expression);
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='"); check_not_null(xml); for (unsigned i = 0; i < SVG_MATH_DOCUMENT_OPS/127u; ++i) { xml = tstr_append_format(xml,"mask-size:{};",expression); check_not_null(xml); } tstr_free(expression);
        for (unsigned i = 0; i < SVG_MATH_DOCUMENT_OPS%127u+excess; ++i) { xml = tstr_cat(xml,"mask-size:calc(1px);"); check_not_null(xml); } xml = tstr_cat(xml,"mask-size:128px'/>"); check_not_null(xml); xml = tstr_cat(xml,TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned i = 0; i < 4u; ++i) {
    it("publishes specified negative mathematical mask-size as transparent without rejecting the font case=%u",i) {
        static const char *values[] = {"calc(-1px)","calc(5px - 10px)","min(-1px,50%)","clamp(-5px,-2px,-1px)"}; uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri); xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " fill='red' style='mask-image:url({});mask-size:{}'/>" TEST_SVG_END,uri,values[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u);
    }
    }
    for (unsigned i = 0; i < 9u; ++i) for (unsigned unused = 0; unused < 2u; ++unused) {
    it("rejects invalid mathematical mask declarations even on unused nodes without partial font publication case=%u unused=%u",i,unused) {
        static const char *values[] = {"calc(0 + 1px)","calc(1px/0)","calc(1px+1px)","calc(1em)","calc(1px/1px)","clamp(none,none,none)","-1px","calc(10000000px*10000000)","calc(1e-300px*1e-300)"}; xml = unused ? tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "<defs><g style='mask-size:{}'/></defs>" TEST_SVG_END,values[i]) : tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-size:{}'/>" TEST_SVG_END,values[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),i >= 7u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned kind = 0; kind < 5u; ++kind) for (unsigned mode = 0; mode < 3u; ++mode) for (unsigned syntax = 0; syntax < 3u; ++syntax) {
    it("renders CSS mathematical sizes/positions/absolute units through font admission inheritance and cache kind=%u mode=%u syntax=%u",kind,mode,syntax) {
        xml = test_svg_image_mask_math_document(kind,mode,syntax); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); uint64_t hash = 0u;
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x0060ffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); check_equal(cells[0].glyph_w,2u); check_equal(cells[0].glyph_h,2u);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { double rgba[4],expected = test_svg_image_mask_expected(kind,mode,0u,x,y); check_true(sample(&atlas,cells,ops,total,x,y,rgba)); check_within(rgba[0],expected,3./255.); check_within(rgba[3],expected,3./255.); check_equal(rgba[1],0.); check_equal(rgba[2],0.); }
            uint64_t now = UINT64_C(14695981039346656037); for (size_t i = 0; i < (size_t)atlas.width*atlas.height*4u; ++i) now = (now^atlas.pixels[i])*UINT64_C(1099511628211); if (stage) check_equal(now,hash); else hash = now;
        }
    }
    }
    for (unsigned clip = 0; clip < 8u; ++clip) {
    it("keeps intrinsic repeat masks on zero-height fill geometry and clips against the actual stroke/default box clip=%u",clip) {
        static const char *clips[] = {"",";mask-clip:fill-box",";mask-clip:stroke-box",";mask-clip:no-clip",";mask-clip:content-box",";mask-clip:padding-box",";mask-clip:border-box",";mask-clip:view-box"}; tstr jpeg = test_raster_jpeg(0u); check_not_null(jpeg); uri = test_raster_uri(tstr_to_v(jpeg),true,false); tstr_free(jpeg); check_not_null(uri);
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -736H192' fill='none' stroke='red' stroke-width='64' style='mask-image:url({});mask-size:64px 64px{}'/>" TEST_SVG_END,uri,clips[clip]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK);
        bool visible = clip == 0u || clip == 2u || clip == 3u || clip == 6u; check_equal(count,(size_t)(visible ? 1u : 0u)); if (visible) { check_equal(cells[0].glyph_w,2u); check_equal(cells[0].glyph_h,1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); for (unsigned x = 0; x < 2u; ++x) { const uint8_t *p = plane(&atlas,cells,0u,x,0u); check_equal(p[0],255u); check_equal(p[3],255u); } }
    }
    }
    static const char *bad_images[] = {"https://example.invalid/m.png","file:///blocked.png","data:image/gif;base64,AAAA","data:image/svg+xml;base64,AAAA","data:image/png;base64,","data:image/png;base64,A===","data:image/png;base64,AB==","data:image/png;base64,AAA","data:image/png;base64,AA$=","data:image/png,%GG","data:image/png,%0","data:image/png;unknown,AAAA","data:image/png;base64,AA=="};
    for (unsigned i = 0; i < sizeof(bad_images)/sizeof(*bad_images); ++i) for (unsigned unused = 0; unused < 2u; ++unused) {
    it("rejects unavailable/malformed inline raster mask resources without publishing a font case=%u unused=%u",i,unused) {
        xml = unused ? tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "<defs><g style='mask-image:url({})'/></defs>" TEST_SVG_END,bad_images[i]) : tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-image:url({})'/>" TEST_SVG_END,bad_images[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned operation = 0; operation < 4u; ++operation) for (unsigned mode = 0; mode < 4u; ++mode) for (unsigned arrangement = 0; arrangement < 4u; ++arrangement) for (unsigned shorthand = 0; shorthand < 2u; ++shorthand) {
    it("composes raster/local dynamic/none layers with independent per-layer modes operation=%u mode=%u arrangement=%u shorthand=%u",operation,mode,arrangement,shorthand) {
        xml = test_svg_image_mask_layers_document(operation,mode,arrangement,shorthand != 0u); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK);
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x0060ffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_less_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); uint32_t ink = stage == 2u ? cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current) : cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current); const uint8_t color[] = {(uint8_t)(ink>>24u),(uint8_t)(ink>>16u),(uint8_t)(ink>>8u),(uint8_t)ink};
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) {
                double rgba[4] = {0},expected = test_svg_image_mask_layers_expected(operation,mode,arrangement,color,x,y);
                if (count) { int sx = (int)x-cells[0].bearing_x+1,sy = (int)y-cells[0].bearing_y; if (sx >= 0 && sy >= 0 && sx < (int)cells[0].glyph_w && sy < (int)cells[0].glyph_h) check_true(sample(&atlas,cells,ops,total,(unsigned)sx,(unsigned)sy,rgba)); }
                check_within(rgba[0],expected,3./255.); check_within(rgba[3],expected,3./255.); check_equal(rgba[1],0.); check_equal(rgba[2],0.);
            }
        }
    }
    }
    for (unsigned kind = 0; kind < 5u; ++kind) for (unsigned mode = 0; mode < 3u; ++mode) for (unsigned order = 0; order < 3u; ++order) {
    it("parses full admitted shorthand in different orders with slash sizing and reset semantics kind=%u mode=%u order=%u",kind,mode,order) {
        xml = test_svg_image_mask_shorthand(kind,mode,order); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); check_equal(cells[0].glyph_w,2u); check_equal(cells[0].glyph_h,2u);
        for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { double rgba[4],expected = test_svg_image_mask_expected(kind,mode,0u,x,y); check_true(sample(&atlas,cells,ops,total,x,y,rgba)); check_within(rgba[0],expected,3./255.); check_within(rgba[3],expected,3./255.); }
    }
    }
    for (unsigned kind = 0; kind < 5u; ++kind) for (unsigned mode = 0; mode < 3u; ++mode) for (unsigned format = 0; format < 3u; ++format) for (unsigned syntax = 0; syntax < 4u; ++syntax) {
    it("renders inline raster mask sizing/position/repeat/mode/inheritance with immutable cache kind=%u mode=%u format=%u syntax=%u",kind,mode,format,syntax) {
        xml = test_svg_image_mask_document(kind,mode,format,(syntax&1u) != 0u,(syntax&2u) != 0u); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); uint64_t hash = 0u;
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x0060ffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); check_equal(cells[0].glyph_w,2u); check_equal(cells[0].glyph_h,2u);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { double rgba[4],expected = test_svg_image_mask_expected(kind,mode,format,x,y); check_true(sample(&atlas,cells,ops,total,x,y,rgba)); check_within(rgba[0],expected,3./255.); check_within(rgba[3],expected,3./255.); check_equal(rgba[1],0.); check_equal(rgba[2],0.); }
            uint64_t now = UINT64_C(14695981039346656037); for (size_t i = 0; i < (size_t)atlas.width*atlas.height*4u; ++i) now = (now^atlas.pixels[i])*UINT64_C(1099511628211); if (stage) check_equal(now,hash); else hash = now;
        }
    }
    }
    for (unsigned operation = 0; operation < 6u; ++operation) for (unsigned mode = 0; mode < 4u; ++mode) for (unsigned arrangement = 0; arrangement < 8u; ++arrangement) for (unsigned syntax = 0; syntax < 4u; ++syntax) {
    it("computes isolated mask layers with cyclic lists/shorthand/inheritance/cache op=%u mode=%u arrangement=%u syntax=%u",operation,mode,arrangement,syntax) {
        xml = test_svg_mask_layers_document(operation,mode,arrangement,syntax); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK);
        uint64_t hash = 0u;
        for (unsigned stage = 0; stage < 3u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage ? UINT32_C(0x40c08080) : UINT32_C(0xffa040ff); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x0060ffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_less_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK);
            uint32_t ink = stage == 2u ? cleartty_cell_background(&terminal.screen.dynamic_colors, &terminal.screen.current) : cleartty_cell_foreground(&terminal.screen.dynamic_colors, &terminal.screen.current); const uint8_t color[] = {(uint8_t)(ink>>24u),(uint8_t)(ink>>16u),(uint8_t)(ink>>8u),(uint8_t)ink}; double expected = test_svg_mask_layers_expected(syntax == 3u ? 0u : operation,mode,arrangement,color); if (syntax == 2u) expected *= expected;
            if (!count) check_less_equal(expected,.5/255.);
            else { check_equal(cells[0].glyph_w,2u); check_equal(cells[0].glyph_h,2u); for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { double rgba[4]; check_true(sample(&atlas,cells,ops,total,x,y,rgba)); check_within(rgba[0],expected,3./255.); check_within(rgba[3],expected,3./255.); check_equal(rgba[1],0.); check_equal(rgba[2],0.); } }
            uint64_t now = UINT64_C(14695981039346656037); for (size_t i = 0; i < (size_t)total*sizeof(*ops); ++i) now = (now^((const uint8_t *)ops)[i])*UINT64_C(1099511628211); for (size_t i = 0; i < (size_t)atlas.width*atlas.height*4u; ++i) now = (now^atlas.pixels[i])*UINT64_C(1099511628211); if (stage) check_equal(now,hash); else hash = now;
        }
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds source/mode/operator list cardinality including unused declarations kind=%u excess=%u",kind,excess) {
        static const char *properties[] = {"mask-image","mask-mode","mask-composite"},*values[] = {"none","alpha","add"}; xml = tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "<defs><g style='{}:",properties[kind]); check_not_null(xml);
        for (unsigned i = 0; i < SVG_MASK_LAYERS+excess; ++i) { xml = tstr_append_format(xml,"{}{}",i ? "," : "",values[kind]); check_not_null(xml); } xml = tstr_cat(xml,"'/></defs>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned mode = 0; mode < 2u; ++mode) for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds retained superseded declaration pools and releases all owned IDs mode=%u excess=%u",mode,excess) {
        xml = tstr_dup(TEST_SVG_BEGIN TEST_SVG_RECT "<defs><g style='"); check_not_null(xml);
        unsigned declarations = (mode ? SVG_MASK_VALUES : SVG_MASK_SOURCES)/SVG_MASK_LAYERS;
        for (unsigned i = 0; i < declarations+excess; ++i) { xml = tstr_cat(xml,mode ? "mask-mode:" : "mask-image:"); check_not_null(xml); for (unsigned j = 0; j < SVG_MASK_LAYERS; ++j) { xml = tstr_append_format(xml,"{}{}",j ? "," : "",mode ? "alpha" : "url(#m)"); check_not_null(xml); } xml = tstr_cat(xml,";"); check_not_null(xml); }
        xml = tstr_cat(xml,"'/><mask id='m'/></defs>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    static const char *invalid_layers[] = {"mask-image:","mask-image:,none","mask-image:none,","mask-image:url(#m) none","mask-image:inherit,none","mask-image:url(#missing),url(#m)","mask-mode:auto","mask-mode:alpha,","mask-mode:alpha luminance","mask-mode:inherit,alpha","mask-composite:over","mask-composite:exclude,,add","mask:url(#m) alpha luminance","mask:url(#m) add subtract","mask:none url(#m)","mask:url(#m) alpha,inherit","mask:url(#m","mask:url(&quot;#m)","mask-image:url(#m);mask-mode:alpha;broken"};
    for (unsigned i = 0; i < sizeof(invalid_layers)/sizeof(*invalid_layers); ++i) {
    it("rejects malformed layer syntax and unresolved selected sources without publication case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN TEST_SVG_RECT "<defs><g style='{}'/><mask id='m'/></defs>" TEST_SVG_END,invalid_layers[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned inherited = 0; inherited < 2u; ++inherited) {
    it("detects a cycle in a later layer including instance-inherited mask lists inherited=%u",inherited) {
        xml = inherited ? tstr_dup(TEST_SVG_BEGIN "<g id='glyph2' style='mask-image:none,url(#m)'><rect " TEST_MASK_RECT "/><mask id='m' mask='inherit'><rect " TEST_MASK_RECT "/></mask></g>" TEST_SVG_END) : tstr_dup(TEST_SVG_BEGIN TEST_SVG_RECT "<mask id='m' style='mask-image:none,url(#n)'/><mask id='n' mask='url(#m)'/>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds dynamic layer conversion and composite tape before font publication excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " style='mask-image:"); check_not_null(xml); for (unsigned i = 0; i < 15u+excess; ++i) { xml = tstr_append_format(xml,"{}url(#m)",i ? "," : ""); check_not_null(xml); } xml = tstr_cat(xml,"'/>" TEST_MASK_DYNAMIC TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned separate = 0; separate < 2u; ++separate) for (unsigned source = 0; source < 3u; ++source) {
    it("maps each layer's independent units through root/use/clip/mask/opacity and cache source=%u separate=%u",source,separate) {
        static const char *documents[] = {
            "<g id='glyph2' transform='translate(64 -768)' style='mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:subtract'><rect width='128' height='128' fill='red'/></g><g id='glyph3' transform='translate(64 -768)' style='mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:subtract'><rect width='256' height='128' fill='red'/></g>",
            "<use id='glyph2' href='#p' x='64' y='-768'/><use id='glyph3' href='#q' x='64' y='-768'/><defs><g id='p' style='mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:subtract'><rect width='128' height='128' fill='red'/></g><g id='q' style='mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:subtract'><rect width='256' height='128' fill='red'/></g></defs>",
            "<g id='glyph2' transform='translate(64 -768)' opacity='.5' clip-path='url(#k)' mask='url(#n)'><g style='mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:subtract'><rect width='128' height='128' fill='red'/></g></g><g id='glyph3' transform='translate(64 -768)' opacity='.5' clip-path='url(#k)' mask='url(#n)'><g style='mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:subtract'><rect width='256' height='128' fill='red'/></g></g>"
        };
        xml = tstr_format(TEST_SVG_BEGIN "{}<mask id='a' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='white' opacity='.75'/></mask><mask id='b' maskUnits='userSpaceOnUse' x='0' y='0' width='64' height='128'><rect width='256' height='128' fill='white' opacity='.5'/></mask><mask id='n' maskContentUnits='objectBoundingBox' mask-type='alpha'><rect width='1' height='1' opacity='.5'/></mask><clipPath id='k'><rect width='256' height='128'/></clipPath>" TEST_SVG_END,documents[source]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,c,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); check_equal(c[0].glyph_w,2u); check_equal(c[1].glyph_w,4u); for (unsigned i = 0; i < 2u; ++i) for (unsigned x = 0; x < c[i].glyph_w; ++x) { double rgba[4],expected = (x ? .75 : .375)*(source == 2u ? .25 : 1.); check_true(sample(&atlas,c+i,ops,total,x,0u,rgba)); check_within(rgba[3],expected,1./255.); }
    }
    }
    for (unsigned kind = 0; kind < 7u; ++kind) {
    it("inherits each mask longhand independently and retains extra computed values for a different child list kind=%u",kind) {
        static const char *parents[] = {
            "mask-image:url(#a),url(#b);mask-mode:alpha", "mask-image:url(#a),url(#b);mask-mode:alpha", "mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:subtract", "mask-image:url(#a),url(#b);mask-mode:alpha", "mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:subtract", "mask-image:url(#a),url(#b);mask-mode:alpha,luminance,alpha", "mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:exclude,intersect,subtract,add"
        },*children[] = {
            "mask-image:inherit;mask-mode:luminance", "mask-image:url(#b);mask-mode:inherit", "mask-image:inherit;mask-mode:luminance;mask-composite:inherit", "mask-mode:inherit;mask-composite:inherit", "mask-image:url(#b),url(#a);mask-mode:alpha;mask-composite:inherit", "mask-image:url(#a),url(#b),url(#c);mask-mode:inherit", "mask-image:url(#b),url(#a),url(#c),url(#b);mask-mode:alpha;mask-composite:inherit"
        };
        xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' style='{}'><rect " TEST_MASK_RECT " fill='red' style='{}'/></g><mask id='a' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor' opacity='.5'/></mask><mask id='b' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='red' opacity='.25'/></mask><mask id='c' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='lime' opacity='.75'/></mask>" TEST_SVG_END,parents[kind],children[kind]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0x40c080ff); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,c,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK);
        double a = (.2125*64.+.7154*192.+.0721*128.)/255.*.5,b = .2125*.25,expected = kind == 0u ? .625*(a+b*(1.-a)) : kind == 1u ? .625*.25 : kind == 2u ? .375*a*(1.-b) : kind == 3u ? .625 : kind == 4u ? .375*.25*(1.-.5) : kind == 5u ? (.5+b*.5)*(.5+b*.5+.75*.5*(1.-b)) : .5*(.25+.5*.5*(.75*(1.-.25))); double rgba[4]; check_true(sample(&atlas,c,ops,total,0u,0u,rgba)); check_within(rgba[3],expected,3./255.);
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("ignores degenerate object-unit layers individually while preserving a user-space mask kind=%u",kind) {
        static const char *lists[] = {"url(#o),url(#u)","url(#u),url(#o)","url(#o),url(#o)"}; xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M96 -768V-640' stroke='red' stroke-width='64' style='mask-image:{};mask-mode:alpha;mask-composite:subtract'/><mask id='o' width='0'/><mask id='u' maskUnits='userSpaceOnUse' x='64' y='-768' width='128' height='128'><rect " TEST_MASK_RECT " fill='white' opacity='.5'/></mask>" TEST_SVG_END,lists[kind]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text c[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,c,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(plane(&atlas,c,0u,0u,0u)[3],(uint8_t)(kind == 2u ? 255u : 128u));
    }
    }
    it("applies selected-glyph root layer composition then clipping and opacity once") {
        xml = tstr_dup("<svg xmlns='http://www.w3.org/2000/svg' style='mask-image:url(#a),url(#b);mask-mode:alpha;mask-composite:add' clip-path='url(#k)' opacity='.5'><rect id='glyph2' " TEST_MASK_RECT " fill='red'/><mask id='a' maskContentUnits='objectBoundingBox'><rect width='1' height='1' opacity='.5'/></mask><mask id='b' maskContentUnits='objectBoundingBox'><rect width='1' height='1' opacity='.25'/></mask><clipPath id='k'><rect x='64' y='-768' width='64' height='128'/></clipPath></svg>"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].glyph_w,1u); check_equal(cells[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); const uint8_t red[] = {80u,0u,0u,80u}; check_equal(plane(&atlas,cells,0u,0u,0u),red,4u);
    }
    static const struct { const char *body; unsigned width,height,left; uint8_t alpha; } fixed[] = {
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m'><rect " TEST_MASK_RECT " fill='white'/></mask>",2,2,1,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m'><rect " TEST_MASK_RECT " fill='red'/></mask>",2,2,1,54},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m'><rect " TEST_MASK_RECT " fill='lime'/></mask>",2,2,1,182},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m'><rect " TEST_MASK_RECT " fill='blue'/></mask>",2,2,1,18},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m'><rect " TEST_MASK_RECT " fill='rgb(128 128 128 / 50%)'/></mask>",2,2,1,64},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m' mask-type='alpha'><rect " TEST_MASK_RECT " fill='black'/></mask>",2,2,1,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><defs mask-type='alpha'><mask id='m' style='mask-type:inherit'><rect " TEST_MASK_RECT " fill='black'/></mask></defs>",2,2,1,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m' opacity='0'><rect " TEST_MASK_RECT " fill='white'/></mask>",2,2,1,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m' opacity='.5'><rect " TEST_MASK_RECT " fill='white' opacity='inherit'/></mask>",2,2,1,128},
        {"<rect id='glyph2' " TEST_MASK_RECT " color='lime' fill='red' mask='url(#m)'/><defs color='red'><mask id='m'><rect " TEST_MASK_RECT " fill='currentColor'/></mask></defs>",2,2,1,54},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' style='mask:url(#unused);mask:none'/>",2,2,1,255},
        {"<g id='glyph2' mask='url(#m)'><rect " TEST_MASK_RECT " fill='red' mask='inherit'/></g><mask id='m' mask-type='alpha'><rect " TEST_MASK_RECT " fill='white' opacity='.5'/></mask>",2,2,1,64},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='white'/></mask>",2,2,1,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m' x='0' y='0' width='.5' height='1' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='white'/></mask>",1,2,1,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m' maskUnits='userSpaceOnUse' x='128' y='-768' width='64' height='128'><rect " TEST_MASK_RECT " fill='white'/></mask>",1,2,2,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m' maskUnits='userSpaceOnUse' x='6.25%' y='-75%' width='6.25%' height='12.5%'><rect " TEST_MASK_RECT " fill='white'/></mask>",1,2,1,255},
        {"<g id='glyph2' transform='translate(64 -768)' mask='url(#m)'><rect width='128' height='128' fill='red'/></g><mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='white'/></mask>",2,2,1,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m'><use href='#p'/></mask><defs><rect id='p' " TEST_MASK_RECT " fill='white'/></defs>",2,2,1,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m'><path d='M64 -736H192' fill='none' stroke='white' stroke-width='64'/></mask>",2,1,1,255},
        {"<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m'><path d='M64 -768H192' fill='none' marker-start='url(#v)'/></mask><marker id='v' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='128'><rect width='128' height='128' fill='white'/></marker>",2,2,1,255},
        {"<g id='glyph2'><rect " TEST_MASK_RECT " fill='red'/><mask id='m'><rect width='10000' height='10000' fill='blue'/></mask></g>",2,2,1,255}
    };
    for (unsigned i = 0; i < sizeof(fixed)/sizeof(*fixed); ++i) {
    it("applies static mask units/regions/styles/opacity/paint sources without enlarging target bounds case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "{}" TEST_SVG_END,fixed[i].body); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].glyph_w,fixed[i].width); check_equal(cells[0].glyph_h,fixed[i].height); check_equal(cells[0].bearing_x,(int16_t)fixed[i].left); check_equal(cells[0].bearing_y,(int16_t)0); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const uint8_t expected[] = {fixed[i].alpha,0u,0u,fixed[i].alpha}; for (unsigned y = 0; y < fixed[i].height; ++y) for (unsigned x = 0; x < fixed[i].width; ++x) for (unsigned c = 0; c < 4u; ++c) check_equal(plane(&atlas,cells,0u,x,y)[c],expected[c]);
    }
    }
    static const char *empty[] = {
        "<mask id='m'/>","<mask id='m'><rect " TEST_MASK_RECT " fill='black'/></mask>",
        "<mask id='m' width='0'><rect " TEST_MASK_RECT " fill='white'/></mask>",
        "<mask id='m' height='0%'><rect " TEST_MASK_RECT " fill='currentColor'/></mask>",
        "<mask id='m' maskUnits='userSpaceOnUse'><rect " TEST_MASK_RECT " fill='white'/></mask>",
        "<mask id='m' opacity='0'><rect " TEST_MASK_RECT " fill='white' opacity='inherit'/></mask>",
        "<mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor' mask='url(#n)'/></mask><mask id='n'/>",
        "<mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='context-fill'/></mask>"
    };
    for (unsigned i = 0; i < sizeof(empty)/sizeof(*empty); ++i) {
    it("produces transparent output for empty/black/zero/outside/absent-context masks without backing outlines case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<use id='glyph2' href='#p' fill='white'/><defs><rect id='p' " TEST_MASK_RECT " fill='red' mask='url(#m)'/>{}</defs>" TEST_SVG_END,empty[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)0u);
    }
    }
    for (unsigned format = 0; format < 3u; ++format) for (unsigned alpha = 0; alpha < 2u; ++alpha) {
    it("uses inline PNG/JPEG source alpha or luminance in masks format=%u alpha=%u",format,alpha) {
        tstr source = format ? test_raster_jpeg(format-1u) : tstr_new_len(test_raster_png,sizeof(test_raster_png)); check_not_null(source); uri = test_raster_uri(tstr_to_v(source),format != 0u,false); tstr_free(source); check_not_null(uri);
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><mask id='m' mask-type='{}'><image " TEST_MASK_RECT " href='{}'/></mask>" TEST_SVG_END,alpha ? "alpha" : "luminance",uri); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].glyph_w,2u); check_equal(cells[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
        const double a[] = {1.,128./255.,1.,0.},luma[] = {.2125,.7154*128./255.,.0721,0.}; for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { const uint8_t *p = plane(&atlas,cells,0u,x,y); double expected = format ? alpha ? 1. : 128./255. : alpha ? a[y*2u+x] : luma[y*2u+x]; check_within(p[0]/255.,expected,.5/255.); check_equal(p[0],p[3]); check_equal(p[1],0u); check_equal(p[2],0u); }
    }
    }
    static const char *bad[] = {
        "<rect id='glyph2' " TEST_MASK_RECT " mask='url(#absent)'/>",
        "<rect id='glyph2' " TEST_MASK_RECT " mask='url(#p)'/><g id='p'/>",
        "<rect id='glyph2' " TEST_MASK_RECT " mask='url(https://example.invalid/m.svg#m)'/>",
        "<rect id='glyph2' " TEST_MASK_RECT " mask='url(#m) none'/><mask id='m'/>",
        "<rect id='glyph2' " TEST_MASK_RECT " mask='url(#m),url(#n),' /><mask id='m'/><mask id='n'/>",
        "<mask id='glyph2'/>","<use id='glyph2' href='#m'/><mask id='m'/>",
        TEST_SVG_RECT "<mask width='-1'/>",TEST_SVG_RECT "<mask height='-1%'/>",
        TEST_SVG_RECT "<mask maskUnits='invalid'/>",TEST_SVG_RECT "<mask maskContentUnits='invalid'/>",
        TEST_SVG_RECT "<mask mask-type='auto'/>",TEST_SVG_RECT "<mask transform='translate(1)'/>",
        TEST_SVG_RECT "<mask color-interpolation='linearRGB'/>",
        TEST_SVG_RECT "<mask id='m' mask='url(#m)'/>",
        TEST_SVG_RECT "<mask id='m'><rect width='1' height='1' mask='url(#n)'/></mask><mask id='n' mask='url(#m)'/>",
        TEST_SVG_RECT "<defs><mask id='m'><use href='#p'/></mask><g id='p' mask='url(#m)'/></defs>",
        TEST_SVG_RECT "<mask id='m' mask='url(#missing)'/>",
        "<g id='glyph2' mask='url(#m)'><rect " TEST_MASK_RECT "/><mask id='m' mask='inherit'><rect " TEST_MASK_RECT " fill='white'/></mask></g>"
    };
    for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("rejects malformed/unsupported/missing/cyclic masks even when unused and publishes no font case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "{}" TEST_SVG_END,bad[i]); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_INVALID_DATA); check_null(font);
    }
    }
    for (unsigned both = 0; both < 2u; ++both) for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits exactly sixteen combined clip/mask applications and fails beyond both=%u excess=%u",both,excess) {
        unsigned groups = (both ? 8u : 16u)+excess; xml = tstr_dup(TEST_SVG_BEGIN "<g id='glyph2'>"); check_not_null(xml);
        for (unsigned i = 0; i < groups; ++i) { xml = tstr_cat(xml,both ? "<g mask='url(#m)' clip-path='url(#c)'>" : "<g mask='url(#m)'>"); check_not_null(xml); }
        xml = tstr_cat(xml,"<rect " TEST_MASK_RECT " fill='red'/>"); check_not_null(xml); for (unsigned i = 0; i < groups; ++i) { xml = tstr_cat(xml,"</g>"); check_not_null(xml); }
        xml = tstr_cat(xml,"</g><mask id='m'><rect " TEST_MASK_RECT " fill='white'/></mask><clipPath id='c'><rect " TEST_MASK_RECT "/></clipPath>" TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned luminance = 0; luminance < 2u; ++luminance) {
    it("rejects dynamic plane stacks beyond atlas height without dropping the mask luminance=%u",luminance) {
        xml = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-4096' width='128' height='4096' fill='red' mask='url(#m)'/><mask id='m' maskContentUnits='objectBoundingBox' mask-type='{}'><rect width='1' height='1' fill='currentColor'/></mask>" TEST_SVG_END,luminance ? "luminance" : "alpha"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),luminance ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (luminance) check_null(font);
    }
    }
    it("applies the implicit selected-glyph root mask with root clip and opacity once") {
        xml = tstr_dup("<svg xmlns='http://www.w3.org/2000/svg' mask='url(#m)' clip-path='url(#c)' opacity='.5'><rect id='glyph2' " TEST_MASK_RECT " fill='red'/><defs>" TEST_MASK_DYNAMIC "<clipPath id='c'><rect " TEST_MASK_RECT "/></clipPath></defs></svg>"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = UINT32_C(0x00ff0080); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].glyph_w,2u); check_equal(cells[0].glyph_h,2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK);
        double rgba[4]; check_true(sample(&atlas,cells,ops,total,0u,0u,rgba)); check_within(rgba[0],.7154*.5,1./255.); check_within(rgba[3],.7154*.5,1./255.); check_equal(rgba[1],0.); check_equal(rgba[2],0.);
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds constructed dynamic-mask tape before publication excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<g id='glyph2'>"); check_not_null(xml); for (unsigned i = 0; i < 16u+excess; ++i) { xml = tstr_cat(xml,"<rect " TEST_MASK_RECT " fill='red' mask='url(#m)'/>"); check_not_null(xml); }
        xml = tstr_cat(xml,"</g>" TEST_MASK_DYNAMIC TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(font);
    }
    }
    for (unsigned vertical = 0; vertical < 2u; ++vertical) {
    it("ignores object-bounding-box effects for zero-extent geometric bounds while retaining stroke vertical=%u",vertical) {
        xml = tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='{}' fill='none' stroke='red' stroke-width='64' mask='url(#m)'/><mask id='m' width='0'/>" TEST_SVG_END,vertical ? "M96 -768V-640" : "M64 -736H192"); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),false,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].glyph_w,vertical ? 1u : 2u); check_equal(cells[0].glyph_h,vertical ? 2u : 1u);
    }
    }
    for (unsigned separate = 0; separate < 2u; ++separate) {
    it("copies masks into immutable atlas/tape before changing cached documents separate=%u",separate) {
        xml = tstr_dup(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " fill='red' mask='url(#m)'/><rect id='glyph3' " TEST_MASK_RECT " fill='blue' mask='url(#m)'/>" TEST_MASK_DYNAMIC TEST_SVG_END); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,3u,separate ? TEST_SVG_SEPARATE : TEST_SVG_SHARED); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK); check_equal(cleartty_screen_put(&terminal.screen,'M'),CLEARTTY_OK);
        size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)2u); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK); check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK);
        for (unsigned i = 0; i < 2u; ++i) { double rgba[4],k = .2125*cells[i].color[0]/255.+.7154*cells[i].color[1]/255.+.0721*cells[i].color[2]/255.; check_true(sample(&atlas,cells+i,ops,total,0u,0u,rgba)); for (unsigned c = 0; c < 3u; ++c) check_within(rgba[c],c == i*2u ? k : 0.,1./255.); }
    }
    }
    for (unsigned kind = 0; kind < 12u; ++kind) for (unsigned reference = 0; reference < 2u; ++reference) {
    it("retains dynamic luminance and ordered composition across terminal colors kind=%u reference=%u",kind,reference) {
        xml = test_svg_mask_document(kind,reference != 0u); check_not_null(xml); blob = test_svg_font(tstr_to_v(xml),true,2u,0u); check_not_null(blob); check_equal(create(blob,128u,&font),CLEARTTY_OK);
        const cleartty_paint_instruction *ops; uint32_t total; check_equal(cleartty_font_get_paints(font,&ops,&total),CLEARTTY_OK); uint64_t hash = UINT64_C(14695981039346656037); for (size_t i = 0; i < (size_t)total*sizeof(*ops); ++i) hash = (hash^((const uint8_t *)ops)[i])*UINT64_C(1099511628211);
        for (unsigned stage = 0; stage < 4u; ++stage) {
            cleartty_screen_carriage_return(&terminal.screen); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_FG_INDEXED|CLEARTTY_CELL_FG_DEFAULT); terminal.screen.current.foreground = stage == 0u ? UINT32_C(0xff00ffff) : stage == 1u ? UINT32_C(0x40c08080) : stage == 2u ? UINT32_C(0x000000ff) : UINT32_C(0x00000000); terminal.screen.current.flags &= (uint8_t)~(CLEARTTY_CELL_BG_INDEXED|CLEARTTY_CELL_BG_DEFAULT); terminal.screen.current.background = UINT32_C(0x00ffffff); terminal.screen.current.attrs = stage == 2u ? CLEARTTY_ATTR_INVERSE : 0u; check_equal(cleartty_screen_put(&terminal.screen,'A'),CLEARTTY_OK);
            size_t copied,count; cleartty_cell_text cells[8]; cleartty_font_atlas atlas; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); check_equal(cleartty_font_build_row(font,&state,0u,cells,8u,&count),CLEARTTY_OK); check_equal(count,(size_t)1u); check_equal(cells[0].glyph_w,2u); check_equal(cells[0].glyph_h,2u); check_equal(cells[0].bearing_x,(int16_t)1); check_equal(cells[0].bearing_y,(int16_t)0); check_equal(cleartty_font_get_atlas(font,&atlas),CLEARTTY_OK);
            for (unsigned y = 0; y < 2u; ++y) for (unsigned x = 0; x < 2u; ++x) { double rgba[4],rgb[3],alpha; test_svg_mask_expected(kind,x,cells[0].color,rgb,&alpha); check_true(sample(&atlas,cells,ops,total,x,y,rgba)); check_within(rgba[3],alpha,3./255.); for (unsigned c = 0; c < 3u; ++c) check_within(rgba[c],rgb[c]*alpha,3./255.); }
        }
        uint64_t after = UINT64_C(14695981039346656037); for (size_t i = 0; i < (size_t)total*sizeof(*ops); ++i) after = (after^((const uint8_t *)ops)[i])*UINT64_C(1099511628211); check_equal(after,hash);
    }
    }
}
static int image_mask_key_compare(const void *a,const void *b,void *user) {
    (void)user; const vstr *x = a,*y = b; size_t count = x->len < y->len ? x->len : y->len; int order = memcmp(x->data,y->data,count); return order ? order : (x->len > y->len)-(x->len < y->len);
}
suite("SVG image mask document resource ownership and declaration admission") {
    static svg_font *owner; static FT_FaceRec face; static tstr xml,uri; static size_t reserved;
    before_each() {
        owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = cleartty_heap_allocator(); face = (FT_FaceRec){.units_per_EM = 1024u}; owner->face = &face; owner->glyph_work = owner->work_left = UINT64_MAX; reserved = 0u;
        check_equal(map_init_bytes(&owner->ids,sizeof(vstr),_Alignof(vstr),sizeof(unsigned),_Alignof(unsigned),SVG_NODES,image_mask_key_compare,NULL),STL_OK); owner->ids_initialized = true; svg_document_clear(owner);
        uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); check_not_null(uri);
    }
    after_each() {
        owner->temp_bytes -= reserved; svg_document_clear(owner); check_equal(owner->temp_bytes,(size_t)0u); check_equal(owner->memory.bytes,(size_t)0u); check_equal(owner->mask_layout_count,0u); check_equal(owner->mask_source_count,0u); map_destroy(&owner->ids); free(owner); owner = NULL; tstr_free(xml); xml = NULL; tstr_free(uri); uri = NULL;
    }
    for (unsigned initial = 0u; initial < 7u; ++initial) {
    it("resolves omitted image geometry from validated intrinsic metadata initial=%u",initial) {
        static const char *attributes[] = {"","width='128'","height='64'","width='128' height='64'",
            "style='width:128px'","width='128' height='64' style='width:initial'","height='0'"};
        static const unsigned raw_autos[] = {12u,8u,4u,0u,12u,0u,4u};
        static const unsigned used_autos[] = {12u,8u,4u,0u,8u,4u,4u};
        static const double widths[] = {2.,128.,64.,128.,128.,64.,0.},heights[] = {2.,128.,64.,64.,128.,64.,0.};
        xml = tstr_format(TEST_SVG_BEGIN "<image {} href='{}'/>" TEST_SVG_END,attributes[initial],uri); check_not_null(xml);
        check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK);
        check_equal(owner->node_count,2u); const svg_node *n = &owner->nodes[1];
        check_equal(n->image_width,2u); check_equal(n->image_height,2u); check_not_null(n->image_pixels);
        check_equal(n->frame.autos,raw_autos[initial]); check_equal(n->frame.percent,0u);
        svg_style style = svg_definition_style(owner,1u);
        svg_frame selected = svg_frame_style(n,style); check_equal(selected.autos,used_autos[initial]);
        svg_node snapshot; memcpy(&snapshot,n,sizeof(snapshot));
        svg_viewport viewport; bool empty;
        check_equal(svg_frame_view(owner,n,style,NULL,NULL,&viewport,&empty),CLEARTTY_OK);
        check_equal(viewport.width,widths[initial]); check_equal(viewport.height,heights[initial]);
        check_equal(empty,initial == 6u); check_equal(n,&snapshot,sizeof(snapshot));
        check_equal(owner->point_count,0u); check_equal(owner->contour_count,0u); check_equal(owner->vertex_count,0u);
    }
    }
    for (unsigned initial = 0u; initial < 4u; ++initial) {
    it("keeps omitted ellipse radii automatic before deciding to cache paths initial=%u",initial) {
        static const char *attributes[] = {"rx='64'","ry='32'","","rx='64' ry='32'"};
        static const unsigned autos[] = {8u,4u,12u,0u},specified[] = {4u,8u,0u,12u};
        xml = tstr_format(TEST_SVG_BEGIN "<ellipse {} />" TEST_SVG_END,attributes[initial]); check_not_null(xml);
        check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK);
        const svg_node *n = &owner->nodes[1]; check_equal(n->primitive.autos,autos[initial]);
        check_equal(n->primitive.specified,specified[initial]); check_equal(n->primitive.cached,initial == 3u);
        if (initial != 3u) { check_equal(n->points,0u); check_equal(n->contours,0u); check_equal(n->vertices,0u); }
        else check_true(n->points > 0u);
    }
    }
    for (unsigned unused = 0u; unused < 2u; ++unused) {
    it("rejects a corrupt intrinsically sized image even when it is unused unused=%u",unused) {
        xml = tstr_format(TEST_SVG_BEGIN "{}<image href='data:image/png;base64,AAAA'/>{}" TEST_SVG_END,
            unused ? "<defs>" : "",unused ? "</defs>" : ""); check_not_null(xml);
        check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_INVALID_DATA);
    }
    }
    it("preserves the winning geometry property and existing math pool when a new expression cannot be retained") {
        svg_tile_length prior; for (unsigned i = 0u; i < SVG_MATH_DOCUMENT_OPS; ++i) check_equal(svg_math_used_css_length(owner,vstr_from_cstr("calc(25%)"),&prior),CLEARTTY_OK);
        svg_math_op first,last; memcpy(&first,&owner->math_ops[0],sizeof(first)); memcpy(&last,&owner->math_ops[SVG_MATH_DOCUMENT_OPS-1u],sizeof(last));
        xml = tstr_dup(TEST_SVG_BEGIN "<rect style='width:128px;width:calc(50% + 32px)'/>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_CAPACITY_EXCEEDED); check_equal(owner->math_count,(unsigned)SVG_MATH_DOCUMENT_OPS); check_equal(owner->nodes[1].style.geometry[2].value,128.); check_equal(owner->nodes[1].style.geometry[2].math.count,0u); check_equal(&first,&owner->math_ops[0],sizeof(first)); check_equal(&last,&owner->math_ops[SVG_MATH_DOCUMENT_OPS-1u],sizeof(last));
    }
    for (unsigned order = 0u; order < 2u; ++order) for (unsigned important = 0u; important < 3u; ++important) {
    it("selects inline geometry after attributes and honors important source order order=%u important=%u",order,important) {
        const char *style = important == 0u ? "width:64px;width:128px" : important == 1u ? "width:128px!important;width:64px" : "width:64px!important;width:128px!important";
        xml = order ? tstr_format(TEST_SVG_BEGIN "<rect style='{}' width='16' height='128'/>" TEST_SVG_END,style) : tstr_format(TEST_SVG_BEGIN "<rect width='16' height='128' style='{}'/>" TEST_SVG_END,style); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->nodes[1].style.geometry[SVG_GEOM_WIDTH].value,128.); check_equal(owner->nodes[1].primitive.values[2],16.); check_equal(owner->nodes[1].geometry_style,4u); check_equal(owner->nodes[1].style.geometry_important,important ? 4u : 0u);
    }
    }
    it("discards newly compiled ops of a valid losing geometry declaration without disturbing the earlier winning view") {
        xml = tstr_dup(TEST_SVG_BEGIN "<rect style='width:calc(25%)!important;width:calc(50% + 32px)'/>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->math_count,1u); check_equal(owner->nodes[1].style.geometry[2].math.count,1u); double used; check_equal(svg_math_evaluate(owner,owner->nodes[1].style.geometry[2].math,128.,&used),CLEARTTY_OK); check_equal(used,32.);
    }
    for (unsigned bad = 0u; bad < 15u; ++bad) for (unsigned hidden = 0u; hidden < 2u; ++hidden) {
    it("rejects malformed or negative geometry even in losing declarations and unused nodes case=%u hidden=%u",bad,hidden) {
        static const char *declarations[] = {"width:-1px","rx:calc(-1px)","r:auto","x:auto","width:64","width:calc(64)","width:64.px","width:calc(25% + 1deg)","width:1px !bad","width:1px!important!important","width:revert","x1:64px","height:1em","width:calc(1px/0)","width:calc(1px+1px)"};
        xml = tstr_format(TEST_SVG_BEGIN "{}<rect style='width:128px!important;{}'/>{}" TEST_SVG_END,hidden ? "<defs>" : "",declarations[bad],hidden ? "</defs>" : ""); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_INVALID_DATA); check_equal(owner->math_count,0u); check_equal(owner->nodes[hidden ? 2u : 1u].style.geometry[2].value,128.);
    }
    }
    for (unsigned keyword = 0u; keyword < 3u; ++keyword) {
    it("records explicit inherit and non-inherited initial keywords independently keyword=%u",keyword) {
        static const char *keywords[] = {"inherit","initial","unset"}; xml = tstr_format(TEST_SVG_BEGIN "<g style='width:calc(25%)'><rect width='128' style='width:{}'/></g>" TEST_SVG_END,keywords[keyword]); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); svg_style computed = svg_definition_style(owner,2u); check_equal(owner->nodes[2].style.geometry_inherit,keyword ? 0u : 4u); check_equal(computed.geometry[2].unit,keyword ? (unsigned)SVG_TILE_AUTO : (unsigned)SVG_TILE_MATH); check_equal(computed.geometry[2].math.count,keyword ? 0u : 1u);
    }
    }
    it("retains root geometry expressions for child inheritance while charging no glyph work") {
        owner->glyph_work = 0u; xml = tstr_dup("<svg xmlns='http://www.w3.org/2000/svg' style='width:calc(50% + 0px);height:50%'><rect style='width:inherit'/></svg>"); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->viewport.width,512.); check_equal(owner->viewport.height,512.); check_equal(owner->glyph_work,UINT64_C(0)); svg_style computed = svg_definition_style(owner,1u); double value; check_equal(svg_math_evaluate_parse(owner,computed.geometry[2].math,512.,&value),CLEARTTY_OK); check_equal(value,256.); check_equal(owner->glyph_work,UINT64_C(0));
    }
    for (unsigned shape = 0u; shape < 4u; ++shape) for (unsigned math = 0u; math < 2u; ++math) {
    it("retains dynamic basic shape declarations without document path generation or glyph work shape=%u math=%u",shape,math) {
        static const char *tags[] = {"rect","circle","ellipse","line"},*attributes[] = {"x","cx","cx","x1"}; static const unsigned kinds[] = {SVG_RECT,SVG_CIRCLE,SVG_ELLIPSE,SVG_LINE};
        xml = tstr_format(TEST_SVG_BEGIN "<{} {}='{}'/>" TEST_SVG_END,tags[shape],attributes[shape],math ? "calc(25% + 8px)" : "25%"); check_not_null(xml); owner->glyph_work = 0u;
        check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); const svg_node *n = &owner->nodes[1]; check_equal(n->primitive.kind,kinds[shape]); check_equal(n->points,0u); check_equal(n->contours,0u); check_equal(n->vertices,0u); check_equal(owner->point_count,0u); check_equal(owner->contour_count,0u); check_equal(owner->vertex_count,0u); check_equal(owner->glyph_work,UINT64_C(0));
        check_equal(n->primitive.specified,1u); check_equal(n->primitive.percent,math ? 0u : 1u); check_equal(n->primitive.math[0].count,math ? 3u : 0u);
    }
    }
    it("folds context independent shape expressions into existing cached paths") {
        xml = tstr_dup(TEST_SVG_BEGIN "<rect x='calc(2pc)' width='calc(4pc)' height='calc(8pc)'/>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->nodes[1].primitive.kind,(unsigned)SVG_RECT); check_true(owner->nodes[1].primitive.cached); check_equal(owner->nodes[1].points,4u); check_equal(owner->nodes[1].vertices,5u); check_equal(owner->math_count,0u);
    }
    for (unsigned bad = 0u; bad < 10u; ++bad) for (unsigned hidden = 0u; hidden < 2u; ++hidden) {
    it("rejects known malformed basic geometry even when another attribute is dynamic or the node is unused case=%u hidden=%u",bad,hidden) {
        static const char *nodes[] = {"<rect x='25%' width='-1'/>","<rect x='calc(25%)' height='calc(-1px)'/>","<rect x='25%' rx='-1%'/>","<rect x='25%' ry='calc(-1px)'/>","<circle cx='25%' r='calc(-1px)'/>","<ellipse cx='25%' rx='-1'/>","<ellipse cx='25%' ry='-1%'/>","<line x1='25%' x2='calc(25% + 1deg)'/>","<rect x='auto'/>","<ellipse rx='calc(25%*25%)'/>"};
        xml = tstr_format(TEST_SVG_BEGIN "{}{}{}" TEST_SVG_END,hidden ? "<defs>" : "",nodes[bad],hidden ? "</defs>" : ""); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_INVALID_DATA);
    }
    }
    it("defers reference dependent geometry domains in unused definitions without evaluating them at the root") {
        xml = tstr_dup(TEST_SVG_BEGIN "<defs><rect width='calc(1px/sign(50% - 512px))' height='128'/></defs>" TEST_SVG_END); check_not_null(xml); owner->glyph_work = 0u; check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_greater(owner->nodes[2].primitive.math[2].count,0u); check_equal(owner->glyph_work,UINT64_C(0)); check_equal(owner->point_count,0u);
    }
    it("bounds retained dynamic declarations by the document node limit without appending generated points") {
        xml = tstr_dup(TEST_SVG_BEGIN); check_not_null(xml); for (unsigned i = 1u; i < SVG_NODES; ++i) { xml = tstr_cat(xml,"<rect width='calc(25%)' height='calc(25%)'/>"); check_not_null(xml); } xml = tstr_cat(xml,TEST_SVG_END); check_not_null(xml); owner->glyph_work = 0u; check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->node_count,(unsigned)SVG_NODES); check_equal(owner->math_count,2u*(SVG_NODES-1u)); check_equal(owner->point_count,0u); check_equal(owner->vertex_count,0u);
    }
    for (unsigned override = 0u; override < 3u; ++override) {
    it("inherits immutable dash lists and offsets while honoring local none literals and explicit inherit override=%u",override) {
        owner->glyph_work = 0u; const char *local = override == 0u ? "stroke-dasharray='inherit' stroke-dashoffset='inherit'" : override == 1u ? "stroke-dasharray='none' stroke-dashoffset='16'" : "stroke-dasharray='8 16' stroke-dashoffset='calc(1.5625%)'";
        xml = tstr_format(TEST_SVG_BEGIN "<g stroke-dasharray='calc(6.25%) calc(6.25% + 32px)' stroke-dashoffset='calc(-3.125% - 16px)'><path {}/></g>" TEST_SVG_END,local); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); svg_style style = svg_merge_style(owner->nodes[1].style,owner->nodes[2].style); check_equal(owner->glyph_work,UINT64_C(0));
        if (!override) { check_equal((const void *)style.dashes,(const void *)owner->nodes[1].style.dashes); check_equal(style.dash_count,2u); check_true(style.dashes[0].percent); check_false(style.dashes[1].percent); check_equal(style.dash_offset.math.count,owner->nodes[1].style.dash_offset.math.count); }
        else if (override == 1u) { check_equal(style.dash_count,0u); check_null(style.dashes); check_equal(style.dash_offset.math.count,0u); check_equal(style.dash_offset.value,16.); }
        else { check_equal(style.dash_count,2u); check_equal(style.dashes[0].math.count,0u); check_equal(style.dashes[0].value,8.); check_true(style.dash_offset.percent); check_greater(style.dash_offset.math.count,0u); }
        owner->glyph_work = UINT64_MAX; double offset; check_equal(svg_dash_length(owner,style.dash_offset,&offset),CLEARTTY_OK); check_equal(offset,override ? 16. : -48.);
    }
    }
    for (unsigned error = 0u; error < 5u; ++error) {
    it("rolls back a failed dash list append and preserves the prior parsed declaration error=%u",error) {
        static const char *bad[] = {"calc(6.25%) 8 invalid","calc(6.25%),","calc(6.25%) calc(-1px)","calc(6.25%) calc(1deg)","calc(6.25%) min(1px,)"};
        xml = tstr_format(TEST_SVG_BEGIN "<path stroke-dasharray='8 16' style='stroke-dasharray:{}'/>" TEST_SVG_END,bad[error]); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_INVALID_DATA); check_equal(owner->dash_count,2u); check_equal(owner->math_count,0u); check_equal(owner->nodes[1].style.dash_count,2u); check_equal((const void *)owner->nodes[1].style.dashes,(const void *)owner->dashes); check_equal(owner->dashes[0].value,8.); check_equal(owner->dashes[1].value,16.);
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("admits64 computed dash entries and atomically rejects the next entry excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<path stroke-dasharray='8 16' style='stroke-dasharray:"); check_not_null(xml); for (unsigned i = 0u; i < SVG_DASHES+excess; ++i) { xml = tstr_cat(xml,i ? " calc(6.25%)" : "calc(6.25%)"); check_not_null(xml); } xml = tstr_cat(xml,"'/>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); check_equal(owner->dash_count,excess ? 2u : 2u+SVG_DASHES); check_equal(owner->math_count,excess ? 0u : (unsigned)SVG_DASHES); check_equal(owner->nodes[1].style.dash_count,excess ? 2u : (unsigned)SVG_DASHES);
    }
    }
    it("preserves an existing dash expression slice when a replacement fails after appending new expressions") {
        xml = tstr_dup(TEST_SVG_BEGIN "<path stroke-dasharray='calc(3.125%) 16' style='stroke-dasharray:calc(6.25%) 8 invalid'/>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_INVALID_DATA); check_equal(owner->dash_count,2u); check_equal(owner->math_count,1u); check_equal(owner->dashes[0].math.first,0u); check_equal(owner->dashes[0].math.count,1u); double value; check_equal(svg_dash_length(owner,owner->dashes[0],&value),CLEARTTY_OK); check_equal(value,32.);
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("enforces the full4096-value and32768-op document budgets for retained dash expressions excess=%u",excess) {
        owner->glyph_work = 0u; xml = tstr_dup(TEST_SVG_BEGIN); check_not_null(xml);
        for (unsigned group = 0u; group < SVG_DASH_VALUES/SVG_DASHES+excess; ++group) { xml = tstr_cat(xml,"<g stroke-dasharray='"); check_not_null(xml); for (unsigned i = 0u; i < SVG_DASHES; ++i) { xml = tstr_cat(xml,i ? " abs(calc(6.25% + 1px - 1px + 1px))" : "abs(calc(6.25% + 1px - 1px + 1px))"); check_not_null(xml); } xml = tstr_cat(xml,"'/>"); check_not_null(xml); }
        xml = tstr_cat(xml,TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); check_equal(owner->dash_count,(unsigned)SVG_DASH_VALUES); check_equal(owner->math_count,(unsigned)SVG_MATH_DOCUMENT_OPS); check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    it("rolls back dash list pool exhaustion independently of the declaration storage budget") {
        owner->math_count = SVG_MATH_DOCUMENT_OPS-1u; xml = tstr_dup(TEST_SVG_BEGIN "<g stroke-dasharray='calc(6.25%) calc(6.25%)'/>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_CAPACITY_EXCEEDED); check_equal(owner->math_count,(unsigned)SVG_MATH_DOCUMENT_OPS-1u); check_equal(owner->dash_count,0u); check_equal(owner->nodes[1].style.dash_count,0u); check_null(owner->nodes[1].style.dashes);
    }
    for (unsigned order = 0u; order < 2u; ++order) for (unsigned context = 0u; context < 3u; ++context) {
    it("folds marker orientation independently of viewport dimensions attribute order and glyph budget order=%u context=%u",order,context) {
        owner->glyph_work = 0u; xml = tstr_format(TEST_SVG_BEGIN "<marker {} {} {} />" TEST_SVG_END,order ? "orient='calc(50%/25%*45)'" : "markerWidth='calc(12.5%)'",order ? "markerWidth='calc(12.5%)'" : "orient='calc(50%/25%*45)'",context == 0u ? "markerHeight='64'" : context == 1u ? "viewBox='7 -11 256 128' markerHeight='64'" : "viewBox='0 0 0 128' markerHeight='0'"); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->nodes[1].marker.orient,0u); check_equal(owner->nodes[1].marker.angle,1.5707963267948966); check_equal(owner->glyph_work,UINT64_C(0)); check_equal(owner->math_count,1u);
    }
    }
    static const struct { const char *value; double radians; unsigned mode; } literal_orientations[] = {
        {"90",1.5707963267948966,0u},{"90deg",1.5707963267948966,0u},{"90 deg",1.5707963267948966,0u},
        {"90  deg",1.5707963267948966,0u},{"1.deg",.017453292519943295,0u},{"1.e2deg",1.7453292519943295,0u},
        {"100grad",1.5707963267948966,0u},{".25turn",1.5707963267948966,0u},{"1.5707963267948966rad",1.5707963267948966,0u},
        {"+0",0.,0u},{"-0",0.,0u},{" -90deg ",-1.5707963267948966,0u},{"1e-300rad",1e-300,0u},{"auto",0.,1u},{"auto-start-reverse",0.,2u}
    };
    for (unsigned i = 0u; i < sizeof(literal_orientations)/sizeof(*literal_orientations); ++i) {
    it("preserves legacy SVG literal angle spelling radians conversion and automatic orientation case=%u",i) {
        owner->glyph_work = 0u; xml = tstr_format(TEST_SVG_BEGIN "<marker orient='{}'/>" TEST_SVG_END,literal_orientations[i].value); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->nodes[1].marker.orient,literal_orientations[i].mode); double angle = owner->nodes[1].marker.angle; check_within(angle,literal_orientations[i].radians,fabs(literal_orientations[i].radians)*2e-15+1e-323); if (i == 12u) check_greater(angle,0.); check_equal(owner->math_count,0u); check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    for (unsigned order = 0u; order < 2u; ++order) for (unsigned boxed = 0u; boxed < 2u; ++boxed) {
    it("retains marker length declarations without glyph work and resolves refs after either attribute order order=%u boxed=%u",order,boxed) {
        owner->glyph_work = 0u; const char *dimensions = "markerWidth='calc(6.25% + 64px)' markerHeight='calc(6.25%)'",*refs = "refX='calc(25% + 16px)' refY='calc(50% - 16px)'";
        xml = tstr_format(TEST_SVG_BEGIN "<marker {} {} {} />" TEST_SVG_END,order ? refs : dimensions,order ? dimensions : refs,boxed ? "viewBox='7 -11 256 128'" : ""); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->glyph_work,UINT64_C(0)); for (unsigned axis = 0u; axis < 4u; ++axis) check_greater(owner->nodes[1].marker.math[axis].count,0u);
        owner->glyph_work = UINT64_MAX; svg_marker_frame frame; check_equal(svg_marker_layout(owner,&owner->nodes[1].marker,svg_initial_style(),&frame),CLEARTTY_OK); check_false(frame.empty); check_equal(frame.viewport.width,128.); check_equal(frame.viewport.height,64.); check_equal(frame.ref[0],boxed ? 80. : 48.); check_equal(frame.ref[1],boxed ? 48. : 16.);
    }
    }
    for (unsigned keyword = 0u; keyword < 3u; ++keyword) {
    it("preserves marker directional reference keywords with computed dimensions and no stale expression views keyword=%u",keyword) {
        static const char *x[] = {"left","center","right"},*y[] = {"top","center","bottom"}; xml = tstr_format(TEST_SVG_BEGIN "<marker markerWidth='calc(12.5%)' markerHeight='calc(6.25%)' refX='{}' refY='{}'/>" TEST_SVG_END,x[keyword],y[keyword]); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->nodes[1].marker.math[2].count,0u); check_equal(owner->nodes[1].marker.math[3].count,0u); svg_marker_frame frame; check_equal(svg_marker_layout(owner,&owner->nodes[1].marker,svg_initial_style(),&frame),CLEARTTY_OK); check_equal(frame.ref[0],64.*keyword); check_equal(frame.ref[1],32.*keyword);
    }
    }
    for (unsigned order = 0u; order < 2u; ++order) for (unsigned literal = 0u; literal < 2u; ++literal) for (unsigned focal = 0u; focal < 2u; ++focal) {
    it("inherits immutable radial math and resolves focal defaults after local overrides without glyph work order=%u literal=%u focal=%u",order,literal,focal) {
        const char *base = focal ? "<radialGradient id='base' cx='calc(25% + 1px)' cy='calc(50% - 1px)' r='calc(75% + 1px)' fx='calc(10% + 1px)'/>" : "<radialGradient id='base' cx='calc(25% + 1px)' cy='calc(50% - 1px)' r='calc(75% + 1px)'/>";
        const char *derived = literal ? "<radialGradient id='p' href='#base' cx='.75'/>" : "<radialGradient id='p' href='#base' cx='calc(50% + 1px)'/>";
        owner->glyph_work = 0u; xml = tstr_format(TEST_SVG_BEGIN "{}{}" TEST_SVG_END,order ? derived : base,order ? base : derived); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->glyph_work,UINT64_C(0));
        unsigned index = order ? 1u : 2u; const svg_gradient *gradient = &owner->nodes[index].gradient; check_equal(gradient->math[0].count == 0u,literal != 0u);
        if (!focal) { check_equal(&gradient->math[3],&gradient->math[0],sizeof(gradient->math[0])); check_equal(gradient->vector[3],gradient->vector[0]); }
        check_equal(&gradient->math[4],&gradient->math[1],sizeof(gradient->math[1])); owner->glyph_work = UINT64_MAX;
        double values[6]; check_equal(svg_gradient_coordinates(owner,&owner->nodes[index],values),CLEARTTY_OK); check_equal(values[0],literal ? .75 : 1.5); check_equal(values[1],-.5); check_equal(values[2],1.75); check_equal(values[3],focal ? 1.1 : values[0]); check_equal(values[4],values[1]); check_equal(values[5],0.);
    }
    }
    for (unsigned radial = 0u; radial < 2u; ++radial) {
    it("does not copy coordinate math across incompatible gradient types radial=%u",radial) {
        owner->glyph_work = 0u; xml = radial ? tstr_dup(TEST_SVG_BEGIN "<linearGradient id='base' gradientUnits='userSpaceOnUse' x1='calc(25% + 1px)'/><radialGradient id='p' href='#base'/>" TEST_SVG_END) : tstr_dup(TEST_SVG_BEGIN "<radialGradient id='base' gradientUnits='userSpaceOnUse' cx='calc(25% + 1px)'/><linearGradient id='p' href='#base'/>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_false(owner->nodes[2].gradient.object); for (unsigned i = 0u; i < 6u; ++i) check_equal(owner->nodes[2].gradient.math[i].count,0u); check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    for (unsigned radial = 0u; radial < 2u; ++radial) {
    it("defers reference-dependent gradient domains until their actual use radial=%u",radial) {
        owner->glyph_work = 0u; xml = tstr_format(TEST_SVG_BEGIN "<{} id='p' {}='calc(64px/sign(50% - 512px))'/>" TEST_SVG_END,radial ? "radialGradient" : "linearGradient",radial ? "r" : "x2"); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->glyph_work,UINT64_C(0)); owner->nodes[1].gradient.object = false; owner->glyph_work = UINT64_MAX; double values[6] = {0}; check_equal(svg_gradient_coordinates(owner,&owner->nodes[1],values),CLEARTTY_INVALID_DATA);
    }
    }
    for (unsigned em = 0u; em < 3u; ++em) for (unsigned order = 0u; order < 2u; ++order) {
    it("resolves outer SVG dimensions from the actual em square independently of root attribute order em=%u order=%u",em,order) {
        static const unsigned units[] = {512u,1000u,2048u}; face.units_per_EM = (FT_UShort)units[em]; svg_document_clear(owner); owner->glyph_work = 0u;
        xml = tstr_dup(order ? "<svg xmlns='http://www.w3.org/2000/svg' viewBox='11 13 256 128' preserveAspectRatio='none' height='50%' width='calc(25% + 128px)'/>" : "<svg xmlns='http://www.w3.org/2000/svg' width='calc(25% + 128px)' height='50%' preserveAspectRatio='none' viewBox='11 13 256 128'/>"); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->viewport.width,units[em]*.25+128.); check_equal(owner->viewport.height,units[em]*.5); check_true(owner->viewport.has_box); check_true(owner->viewport.none); check_equal(owner->viewport.box[0],11.); check_equal(owner->viewport.box[1],13.); check_equal(owner->math_count,3u); check_equal(owner->nodes[0].style.geometry[SVG_GEOM_WIDTH].math.count,3u); check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    static const char *bad_root[] = {"height='calc(50% - 512px)'","height='calc(25% - 512px)'","height='calc(64px/sign(50% - 512px))'","height='calc(1deg)'","height='calc(100%*1000000)'","viewBox='0 0 -1 128'","preserveAspectRatio='none bad'","style='unknown-property:1'"};
    for (unsigned i = 0u; i < sizeof(bad_root)/sizeof(*bad_root); ++i) for (unsigned order = 0u; order < 2u; ++order) {
    it("keeps the prior root viewport unchanged on dimension viewBox aspect or inline-style admission errors case=%u order=%u",i,order) {
        svg_viewport original; memcpy(&original,&owner->viewport,sizeof(original)); xml = order ? tstr_format("<svg xmlns='http://www.w3.org/2000/svg' {} width='50%'/>",bad_root[i]) : tstr_format("<svg xmlns='http://www.w3.org/2000/svg' width='50%' {}/>",bad_root[i]); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),i == 4u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA); check_equal(&owner->viewport,&original,sizeof(original)); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned axis = 0u; axis < 2u; ++axis) {
    it("retains the initial em dimension when only the other outer dimension is specified axis=%u",axis) {
        xml = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' {}='50%'/>",axis ? "height" : "width"); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->viewport.width,axis ? 1024. : 512.); check_equal(owner->viewport.height,axis ? 512. : 1024.);
    }
    }
    it("keeps gradient and raster owners distinct through inherited mixed slices and repeated document replacement") {
        xml = tstr_format(TEST_SVG_BEGIN "<g style='mask-image:linear-gradient(calc(45deg + .125turn),red calc(10% + 1px),calc(25% + 1px),currentColor),url({}),url(#m),none;mask-size:128px;mask-mode:luminance,alpha'><rect " TEST_MASK_RECT " style='color:blue;mask-image:inherit;mask-size:inherit;mask-mode:inherit'/></g><mask id='m'><rect width='1' height='1'/></mask>" TEST_SVG_END,uri); check_not_null(xml);
        for (unsigned run = 0; run < 64u; ++run) {
            check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->css_linear_count,1u); check_equal(owner->css_stop_count,3u); check_equal(owner->math_count,6u); check_equal(owner->mask_source_count,4u); check_true(owner->css_stops[1].hint);
            svg_style parent = owner->nodes[1].style,child = svg_merge_style(parent,owner->nodes[2].style); check_true(parent.mask_sources == child.mask_sources); check_equal(parent.mask_sources[0].kind,SVG_SOURCE_LINEAR); check_equal(parent.mask_sources[0].reference,0u); check_null(parent.mask_sources[0].name); check_null(parent.mask_sources[0].pixels); check_equal(parent.mask_sources[1].kind,SVG_SOURCE_RASTER); check_not_null(parent.mask_sources[1].pixels); check_equal(parent.mask_sources[2].kind,SVG_SOURCE_LOCAL); check_equal(owner->nodes[parent.mask_sources[2].reference].type,SVG_MASK_NODE); check_equal(parent.mask_sources[3].kind,SVG_SOURCE_NONE); check_equal(child.color.kind,SVG_FIXED); check_equal(child.color.rgb[2],1.); check_equal(owner->css_stops[2].color.kind,SVG_CURRENT); check_equal(owner->temp_bytes,tstr_len(uri)+1u+16u);
            svg_document_clear(owner); check_equal(owner->css_linear_count,0u); check_equal(owner->css_stop_count,0u); check_equal(owner->math_count,0u); check_equal(owner->temp_bytes,(size_t)0u); check_equal(owner->memory.bytes,(size_t)0u); check_equal(map_size(&owner->ids),(size_t)0u);
        }
    }
    for (unsigned cycle = 0; cycle < 2u; ++cycle) {
    it("walks only local mask references while preserving local cycle detection beside gradients cycle=%u",cycle) {
        xml = tstr_format(TEST_SVG_BEGIN "<g style='mask-image:linear-gradient(red,blue),url(#m)'/><mask id='m'><g style='mask-image:linear-gradient(currentColor,transparent){}'/></mask>" TEST_SVG_END,cycle ? ",url(#m)" : ""); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),cycle ? CLEARTTY_INVALID_DATA : CLEARTTY_OK); check_equal(owner->css_linear_count,2u);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds expanded gradient stops through full XML and clears even partial document pools excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<defs><g style='mask-image:linear-gradient("); check_not_null(xml); for (unsigned i = 0; i < SVG_STOPS+excess; ++i) { xml = tstr_append_format(xml,"{}currentColor calc(10% + 1px)",i ? "," : ""); check_not_null(xml); } xml = tstr_cat(xml,")'/></defs>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); check_equal(owner->css_stop_count,excess ? 0u : (unsigned)SVG_STOPS); check_equal(owner->math_count,excess ? 0u : (unsigned)SVG_STOPS*3u);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds the flattened gradient stop pool even for superseded declarations excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<defs><g style='"); check_not_null(xml); for (unsigned i = 0; i < SVG_CSS_STOPS/2u+excess; ++i) { xml = tstr_cat(xml,"mask-image:linear-gradient(red,currentColor);"); check_not_null(xml); } xml = tstr_cat(xml,"mask-image:none'/></defs>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); check_equal(owner->css_stop_count,(unsigned)SVG_CSS_STOPS); check_equal(owner->css_linear_count,(unsigned)SVG_CSS_STOPS/2u);
    }
    }
    it("shares selected resource storage through computed inheritance and releases every document replacement") {
        xml = tstr_format(TEST_SVG_BEGIN "<g style='mask-image:url({});mask-position:calc(10% + 1px),right,center;mask-size:calc(25%*2);mask-repeat:round'><rect " TEST_MASK_RECT " style='mask-image:inherit;mask-position:inherit;mask-size:auto;mask-repeat:inherit'/></g>" TEST_SVG_END,uri); check_not_null(xml);
        for (unsigned run = 0; run < 64u; ++run) {
            check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_OK); check_equal(owner->mask_source_count,1u); check_equal(owner->mask_sources[0].width,2u); check_equal(owner->mask_sources[0].height,2u); check_not_null(owner->mask_sources[0].pixels); check_equal(owner->temp_bytes,tstr_len(uri)+1u+16u);
            svg_style parent = owner->nodes[1].style,child = svg_merge_style(parent,owner->nodes[2].style); check_true(child.mask_sources == parent.mask_sources); check_true(child.mask_layout[SVG_LAYOUT_POSITION].values == parent.mask_layout[SVG_LAYOUT_POSITION].values); check_equal(child.mask_layout[SVG_LAYOUT_POSITION].count,3u); check_equal(child.mask_layout[SVG_LAYOUT_SIZE].count,1u); check_equal(child.mask_layout[SVG_LAYOUT_SIZE].values[0].size.axis[0].unit,SVG_TILE_AUTO); check_equal(child.mask_layout[SVG_LAYOUT_REPEAT].values[0].repeat[0],SVG_TILE_ROUND);
            check_equal(owner->math_count,6u); svg_document_clear(owner); check_equal(owner->temp_bytes,(size_t)0u); check_equal(owner->memory.bytes,(size_t)0u); check_equal(owner->math_count,0u); check_equal(map_size(&owner->ids),(size_t)0u);
        }
    }
    for (unsigned selected_bad = 0; selected_bad < 2u; ++selected_bad) {
    it("decodes selected resources on unused nodes and never decodes superseded declarations selected_bad=%u",selected_bad) {
        const char *bad = "data:image/png;base64,AA=="; xml = tstr_format(TEST_SVG_BEGIN "<defs><g style='mask-image:url({});mask-image:url({})'/></defs>" TEST_SVG_END,selected_bad ? uri : bad,selected_bad ? bad : uri); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),selected_bad ? CLEARTTY_INVALID_DATA : CLEARTTY_OK); check_equal(owner->mask_source_count,2u); check_null(owner->mask_sources[0].pixels); if (!selected_bad) check_not_null(owner->mask_sources[1].pixels);
    }
    }
    for (unsigned kind = 0; kind < 4u; ++kind) {
    it("preserves source ownership on URI/decode/work/peak-memory admission failures kind=%u",kind) {
        xml = tstr_format(TEST_SVG_BEGIN "<g style='mask-image:url({})'/>" TEST_SVG_END,uri); check_not_null(xml); size_t payload = tstr_len(uri)-(size_t)(strchr(uri,',')-uri)-1u;
        if (kind == 0u) reserved = SVG_TEMP_BYTES-tstr_len(uri);
        else if (kind == 1u) owner->work_left = 0u;
        else reserved = SVG_TEMP_BYTES-(tstr_len(uri)+1u+payload+sizeof(test_raster_png)+16u)+(kind == 3u ? 1u : 0u);
        owner->temp_bytes = reserved; check_equal(svg_parse_document(owner,tstr_to_v(xml)),kind == 2u ? CLEARTTY_OK : CLEARTTY_CAPACITY_EXCEEDED); check_equal(owner->temp_bytes,reserved+(kind == 0u ? 0u : tstr_len(uri)+1u+(kind == 2u ? 16u : 0u))); if (kind == 2u) check_not_null(owner->mask_sources[0].pixels); else check_null(owner->mask_sources[0].pixels);
    }
    }
    for (unsigned kind = 0; kind < SVG_LAYOUT_COUNT; ++kind) for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds all layout list lengths even when unused kind=%u excess=%u",kind,excess) {
        static const char *names[] = {"mask-position","mask-size","mask-repeat","mask-origin","mask-clip"},*values[] = {"center","auto","repeat","fill-box","no-clip"}; xml = tstr_format(TEST_SVG_BEGIN "<defs><g style='{}:",names[kind]); check_not_null(xml); for (unsigned i = 0; i < SVG_MASK_LAYERS+excess; ++i) { xml = tstr_append_format(xml,"{}{}",i ? "," : "",values[kind]); check_not_null(xml); } xml = tstr_cat(xml,"'/></defs>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds the aggregate layout declaration pool without overwriting earlier immutable slices excess=%u",excess) {
        xml = tstr_dup(TEST_SVG_BEGIN "<defs><g style='"); check_not_null(xml); for (unsigned i = 0; i < SVG_MASK_VALUES/SVG_MASK_LAYERS+excess; ++i) { xml = tstr_cat(xml,"mask-position:"); check_not_null(xml); for (unsigned j = 0; j < SVG_MASK_LAYERS; ++j) { xml = tstr_append_format(xml,"{}left",j ? "," : ""); check_not_null(xml); } xml = tstr_cat(xml,";"); check_not_null(xml); } xml = tstr_cat(xml,"'/></defs>" TEST_SVG_END); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); check_equal(owner->mask_layout_count,(unsigned)SVG_MASK_VALUES); check_equal(owner->mask_layout_values[0].position[0].fraction,0.);
    }
    }
    static const char *bad_layout[] = {"mask-position:left,","mask-position:inherit,left","mask-size:cover auto","mask-repeat:repeat-y repeat","mask-origin:no-clip","mask-clip:margin-box","mask:url(data:image/png;base64,AA==) / cover","mask:center /","mask:center/auto/auto","mask:left top center","mask:repeat space round","mask:no-clip no-clip","mask:fill-box stroke-box no-clip","mask:no-clip fill-box stroke-box","mask:fill-box stroke-box view-box","mask:center/contain auto","mask:alpha luminance","mask:repeat / auto","mask:url(#missing) 0/auto"};
    for (unsigned i = 0; i < sizeof(bad_layout)/sizeof(*bad_layout); ++i) {
    it("rejects malformed list/shorthand grammar and missing references with cleanup case=%u",i) {
        xml = tstr_format(TEST_SVG_BEGIN "<defs><g style='{}'/></defs>" TEST_SVG_END,bad_layout[i]); check_not_null(xml); check_equal(svg_parse_document(owner,tstr_to_v(xml)),CLEARTTY_INVALID_DATA);
    }
    }
}
suite("SVG retained-surface admission and ownership") {
    static svg_font *owner; static svg_surface surface,discarded; static svg_program program; static svg_raster raster;
    before_each() {
        owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = cleartty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX;
        surface = (svg_surface){.width = 1u,.height = 1u,.expression = UINT_MAX}; surface.pixels = calloc(SVG_CHANNELS,sizeof(float)); check_not_null(surface.pixels); owner->temp_bytes = SVG_CHANNELS*sizeof(float);
        discarded = (svg_surface){.width = 1u,.height = 1u,.expression = UINT_MAX}; program = (svg_program){.width = 1u,.height = 1u}; raster = (svg_raster){0};
    }
    after_each() { svg_raster_destroy(&raster); svg_surface_dispose(owner,&discarded); svg_surface_dispose(owner,&surface); svg_program_dispose(owner,&program); check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits exactly64 planes and enforces stacked atlas height without partial pixels excess=%u",excess) {
        for (unsigned i = 0; i < 32u; ++i) { surface.pixels[0] = .25f; surface.pixels[SVG_FIXED_WEIGHT] = surface.pixels[SVG_FOREGROUND_WEIGHT] = .25f; check_equal(svg_surface_flush(owner,&program,&surface),CLEARTTY_OK); }
        check_equal(program.plane_count,64u); check_equal(program.count,63u);
        check_equal(svg_program_raster(owner,&program,&surface,0u,0u,1u,1u,excess ? 63u : 64u,&raster),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        if (excess) check_null(raster.pixels); else { check_equal(raster.planes,64u); check_equal(raster.instruction_count,64u); check_equal(raster.instructions[0].c,32u*16u+31u*32u); }
        surface.pixels[SVG_FOREGROUND_WEIGHT] = 1.f; check_equal(svg_surface_flush(owner,&program,&surface),CLEARTTY_CAPACITY_EXCEEDED);
    }
    }
    it("admits exactly64 operations and rejects a further scalar boundary") {
        for (unsigned i = 0; i < 32u; ++i) { surface.pixels[0] = surface.pixels[SVG_FIXED_WEIGHT] = .5f; check_equal(svg_surface_flush(owner,&program,&surface),CLEARTTY_OK); }
        const float half = .5f; check_equal(svg_surface_filter(owner,&program,&surface,&half),CLEARTTY_OK); check_equal(program.count,64u); check_equal(program.plane_count,33u);
        check_equal(svg_program_raster(owner,&program,&surface,0u,0u,1u,1u,64u,&raster),CLEARTTY_OK); check_equal(raster.instruction_count,65u);
        check_equal(svg_surface_filter(owner,&program,&surface,&half),CLEARTTY_CAPACITY_EXCEEDED);
    }
    it("prunes unreachable intermediate planes and remaps reachable register/plane indices") {
        discarded.pixels = calloc(SVG_CHANNELS,sizeof(float)); check_not_null(discarded.pixels); owner->temp_bytes += SVG_CHANNELS*sizeof(float);
        discarded.pixels[2] = discarded.pixels[SVG_FIXED_WEIGHT] = 1.f; check_equal(svg_surface_flush(owner,&program,&discarded),CLEARTTY_OK);
        surface.pixels[0] = surface.pixels[SVG_FIXED_WEIGHT] = 1.f; check_equal(svg_surface_flush(owner,&program,&surface),CLEARTTY_OK);
        check_equal(svg_program_raster(owner,&program,&surface,0u,0u,1u,1u,1u,&raster),CLEARTTY_OK); check_equal(raster.planes,1u); check_equal(raster.instruction_count,2u);
        const cleartty_paint_instruction expected[] = {{CLEARTTY_PAINT_HEADER,1u,1u,16u},{CLEARTTY_PAINT_SRGB_SAMPLE,0u,UINT_MAX,0u}}; check_equal(raster.instructions,expected,sizeof(expected)); const uint8_t red[] = {255,0,0,255}; check_equal(raster.pixels,red,sizeof(red));
    }
    for (unsigned region_object = 0; region_object < 2u; ++region_object) for (unsigned content_object = 0; content_object < 2u; ++content_object) {
    it("maps default regions independently from content units through a skewed target/viewBox region=%u content=%u",region_object,content_object) {
        svg_node *mask = &owner->nodes[0],*subject = &owner->nodes[1]; mask->type = SVG_MASK_NODE; mask->mask_object = region_object != 0u; mask->mask_content_object = content_object != 0u; mask->frame.x = mask->frame.y = -.1; mask->frame.viewport.width = mask->frame.viewport.height = 1.2; mask->frame.percent = 15u;
        subject->type = SVG_SHAPE; subject->matrix = svg_identity(); check_equal(svg_path(owner,subject,vstr_from_cstr("M10 20H40V60H10Z")),CLEARTTY_OK); owner->viewport = (svg_viewport){.width = 200.,.height = 100.,.box = {0.,0.,100.,50.},.has_box = true};
        const svg_matrix parent = {2.,1.,-1.,3.,7.,-5.},object_content = {60.,40.,-30.,120.,47.,45.},object_region = {60.,40.,-30.,120.,37.,36.},user_region = {2.,1.,-1.,3.,-18.,-10.};
        svg_mask_frame frame; unsigned visits = 0u; check_equal(svg_mask_region(owner,0u,1u,false,parent,svg_initial_style(),&visits,&frame),CLEARTTY_OK); check_false(frame.ignored);
        const svg_matrix *expected_content = content_object ? &object_content : &parent,*expected_region = region_object ? &object_region : &user_region;
        check_within(frame.content.xx,expected_content->xx,1e-12); check_within(frame.content.xy,expected_content->xy,1e-12); check_within(frame.content.yx,expected_content->yx,1e-12); check_within(frame.content.yy,expected_content->yy,1e-12); check_within(frame.content.dx,expected_content->dx,1e-12); check_within(frame.content.dy,expected_content->dy,1e-12);
        check_within(frame.region.xx,expected_region->xx,1e-12); check_within(frame.region.xy,expected_region->xy,1e-12); check_within(frame.region.yx,expected_region->yx,1e-12); check_within(frame.region.yy,expected_region->yy,1e-12); check_within(frame.region.dx,expected_region->dx,1e-12); check_within(frame.region.dy,expected_region->dy,1e-12);
        check_within(frame.width,region_object ? 1.2 : 120.,1e-12); check_within(frame.height,region_object ? 1.2 : 60.,1e-12); check_equal(frame.viewport.width,content_object ? 1. : 200.); check_equal(frame.viewport.height,content_object ? 1. : 100.); check_equal(frame.viewport.has_box,content_object ? false : true);
    }
    }
    it("rejects exhausted temporary-memory/work budgets before retaining an expression") {
        surface.pixels[0] = surface.pixels[SVG_FIXED_WEIGHT] = 1.f; owner->glyph_work = 15u;
        check_equal(svg_surface_flush(owner,&program,&surface),CLEARTTY_CAPACITY_EXCEEDED); check_equal(surface.expression,UINT_MAX); check_equal(program.count,0u); check_equal(program.plane_count,0u);
        owner->glyph_work = UINT64_MAX; size_t reserved = SVG_TEMP_BYTES-owner->temp_bytes-3u; owner->temp_bytes += reserved;
        check_equal(svg_surface_flush(owner,&program,&surface),CLEARTTY_CAPACITY_EXCEEDED); owner->temp_bytes -= reserved; check_null(surface.maximum); check_equal(program.count,0u); check_equal(program.plane_count,0u);
    }
    for (unsigned op = 0; op < 4u; ++op) {
    it("bounds dynamic mask coverage without underestimating subtract/exclude or untouched pixels op=%u",op) {
        free(surface.pixels); owner->temp_bytes -= SVG_CHANNELS*sizeof(float); surface.width = discarded.width = program.width = 2u; surface.pixels = calloc(2u*SVG_CHANNELS,sizeof(float)); discarded.pixels = calloc(2u*SVG_CHANNELS,sizeof(float)); check_not_null(surface.pixels); check_not_null(discarded.pixels); owner->temp_bytes += 4u*SVG_CHANNELS*sizeof(float);
        for (unsigned c = 0; c < 4u; ++c) surface.pixels[c] = .25f; discarded.pixels[SVG_FOREGROUND_WEIGHT] = 1.f; check_equal(svg_surface_coverage(owner,&program,&surface,true),CLEARTTY_OK); check_equal(svg_surface_coverage(owner,&program,&discarded,false),CLEARTTY_OK); check_equal(svg_surface_mask_composite(owner,&program,&surface,&discarded,op),CLEARTTY_OK); check_equal(svg_surface_alpha(&discarded,1u),0.f);
        for (unsigned i = 0; i <= 16u; ++i) { double d = i/16.,expected = op == 0u ? .25+.75*d : op == 1u ? .25*(1.-d) : op == 2u ? .25*d : .25*(1.-d)+.75*d; check_greater_equal((double)svg_surface_alpha(&discarded,0u),expected); }
        check_equal(program.ops[discarded.expression].kind,(uint32_t)CLEARTTY_PAINT_COMPOSITE); check_equal(svg_program_raster(owner,&program,&discarded,0u,0u,2u,1u,64u,&raster),CLEARTTY_OK);
    }
    }
    for (unsigned failure = 0; failure < 3u; ++failure) {
    it("cleans partial mask conversion on exhausted work/plane storage/instruction capacity failure=%u",failure) {
        surface.pixels[SVG_FOREGROUND_WEIGHT] = 1.f;
        if (!failure) { owner->glyph_work = 15u; check_equal(svg_surface_coverage(owner,&program,&surface,false),CLEARTTY_CAPACITY_EXCEEDED); check_equal(surface.expression,UINT_MAX); check_equal(program.count,0u); }
        else { check_equal(svg_surface_flush(owner,&program,&surface),CLEARTTY_OK); unsigned original = surface.expression; if (failure == 1u) { size_t reserved = SVG_TEMP_BYTES-owner->temp_bytes-3u; owner->temp_bytes += reserved; cleartty_status status = svg_surface_coverage(owner,&program,&surface,false); owner->temp_bytes -= reserved; check_equal(status,CLEARTTY_CAPACITY_EXCEEDED); } else { program.count = CLEARTTY_PAINT_MAX_OPS; check_equal(svg_surface_coverage(owner,&program,&surface,false),CLEARTTY_CAPACITY_EXCEEDED); } check_equal(surface.expression,original); }
        check_null(raster.pixels);
    }
    }
    it("rejects mask composite admission without committing a destination register") {
        discarded.pixels = calloc(SVG_CHANNELS,sizeof(float)); check_not_null(discarded.pixels); owner->temp_bytes += SVG_CHANNELS*sizeof(float); for (unsigned c = 0; c < 4u; ++c) { surface.pixels[c] = .25f; discarded.pixels[c] = .75f; } check_equal(svg_surface_flush(owner,&program,&surface),CLEARTTY_OK); check_equal(svg_surface_flush(owner,&program,&discarded),CLEARTTY_OK); unsigned original = discarded.expression; program.count = CLEARTTY_PAINT_MAX_OPS;
        check_equal(svg_surface_mask_composite(owner,&program,&surface,&discarded,SVG_MASK_EXCLUDE),CLEARTTY_CAPACITY_EXCEEDED); check_equal(discarded.expression,original); check_equal(svg_surface_mask_composite(owner,&program,&surface,&discarded,99u),CLEARTTY_INVALID_DATA); check_equal(discarded.expression,original); check_null(raster.pixels);
    }
    it("keeps untouched pixels out of dynamic coverage envelopes") {
        free(surface.pixels); owner->temp_bytes -= SVG_CHANNELS*sizeof(float); surface.width = program.width = 2u; surface.pixels = calloc(2u*SVG_CHANNELS,sizeof(float)); check_not_null(surface.pixels); owner->temp_bytes += 2u*SVG_CHANNELS*sizeof(float);
        surface.pixels[0] = surface.pixels[SVG_FIXED_WEIGHT] = .5f; check_equal(svg_surface_flush(owner,&program,&surface),CLEARTTY_OK); check_equal(svg_surface_alpha(&surface,1u),0.f); check_greater(svg_surface_alpha(&surface,0u),.5f);
    }
}
