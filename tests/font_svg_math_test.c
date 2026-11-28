#include "../src/font/svg_math.h"
#include "../src/font/svg_tiles.h"
#include <tinytest.h>
#include <core/fmt.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static gty_svg_font *owner;
suite("absolute SVG user-unit length mathematics") {
    static tstr text;
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; tstr_free(text); text = NULL; }
    static const struct { const char *source; double value; unsigned unit; } css_geometry_values[] = {
        {"0",0.,GTY_SVG_TILE_LENGTH},{"-0",0.,GTY_SVG_TILE_LENGTH},{"96px",96.,GTY_SVG_TILE_LENGTH},{"1in",96.,GTY_SVG_TILE_LENGTH},{"calc(2*64px)",128.,GTY_SVG_TILE_LENGTH},{"calc(0px)",0.,GTY_SVG_TILE_LENGTH},{"50%",.5,GTY_SVG_TILE_PERCENT},{"calc(50% + 8px)",0.,GTY_SVG_TILE_MATH},{"calc(50%*1deg/1deg)",0.,GTY_SVG_TILE_MATH},{"calc(2px*64px/1px)",128.,GTY_SVG_TILE_LENGTH}
    };
    for (unsigned i = 0u; i < sizeof(css_geometry_values)/sizeof(*css_geometry_values); ++i) {
    it("uses CSS length percentage grammar and folds known geometry expressions case=%u",i) {
        owner->glyph_work = 0u; gty_svg_tile_length result; check_equal(gty_svg_math_used_css_length(owner,vstr_from_cstr(css_geometry_values[i].source),&result),GTY_OK); check_equal(result.unit,css_geometry_values[i].unit); check_equal(result.value,css_geometry_values[i].value); check_equal(owner->glyph_work,UINT64_C(0));
        if (result.unit == GTY_SVG_TILE_MATH) { check_greater(result.math.count,0u); double used; check_equal(gty_svg_math_evaluate_parse(owner,result.math,128.,&used),GTY_OK); check_equal(used,i == 7u ? 72. : 64.); }
        else check_equal(result.math.count,0u);
    }
    }
    static const char *bad_css_geometry[] = {"64","64.","64.px","calc(64)","calc(0)","calc(64px/1px)","calc(1deg)","calc(25%*25%)","1em","auto","inherit","calc(1px/0)","calc(1px+1px)","64 px"};
    for (unsigned i = 0u; i < sizeof(bad_css_geometry)/sizeof(*bad_css_geometry); ++i) {
    it("rejects nonzero unitless CSS geometry and invalid typed syntax atomically case=%u",i) {
        gty_svg_tile_length original,result; memset(&result,0x5a,sizeof(result)); memcpy(&original,&result,sizeof(result)); check_equal(gty_svg_math_used_css_length(owner,vstr_from_cstr(bad_css_geometry[i]),&result),GTY_INVALID_DATA); check_equal(&result,&original,sizeof(result)); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned failure = 0u; failure < 5u; ++failure) {
    it("evaluates root declaration bytecode using only parse work with atomic output case=%u",failure) {
        gty_svg_tile_length declaration; check_equal(gty_svg_math_used_css_length(owner,vstr_from_cstr(failure == 2u ? "calc(1px/sign(50% - 512px))" : "calc(50% + 8px)"),&declaration),GTY_OK); uint64_t charge = (uint64_t)declaration.math.count*8u; owner->glyph_work = 0u; owner->work_left = failure == 1u ? charge-1u : charge;
        gty_svg_math_view view = declaration.math; if (failure == 3u) view.count = 0u; double value = 1234.; unsigned checkpoint = owner->math_count;
        check_equal(gty_svg_math_evaluate_parse(owner,view,failure == 4u ? 1e13 : 1024.,&value),failure == 0u ? GTY_OK : failure == 1u ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_DATA); check_equal(value,failure ? 1234. : 520.); check_equal(owner->glyph_work,UINT64_C(0)); check_equal(owner->math_count,checkpoint); check_equal(owner->work_left,failure == 1u ? charge-1u : failure >= 3u ? charge : UINT64_C(0));
    }
    }
    static const struct { const char *source; double value; } values[] = {
        {"0",0},{"-0",0},{"128",128},{"  +128.  ",128},{"128.px",128},{".5",.5},{"1.e2px",100},
        {"1in",96},{"2.54cm",96},{"25.4mm",96},{"101.6Q",96},{"72pt",96},{"6pc",96},{"96PX",96},
        {"calc(1in - 32px)",64},{"calc(-8in)",-768},{"calc(2*64)",128},{"calc(pi)",3.14159265358979323846},
        {"calc(log(e)*128px)",128},{"min(2in,8pc)",128},{"max(1in,8pc)",128},
        {"clamp(1in,8pc,2in)",128},{"clamp(none,128px,none)",128},{"abs(-8pc)",128},
        {"calc(sign(-1deg)*128px)",-128},{"hypot(76.8px,102.4px)",128},
        {"round(nearest,127px,64px)",128},{"round(up,1.5)",2},{"mod(-32px,96px)",64},{"rem(160px,96px)",64},
        {"calc(pow(2,7)*1px)",128},{"calc(sqrt(16384)*1px)",128},{"calc(log(65536,2)*8px)",128},
        {"calc(exp(0)*128px)",128},{"calc(sin(90deg)*128px)",128},{"sin(90deg)",1},
        {"calc(cos(atan2(0px,1px))*128px)",128},{"calc(tan(atan(1))*128px)",128},
        {"calc(sin(asin(.5))*128px)",64},{"calc(cos(acos(.5))*128px)",64},
        {"calc(1000000*10px)",1e7},{"-10000000px",-1e7},{"1e-300px",1e-300},{"calc(pow(1e-160,2)*1px)",1e-320}
    };
    for (unsigned i = 0u; i < sizeof(values)/sizeof(*values); ++i) {
    it("folds absolute units and typed math without retaining bytecode case=%u",i) {
        owner->math_count = GTY_SVG_MATH_DOCUMENT_OPS; double result = 1234.;
        check_equal(gty_svg_length(owner,vstr_from_cstr(values[i].source),&result),GTY_OK);
        check_within(result,values[i].value,fabs(values[i].value)*2e-15+1e-323); if (values[i].value > 0.) check_greater(result,0.); else if (values[i].value < 0.) check_less(result,0.);
        check_equal(owner->math_count,(unsigned)GTY_SVG_MATH_DOCUMENT_OPS); check_equal(owner->glyph_work,UINT64_MAX);
    }
    }
    static const char *bad[] = {"","px","pi","e","10%","0%","calc(0%)","calc(50% - 50% + 1px)","calc(sign(0%)*1px)",
        "calc(1px + 1)","calc(1deg)","asin(1)","atan2(1px,1px)","calc(1px*1px)","1em","1vw","1 px","1px2px",
        "calc(1px/0)","calc(sqrt(-1)*1px)","calc(tan(90deg)*1px)","calc(pi%*1px)","calc(128.px)","calc(1.px + 1px)",
        "calc(1px/**/+/**/1px)","calc(1px+1px)","calc(1px) trailing","calc(1s)","min(1px,1deg)"};
    for (unsigned i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("rejects missing contexts syntax types and domains without a numeric output case=%u",i) {
        double result = 1234.; check_equal(gty_svg_length(owner,vstr_from_cstr(bad[i]),&result),GTY_INVALID_DATA); check_equal(result,1234.); check_equal(owner->math_count,0u);
    }
    }
    static const char *large[] = {"10000001px","104167in","calc(1000000*11px)","calc(pow(10,13)*1px)","calc(pow(1e-300,2)*1px)","1e-301px"};
    for (unsigned i = 0u; i < sizeof(large)/sizeof(*large); ++i) {
    it("retains the geometry magnitude and finite precision bounds case=%u",i) {
        double result = 1234.; check_equal(gty_svg_length(owner,vstr_from_cstr(large[i]),&result),GTY_CAPACITY_EXCEEDED); check_equal(result,1234.); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("bounds constant geometry operation counts without using document pool space excess=%u",excess) {
        text = tstr_dup("calc("); check_not_null(text); for (unsigned i = 0u; i < 64u+excess; ++i) { text = tstr_cat(text,i ? " + 1px" : "1px"); check_not_null(text); } text = tstr_cat(text,")"); check_not_null(text);
        double result = 1234.; check_equal(gty_svg_length(owner,tstr_to_v(text),&result),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(result,excess ? 1234. : 64.); check_equal(owner->math_count,0u);
    }
    it("bounds constant geometry nesting and preserves output on failure excess=%u",excess) {
        text = tstr_new(); check_not_null(text); for (unsigned i = 0u; i < GTY_SVG_DEPTH+excess; ++i) { text = tstr_cat(text,"calc("); check_not_null(text); } text = tstr_cat(text,"1px"); check_not_null(text); for (unsigned i = 0u; i < GTY_SVG_DEPTH+excess; ++i) { text = tstr_cat(text,")"); check_not_null(text); }
        double result = 1234.; check_equal(gty_svg_length(owner,tstr_to_v(text),&result),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(result,excess ? 1234. : 1.); check_equal(owner->math_count,0u);
    }
    it("charges the exact source work budget before publishing folded geometry excess=%u",excess) {
        vstr source = vstr_from_cstr("calc(sin(90deg)*128px)"); owner->work_left = source.len-excess; double result = 1234.; check_equal(gty_svg_length(owner,source,&result),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(result,excess ? 1234. : 128.); if (!excess) check_equal(owner->work_left,UINT64_C(0)); check_equal(owner->math_count,0u);
    }
    }
}

suite("retained SVG Number or Length mathematics") {
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; }
    static const struct { const char *text; double expected; } folded[] = {
        {"calc(64)",64},{"calc(4pc)",64},{"calc(sin(90deg)*64)",64},{"calc(0%)",0},
        {"calc(0% + 64px)",64},{"calc(sign(1deg)*64)",64},{"hypot(38.4px,51.2px)",64},{"calc(-64px)",-64},{"128.px",128}
    };
    for (unsigned i = 0u; i < sizeof(folded)/sizeof(*folded); ++i) {
    it("folds known SVG values without retaining operations even with a full pool case=%u",i) {
        owner->math_count = GTY_SVG_MATH_DOCUMENT_OPS; gty_svg_tile_length result; check_equal(gty_svg_math_used_length(owner,vstr_from_cstr(folded[i].text),&result),GTY_OK); check_equal(result.unit,(unsigned)GTY_SVG_TILE_LENGTH); check_within(result.value,folded[i].expected,1e-12); check_equal(result.math.count,0u); check_equal(owner->math_count,(unsigned)GTY_SVG_MATH_DOCUMENT_OPS);
    }
    }
    static const char *bad[] = {"calc(1deg)","calc(1px + 1)","calc(1px*1deg)","calc(64px/0)","calc(sqrt(-1)*1px)","calc(sin(1px)*1px)","calc(pi%*1px)","calc(1.px)","calc(1s)","pi","e","1em"};
    for (unsigned i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("keeps failed SVG used-length compilation atomic while retaining an older mask expression case=%u",i) {
        gty_svg_tile_length prior; check_equal(gty_svg_math_length(owner,vstr_from_cstr("calc(25% + 1px)"),&prior),GTY_OK); unsigned checkpoint = owner->math_count; gty_svg_tile_length actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); check_equal(gty_svg_math_used_length(owner,vstr_from_cstr(bad[i]),&actual),GTY_INVALID_DATA); check_equal(&actual,&original,sizeof(actual)); check_equal(owner->math_count,checkpoint); double value; check_equal(gty_svg_math_evaluate(owner,prior.math,8.,&value),GTY_OK); check_equal(value,3.);
    }
    }
    for (unsigned number = 0u; number < 2u; ++number) for (unsigned shortfall = 0u; shortfall < 2u; ++shortfall) {
    it("publishes an unknown typed expression only with enough remaining document pool number=%u shortfall=%u",number,shortfall) {
        vstr source = vstr_from_cstr(number ? "calc(sign(25%)*2)" : "calc(25% + 1px)"); gty_svg_tile_length value; check_equal(gty_svg_math_used_length(owner,source,&value),GTY_OK); check_equal(value.unit,(unsigned)GTY_SVG_TILE_MATH); unsigned count = value.math.count; owner->math_count = GTY_SVG_MATH_DOCUMENT_OPS-count+shortfall;
        gty_svg_tile_length actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); unsigned checkpoint = owner->math_count; check_equal(gty_svg_math_used_length(owner,source,&actual),shortfall ? GTY_CAPACITY_EXCEEDED : GTY_OK);
        if (shortfall) { check_equal(owner->math_count,checkpoint); check_equal(&actual,&original,sizeof(actual)); } else { check_equal(owner->math_count,(unsigned)GTY_SVG_MATH_DOCUMENT_OPS); check_equal(actual.math.count,(uint16_t)count); double result; check_equal(gty_svg_math_evaluate(owner,actual.math,8.,&result),GTY_OK); check_equal(result,number ? 2. : 3.); }
    }
    }
    for (unsigned kind = 0u; kind < 2u; ++kind) {
    it("rejects constant geometry magnitude and source work exhaustion before view publication kind=%u",kind) {
        vstr source = vstr_from_cstr(kind ? "calc(25% + 1px)" : "calc(1000000*11px)"); if (kind) owner->work_left = source.len-1u; gty_svg_tile_length actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); check_equal(gty_svg_math_used_length(owner,source,&actual),GTY_CAPACITY_EXCEEDED); check_equal(&actual,&original,sizeof(actual)); check_equal(owner->math_count,0u);
    }
    }
}

typedef struct expression_case { const char *text; double expected[5]; } expression_case;
static const expression_case expressions[] = {
    {"calc(1px)",{1,1,1,1,1}},
    {"calc(25% + 2px)",{-2,2,4,12,34}},
    {"calc((100% - 2px)/2)",{-9,-1,3,19,63}},
    {"calc(2*3px + 4px/2)",{8,8,8,8,8}},
    {"calc(2px + 3px*4)",{14,14,14,14,14}},
    {"calc((2px + 3px)*4)",{20,20,20,20,20}},
    {"calc(10px - 2px - 3px)",{5,5,5,5,5}},
    {"calc(16px/4/2)",{2,2,2,2,2}},
    {"calc(-2px + -3px)",{-5,-5,-5,-5,-5}},
    {"min(25%,10px)",{-4,0,2,10,10}},
    {"max(25%,10px)",{10,10,10,10,32}},
    {"clamp(2px,25%,10px)",{2,2,2,10,10}},
    {"clamp(12px,25%,10px)",{12,12,12,12,12}},
    {"clamp(none,25%,10px)",{-4,0,2,10,10}},
    {"clamp(2px,25%,none)",{2,2,2,10,32}},
    {"clamp(none,25%,none)",{-4,0,2,10,32}},
    {"min(max(10%,2px),75%,12px)",{-12,0,2,4,12}},
    {"calc(2*min(5px,10%) + 1px)",{-2.2,1,2.6,9,11}},
    {"calc((1 + 2)*3px)",{9,9,9,9,9}},
    {"calc(min(2,3)*4px)",{8,8,8,8,8}},
    {"calc(clamp(1,2,3)*1in)",{192,192,192,192,192}},
    {"calc(0*1px)",{0,0,0,0,0}},
    {"cAlC(MIN(1in,8pc) + 3pt)",{100,100,100,100,100}},
    {"calc(max(1px,2px) + 3px)",{5,5,5,5,5}},
    {"calc((2px) - (1px))",{1,1,1,1,1}},
    {"min(1px)",{1,1,1,1,1}},
    {"clamp(2px + 2px, max(1px,50%), calc(16px/2))",{4,4,4,8,8}},
    {"calc(1px\t+\r\n2px)",{3,3,3,3,3}},
    {"calc(1px\f+\f2px)",{3,3,3,3,3}},
    {"calc(clamp(2,0,0)*1px)",{2,2,2,2,2}},
    {"abs(-10px)",{10,10,10,10,10}},
    {"abs(25% - 2px)",{6,2,0,8,30}},
    {"calc(sign(25% - 2px)*3px)",{-3,-3,0,3,3}},
    {"calc(sign(25%)*3px)",{-3,0,3,3,3}},
    {"calc(abs(sign(25%))*3px)",{3,0,3,3,3}},
    {"abs(min(-2px,25%))",{4,2,2,2,2}},
    {"calc(3px*sign(-0))",{0,0,0,0,0}},
    {"calc(4px/(sign(25% - 2px) + 2))",{4,4,2,4./3.,4./3.}},
    {"calc(sign(abs(25%) - 2px)*3px)",{3,-3,0,3,3}},
    {"ABS(calc(-2px*min(2,3)))",{4,4,4,4,4}},
    {"hypot(3px,4px)",{5,5,5,5,5}},
    {"hypot(-3px,4px,12px)",{13,13,13,13,13}},
    {"hypot(-5px)",{5,5,5,5,5}},
    {"hypot(3%,4%)",{.8,0,.4,2,6.4}},
    {"hypot(25% - 2px,0px)",{6,2,0,8,30}},
    {"calc(hypot(3,4)*1px)",{5,5,5,5,5}},
    {"round(25%,3px)",{-3,0,3,9,33}},
    {"round(up,25%,3px)",{-3,0,3,12,33}},
    {"round(down,25%,3px)",{-6,0,0,9,30}},
    {"round(to-zero,25%,3px)",{-3,0,0,9,30}},
    {"round(nearest,25%,-3px)",{-3,0,3,9,33}},
    {"round(.5px,1px)",{1,1,1,1,1}},
    {"round(-.5px,1px)",{0,0,0,0,0}},
    {"round(-2.5px,1px)",{-2,-2,-2,-2,-2}},
    {"calc(round(2.5)*1px)",{3,3,3,3,3}},
    {"calc(round(down,-2.5)*1px)",{-3,-3,-3,-3,-3}},
    {"mod(25%,3px)",{2,0,2,1,2}},
    {"rem(25%,3px)",{-1,0,2,1,2}},
    {"mod(25%,-3px)",{-1,0,-1,-2,-1}},
    {"rem(25%,-3px)",{-1,0,2,1,2}},
    {"mod(-18px,5px)",{2,2,2,2,2}},
    {"rem(-18px,5px)",{-3,-3,-3,-3,-3}},
    {"calc(round(sign(-2px))*1px)",{-1,-1,-1,-1,-1}},
    {"calc(pow(2,3)*1px)",{8,8,8,8,8}},
    {"calc(pow(-2,3)*1px)",{-8,-8,-8,-8,-8}},
    {"calc(pow(-2,4)*1px)",{16,16,16,16,16}},
    {"calc(pow(2,-3)*1px)",{.125,.125,.125,.125,.125}},
    {"calc(pow(0,0)*1px)",{1,1,1,1,1}},
    {"calc(pow(0,3)*1px)",{0,0,0,0,0}},
    {"calc(sqrt(9)*1px)",{3,3,3,3,3}},
    {"calc(sqrt(0)*1px)",{0,0,0,0,0}},
    {"calc(exp(0)*1px)",{1,1,1,1,1}},
    {"calc(log(1)*1px)",{0,0,0,0,0}},
    {"calc(log(8,2)*1px)",{3,3,3,3,3}},
    {"calc(log(.125,.5)*1px)",{3,3,3,3,3}},
    {"calc(log(4,.5)*1px)",{-2,-2,-2,-2,-2}},
    {"calc(exp(log(4))*1px)",{4,4,4,4,4}},
    {"calc(log(exp(2))*1px)",{2,2,2,2,2}},
    {"calc(pow(2,sign(25%))*1px)",{.5,1,2,2,2}},
    {"calc(sqrt(pow(sign(25%),2))*1px)",{1,0,1,1,1}},
    {"calc(exp(sign(25%))*1px)",{.36787944117144233,1,2.718281828459045,2.718281828459045,2.718281828459045}},
    {"calc(log(pow(2,sign(25%)),2)*1px)",{-1,0,1,1,1}},
    {"calc(sqrt(0* -1)*1px)",{0,0,0,0,0}},
    {"calc(sin(90deg)*10px)",{10,10,10,10,10}},
    {"calc(sin(.25turn)*10px)",{10,10,10,10,10}},
    {"calc(cos(100grad)*10px)",{0,0,0,0,0}},
    {"calc(tan(45deg)*10px)",{10,10,10,10,10}},
    {"calc(sin(pi/2)*10px)",{10,10,10,10,10}},
    {"calc(cos(pi)*10px)",{-10,-10,-10,-10,-10}},
    {"calc(tan(pi/4)*10px)",{10,10,10,10,10}},
    {"calc(sin(asin(.5))*10px)",{5,5,5,5,5}},
    {"calc(cos(acos(.5))*10px)",{5,5,5,5,5}},
    {"calc(tan(atan(.5))*10px)",{5,5,5,5,5}},
    {"calc(sin(atan2(3px,4px))*10px)",{6,6,6,6,6}},
    {"calc(cos(atan2(3px,4px))*10px)",{8,8,8,8,8}},
    {"calc(tan(atan2(3px,4px))*10px)",{7.5,7.5,7.5,7.5,7.5}},
    {"calc(sin(atan2(25%,0px))*10px)",{-10,0,10,10,10}},
    {"calc(cos(atan2(0px,25%))*10px)",{-10,10,10,10,10}},
    {"calc(sin(sign(25%)*90deg)*10px)",{-10,0,10,10,10}},
    {"calc(pi*1px)",{3.141592653589793,3.141592653589793,3.141592653589793,3.141592653589793,3.141592653589793}},
    {"calc(e*1px)",{2.718281828459045,2.718281828459045,2.718281828459045,2.718281828459045,2.718281828459045}},
    {"calc(log(e)*1px)",{1,1,1,1,1}},
    {"calc(sign(1deg)*1px)",{1,1,1,1,1}},
    {"calc(PI*1px)",{3.141592653589793,3.141592653589793,3.141592653589793,3.141592653589793,3.141592653589793}},
    {"calc(log(E)*1px)",{1,1,1,1,1}},
    {"calc(sin(atan2(25%,50%))*1px)",{-.4472135954999579,0,.4472135954999579,.4472135954999579,.4472135954999579}},
    {"calc(cos(atan2(25%,50%))*1px)",{-.8944271909999159,1,.8944271909999159,.8944271909999159,.8944271909999159}}
};
static const char *invalid[] = {
    "calc()","calc(0)","calc(1)","calc(1px+1px)","calc(1px +1px)","calc(1px+ 1px)","calc(1px -1px)",
    "calc(0 + 5px)","calc(5px + 0)","calc(5px - 2)","calc(2px*3px)","calc(2px/1px)","calc(1/1px)",
    "calc(1px/0)","calc(1px/(1 - 1))","calc(1px/min(0,1))","calc(1px + 1s)","calc(1em)","calc(1vw)",
    "calc(1.px)","calc(1.e2px)","calc(1px,2px)","calc(1px))","calc((1px)","(1px)","1px*2","1px 2px",
    "min()","min(1px,)","min(,1px)","min(1px,0)","max(1,2px)","clamp()","clamp(1px,2px)",
    "clamp(1px,2px,3px,4px)","clamp(none,none,none)","clamp(0,1px,none)","clamp(none,1px,0)",
    "calc(-min(1px,2px))","calc(-(1px))","calc(+ 1px)","calc(1px/**/+/**/2px)","min (1px,2px)",
    "calc(var(--x))","sqrt(1px)","calc(infinity*1px)","calc(NaN*1px)","","auto","1","1pxfoo",
    "calc(50%*50%)","calc(0*1px + 10s)","clamp(nonefoo,1px,none)","clamp(none,1px,none1)",
    "abs()","sign()","abs(1px,2px)","sign(1px,2px)","abs(none)","sign(none)",
    "abs(1)","sign(1px)","calc(sign(1px) + 2px)","calc(1px/abs(0))",
    "calc(1px/sign(0px))","abs(1deg)",
    "hypot()","hypot(1px,)","hypot(,1px)","hypot(1px,0)","hypot(1px,1deg)",
    "round()","round(1px)","round(nearest,1px)","round(1px,1)","round(1px,0px)",
    "round(sideways,1px,2px)","round(line-width,1px)","round(1px,2px,3px)",
    "mod(1px)","rem(1px)","mod(1px,2px,3px)","rem(1px,0px)","mod(25%,0px)",
    "mod(1px,2)","rem(1deg,2deg)",
    "pow()","pow(2)","pow(2,3,4)","sqrt()","sqrt(1,2)","log()","log(1,2,3)","exp()","exp(1,2)",
    "calc(pow(-2,.5)*1px)","calc(pow(0,-1)*1px)","calc(sqrt(-1)*1px)","calc(log(0)*1px)","calc(log(-1)*1px)",
    "calc(log(4,1)*1px)","calc(log(4,0)*1px)","calc(log(4,-2)*1px)","calc(log(sign(25%),1)*1px)",
    "calc(pow(2px,2)*1px)","calc(pow(2,2px)*1px)","calc(exp(1px)*1px)","calc(log(1px)*1px)",
    "pow(2,2)","sqrt(9)","log(8,2)","exp(0)","calc(log(0,sign(25%) + 2)*1px)","calc(pow(log(0),0)*1px)",
    "pi","e","calc(pi%*1px)","calc(pideg*1px)","calc(epx*1px)","sin()","cos()","tan()","asin()","acos()","atan()","atan2()",
    "calc(sin(1px)*1px)","calc(cos(25%)*1px)","calc(sin(1,2)*1px)","calc(acos(0,1)*1px)",
    "calc(sin(atan2(1px,1deg))*1px)","calc(1px + asin(0))","calc(tan(90deg)*1px)","calc(tan(-90deg)*1px)",
    "calc(sin(asin(1.1))*1px)","calc(cos(acos(-1.1))*1px)","calc(sin(atan2(1))*1px)",
    "calc(1px*1deg)","calc(0deg + 0px)","calc(pi())","calc(atan20(1,2)*1px)"
};
typedef struct angle_case { const char *text; double degrees; } angle_case;
static const angle_case angles[] = {
    {"0",0},{"-0",0},{"+0",0},{"90deg",90},{"100grad",90},{"1.5707963267948966rad",90},{".25turn",90},
    {"calc(45deg + .125turn)",90},{"calc(2*100grad/2)",90},{"calc((1turn - 180deg)/2)",90},
    {"min(200grad,90deg,1turn)",90},{"max(-.25turn,90deg,-200grad)",90},
    {"clamp(0deg,.5turn,100grad)",90},{"clamp(none,100grad,1turn)",90},{"clamp(1turn,-90deg,none)",360},
    {"clamp(none,-450deg,none)",-450},{"clamp(180deg,0deg,90deg)",180},
    {"min(max(0deg,50grad + 45deg),.5turn)",90},{"calc(clamp(2,0,0)*45deg)",90},
    {"calc(-90deg* -2)",180},{"calc(0deg + 0grad + 0rad + 0turn)",0},{"min(90deg)",90},
    {" \tCaLc(45dEg\f+\f.125TURN)\r\n",90},{"calc(1000000deg*1000000)",1e12},
    {"calc(1e-300deg*1e-20)",1e-320},{"calc(0deg*1e-300)",0},
    {"abs(-100grad)",90},{"calc(sign(-90deg)*.25turn)",-90},
    {"calc(abs(sign(-90deg))*100grad)",90},{"abs(min(-45deg,-.25turn))",90},
    {"calc(1turn/(sign(-90deg) + 3))",180},
    {"hypot(-60deg,80deg)",100},{"round(nearest,45deg,100grad)",90},
    {"round(up,-100deg,90deg)",-90},{"round(down,-100deg,90deg)",-180},
    {"round(to-zero,-100deg,90deg)",-90},{"mod(140deg,-90deg)",-40},
    {"rem(140deg,-90deg)",50},{"calc(round(2.5)*100grad)",270},
    {"calc(pow(3,2)*10deg)",90},{"calc(sqrt(81)*10deg)",90},
    {"calc(log(512,2)*10deg)",90},{"calc(exp(log(9))*10deg)",90},
    {"calc(log(exp(2))*.125turn)",90},{"calc(pow(0,0)*100grad)",90},
    {"asin(1)",90},{"acos(-1)",180},{"atan(1)",45},{"atan(-1)",-45},
    {"atan2(3px,4px)",36.86989764584402},{"atan2(1in,96px)",45},{"atan2(1deg,1deg)",45},
    {"atan2(25%,50%)",26.56505117707799},{"atan2(100%,-100%)",135},{"atan2(-100%,-100%)",-135},
    {"atan2(0,-1)",180},{"atan2(0* -1,-1)",-180},{"atan2(-1,0)",-90},{"atan2(0,0)",0},
    {"calc(sign(1px)*90deg)",90},{"calc(pi*1deg)",3.141592653589793},
    {"atan2(1,1)",45},{"atan2(1,-1)",135},{"atan2(-1,1)",-45},{"atan2(-1,-1)",-135},
    {"atan2(0,0* -1)",180},{"atan2(0* -1,0)",0},{"atan2(0* -1,0* -1)",-180},
    {"asin(0* -1)",0},{"atan(0* -1)",0},{"acos(0)",90}
};
static const char *invalid_angles[] = {
    "","auto","1","90","0%","90%","0px","0radjunk","1.deg","1.e2deg","1deg 2deg","(90deg)",
    "calc()","calc(0)","calc(1)","calc(0 + 90deg)","calc(90deg + 0)","calc(90deg + 1px)",
    "calc(1px - 1px)","calc(50% + 50%)","calc(0*1px + 90deg)","calc(90deg*1deg)","calc(90deg/1deg)",
    "calc(1/1deg)","calc(90deg/0)","calc(0deg/0)","calc(90deg/(1 - 1))","calc(90deg+90deg)",
    "calc(90deg +90deg)","calc(90deg+ 90deg)","min(0,90deg)","max(90deg,0%)","min(90deg,1px)",
    "clamp(0,90deg,none)","clamp(none,90deg,0)","clamp(none,none,none)","clamp(0deg,90deg)",
    "min(90deg,)","calc(90deg,180deg)","calc(-(90deg))","calc(var(--angle))","calc(NaN*1deg)",
    "calc(infinity*1deg)","calc(90deg/**/+/**/90deg)","sin(90deg)","calc(1s)",
    "sign(90deg)","abs(1px)","abs(0%)","abs(90deg,0deg)","calc(90deg/sign(0deg))",
    "hypot(1deg,1px)","round(90deg)","mod(1deg,0deg)","rem(1deg,1px)",
    "pow(90deg,1)","sqrt(90deg)","log(90deg)","exp(90deg)","calc(pow(-2,.5)*1deg)","calc(log(0)*1deg)",
    "asin(1.1)","acos(-1.1)","atan(1px)","atan2(1,1px)","atan2(25%,2px)","asin(1deg)","acos(25%)","atan2(1,2,3)"
};
suite("computed dash percentage classification") {
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = 0u; owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; }
    static const struct { const char *source; bool percent; } classifications[] = {
        {"calc(6.25%)",true},{"calc(3.125% + 3.125%)",true},{"min(6.25%,12.5%)",true},{"clamp(0%,6.25%,12.5%)",true},
        {"hypot(3.75%,5%)",true},{"round(nearest,6% + .25%,3.125%)",true},{"mod(12.5%,9.375%)",true},{"rem(-12.5%,9.375%)",true},
        {"calc(6.25%*1px/1px)",true},{"calc(6.25%*1deg/1deg)",true},{"calc((6.25%*6.25%)/6.25%)",true},
        {"calc(sign(25%)*6.25%)",true},{"calc(6.25%/1px*2px)",true},{"calc((6.25%*2px)/64px)",true},
        {"calc(6.25% + 32px)",false},{"min(6.25%,64px)",false},{"hypot(3.75%,32px)",false},
        {"calc(6.25% + 0px)",false},{"calc(6.25% + 32px - 32px)",false},{"calc((50%/25%)*64)",false},
        {"calc(sin(25%/1px)*64px)",false},{"round(25%/1px)",false}
    };
    for (unsigned i = 0u; i < sizeof(classifications)/sizeof(*classifications); ++i) {
    it("preserves only pure Percentage computed roots for dash calibration without changing generic used-length tags case=%u",i) {
        gty_svg_tile_length dash,generic; check_equal(gty_svg_math_dash_length(owner,vstr_from_cstr(classifications[i].source),&dash),GTY_OK); check_equal(dash.unit,classifications[i].percent ? GTY_SVG_TILE_PERCENT : GTY_SVG_TILE_MATH); check_greater(dash.math.count,0u); check_equal(gty_svg_math_used_length(owner,vstr_from_cstr(classifications[i].source),&generic),GTY_OK); check_equal(generic.unit,(unsigned)GTY_SVG_TILE_MATH); check_equal(owner->glyph_work,UINT64_C(0)); owner->glyph_work = UINT64_MAX;
        for (unsigned reference = 0u; reference < 2u; ++reference) { double actual,expected; check_equal(gty_svg_math_evaluate(owner,dash.math,reference ? 1024. : 320.,&actual),GTY_OK); check_equal(gty_svg_math_evaluate(owner,generic.math,reference ? 1024. : 320.,&expected),GTY_OK); check_equal(actual,expected); }
    }
    }
    for (unsigned full = 0u; full < 2u; ++full) for (unsigned expression = 0u; expression < 2u; ++expression) {
    it("keeps literal and computed zero Percentage kinds without consuming the document pool full=%u expression=%u",full,expression) {
        owner->math_count = full ? GTY_SVG_MATH_DOCUMENT_OPS : 0u; gty_svg_tile_length dash; check_equal(gty_svg_math_dash_length(owner,vstr_from_cstr(expression ? "calc(0%)" : "0%"),&dash),GTY_OK); check_equal(dash.value,0.); check_equal(dash.unit,(unsigned)GTY_SVG_TILE_PERCENT); check_equal(dash.math.count,0u); check_equal(owner->math_count,full ? (unsigned)GTY_SVG_MATH_DOCUMENT_OPS : 0u); check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    for (unsigned shortfall = 0u; shortfall < 2u; ++shortfall) {
    it("bounds dash expression storage with atomic output at the exact document limit shortfall=%u",shortfall) {
        owner->math_count = GTY_SVG_MATH_DOCUMENT_OPS-1u+shortfall; unsigned checkpoint = owner->math_count; gty_svg_tile_length dash,original; memset(&dash,0xa5,sizeof(dash)); memcpy(&original,&dash,sizeof(original)); check_equal(gty_svg_math_dash_length(owner,vstr_from_cstr("calc(6.25%)"),&dash),shortfall ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (shortfall) { check_equal(&dash,&original,sizeof(original)); check_equal(owner->math_count,checkpoint); } else { check_equal(dash.math.count,1u); check_equal(dash.math.first,checkpoint); check_equal(owner->math_count,(unsigned)GTY_SVG_MATH_DOCUMENT_OPS); } check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    for (unsigned shortfall = 0u; shortfall < 2u; ++shortfall) {
    it("charges dash expression source work exactly before publishing its percentage view shortfall=%u",shortfall) {
        vstr input = vstr_from_cstr("calc(3.125% + 3.125%)"); owner->work_left = input.len-shortfall; gty_svg_tile_length dash,original; memset(&dash,0xa5,sizeof(dash)); memcpy(&original,&dash,sizeof(original)); check_equal(gty_svg_math_dash_length(owner,input,&dash),shortfall ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (shortfall) { check_equal(&dash,&original,sizeof(original)); check_equal(owner->math_count,0u); } else { check_equal(dash.unit,(unsigned)GTY_SVG_TILE_PERCENT); check_equal(owner->work_left,UINT64_C(0)); } check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
}
suite("finite dimensional multiplication division and cancellation") {
    static tstr text;
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; tstr_free(text); text = NULL; }
    static const struct { const char *source; double value; bool number; } lengths[] = {
        {"calc(2px*3px/1px)",6.,false},{"calc(1in*2px/48px)",4.,false},{"calc(4px/(2px/3px))",6.,false},
        {"calc(1/(2px/4px)*3px)",6.,false},{"calc((2px*3deg)/1deg)",6.,false},{"calc((2px*3deg)/(1px*1deg)*1px)",6.,false},
        {"calc((2px*3deg)/(2px*3deg)*6px)",6.,false},{"calc((1px/1deg)/(1px/1deg)*6px)",6.,false},
        {"calc(min(4px*3px,2px*3px)/1px)",6.,false},{"calc(max(1px*3px,2px*3px)/1px)",6.,false},
        {"calc(hypot(3px*1deg,4px*1deg)/5deg*6)",6.,false},{"calc(round(nearest,7px*1deg,3px*1deg)/1deg)",6.,false},
        {"calc(mod(14px*1deg,8px*1deg)/1deg)",6.,false},{"calc(rem(-14px*1deg,8px*1deg)/1deg)",-6.,false},
        {"calc(abs(-2px*3px)/1px)",6.,false},{"calc(sign(2px*3deg)*6px)",6.,false},{"calc(1/(1/(6px)))",6.,false},
        {"calc(6px*1deg*1deg/(1deg*1deg))",6.,false},{"calc((2px*3px)/(1px*1px))",6.,true},
        {"calc(clamp(3px*1deg,6px*1deg,9px*1deg)/1deg)",6.,false},{"calc(pow(1in/96px,2)*6px)",6.,false},
        {"calc((log(1in/96px) + 1)*6px)",6.,false}
    };
    for (unsigned i = 0u; i < sizeof(lengths)/sizeof(*lengths); ++i) for (unsigned mode = 0u; mode < 3u; ++mode) {
    it("matches authored dimensional length and number results across absolute used and strict length roots case=%u mode=%u",i,mode) {
        double result = 1234.; gty_status status;
        if (!mode) status = gty_svg_length(owner,vstr_from_cstr(lengths[i].source),&result);
        else { gty_svg_tile_length length; status = mode == 1u ? gty_svg_math_used_length(owner,vstr_from_cstr(lengths[i].source),&length) : gty_svg_math_length(owner,vstr_from_cstr(lengths[i].source),&length); if (status == GTY_OK) { if (length.math.count) status = gty_svg_math_evaluate(owner,length.math,256.,&result); else result = length.value; } }
        bool invalid_root = mode == 2u && lengths[i].number; check_equal(status,invalid_root ? GTY_INVALID_DATA : GTY_OK); if (invalid_root) check_equal(result,1234.); else check_within(result,lengths[i].value,1e-12);
    }
    }
    static const char *angle_products[] = {"calc(45deg*2px/1px)","calc(2px*45deg/(1in/96))","calc(45deg/(1px/2px))","calc(1/(1/90deg))","calc(hypot(54deg*1px,72deg*1px)/1px)","calc(sin(45deg*2px/1px)*90deg)","calc(pow(1px/1px,2)*90deg)"};
    for (unsigned i = 0u; i < sizeof(angle_products)/sizeof(*angle_products); ++i) {
    it("admits dimension-cancelled Angle roots for strict CSS and SVG orientation case=%u",i) {
        double value = 1234.; check_equal(gty_svg_math_angle(owner,vstr_from_cstr(angle_products[i]),&value),GTY_OK); check_within(value,90.,1e-12); check_equal(gty_svg_math_orientation(owner,vstr_from_cstr(angle_products[i]),&value),GTY_OK); check_within(value,1.5707963267948966,4e-15); check_equal(owner->math_count,0u);
    }
    }
    static const struct { const char *source; bool zero_valid; } dynamic[] = {
        {"calc((50%*2px)/64px)",true},{"calc((50%*2px)/(25%*1px)*3px)",false},
        {"calc((50%/25%)*6px)",false},{"calc(1/(50%)*64px*64px)",false},
        {"calc((0%/25%)*6px)",false},{"calc(((25%*25%)/(50%*50%))*64px)",false}
    };
    for (unsigned i = 0u; i < sizeof(dynamic)/sizeof(*dynamic); ++i) for (unsigned mode = 0u; mode < 2u; ++mode) for (unsigned reference = 0u; reference < 5u; ++reference) {
    it("retains used references and division domains through dimensional cancellation case=%u mode=%u reference=%u",i,mode,reference) {
        static const double refs[] = {-256.,-128.,0.,128.,256.}; gty_svg_tile_length length; check_equal(mode ? gty_svg_math_length(owner,vstr_from_cstr(dynamic[i].source),&length) : gty_svg_math_used_length(owner,vstr_from_cstr(dynamic[i].source),&length),GTY_OK); check_greater(length.math.count,0u); unsigned checkpoint = owner->math_count; double result = 1234.; bool invalid_reference = reference == 2u && !dynamic[i].zero_valid;
        check_equal(gty_svg_math_evaluate(owner,length.math,refs[reference],&result),invalid_reference ? GTY_INVALID_DATA : GTY_OK); if (invalid_reference) check_equal(result,1234.); else { static const double proportional[] = {-4.,-2.,0.,2.,4.},inverse[] = {-32.,-64.,0.,64.,32.}; check_within(result,i == 0u ? proportional[reference] : i == 3u ? inverse[reference] : i == 4u ? 0. : i == 5u ? 16. : 12.,1e-12); } check_equal(owner->math_count,checkpoint);
    }
    }
    static const char *bad_dimensions[] = {
        "calc(1px*1px)","calc(1deg*1deg)","calc(1px*1deg)","calc(1/1px)","calc(1/1deg)",
        "calc(1px*1deg + 1px*1px)","calc(0px*1deg + 0px*1px)","min(1px*1deg,1px*1px)",
        "calc(sqrt(1px*1px))","sin(1px*1deg)","atan2(1px*1deg,1px*1px)","calc(1px/(0px/1px))"
    };
    for (unsigned i = 0u; i < sizeof(bad_dimensions)/sizeof(*bad_dimensions); ++i) for (unsigned mode = 0u; mode < 3u; ++mode) {
    it("rejects irreducible dimensions mismatched products and invalid function domains atomically case=%u mode=%u",i,mode) {
        double result = 1234.; gty_svg_tile_length length,original; memset(&length,0xa5,sizeof(length)); memcpy(&original,&length,sizeof(original)); gty_status status = !mode ? gty_svg_length(owner,vstr_from_cstr(bad_dimensions[i]),&result) : mode == 1u ? gty_svg_math_used_length(owner,vstr_from_cstr(bad_dimensions[i]),&length) : gty_svg_math_orientation(owner,vstr_from_cstr(bad_dimensions[i]),&result); check_equal(status,GTY_INVALID_DATA); check_equal(result,1234.); check_equal(&length,&original,sizeof(original)); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned tiny = 0u; tiny < 2u; ++tiny) {
    it("does not algebraically erase numeric overflow or underflow before unit cancellation tiny=%u",tiny) {
        gty_svg_tile_length length; check_equal(gty_svg_math_used_length(owner,vstr_from_cstr("calc((100%*100%)/100%)"),&length),GTY_OK); double result = 1234.; check_equal(gty_svg_math_evaluate(owner,length.math,tiny ? 1e-200 : 1e7,&result),GTY_CAPACITY_EXCEEDED); check_equal(result,1234.);
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("bounds high dimensional powers and inverse products at128 ops without changing storage admission excess=%u",excess) {
        text = tstr_dup(excess ? "abs(abs(calc((" : "abs(calc(("); check_not_null(text); for (unsigned side = 0u; side < 2u; ++side) { for (unsigned i = 0u; i < 32u; ++i) { text = tstr_cat(text,i ? "*1px" : "1px"); check_not_null(text); } if (!side) { text = tstr_cat(text,")/("); check_not_null(text); } } text = tstr_cat(text,excess ? "))))" : ")))"); check_not_null(text);
        gty_svg_tile_length length,original; memset(&length,0xa5,sizeof(length)); memcpy(&original,&length,sizeof(original)); check_equal(gty_svg_math_used_length(owner,tstr_to_v(text),&length),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (excess) check_equal(&length,&original,sizeof(original)); else { check_equal(length.value,1.); check_equal(length.math.count,0u); } check_equal(owner->math_count,0u);
    }
    }
}
static uint64_t orientation_pool_hash(const gty_svg_font *font) {
    const unsigned char *bytes = (const unsigned char *)font->math_ops; uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0u; i < font->math_count*sizeof(*font->math_ops); ++i) hash = (hash^bytes[i])*UINT64_C(1099511628211); return hash;
}
suite("bounded SVG marker orientation mathematics") {
    static tstr text;
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = 0u; owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; tstr_free(text); text = NULL; }
    static const struct { const char *source; double radians; } values[] = {
        {"calc(45 + 45)",1.5707963267948966},{"min(90,180)",1.5707963267948966},{"max(-90,-180)",-1.5707963267948966},
        {"clamp(0,450,180)",3.141592653589793},{"clamp(none,450,none)",1.5707963267948966},
        {"calc(2*45)",1.5707963267948966},{"calc(720 + 45)",.7853981633974483},{"calc(-720 - 45)",-.7853981633974483},
        {"calc(96px/1in*90)",1.5707963267948966},{"calc(90deg/1deg)",1.5707963267948966},{"calc(50%/25%*45)",1.5707963267948966},
        {"calc(sign(-25%)*90)",-1.5707963267948966},{"calc(sin(90deg)*90)",1.5707963267948966},{"calc(cos(0)*90)",1.5707963267948966},
        {"calc(tan(45deg)*45)",.7853981633974483},{"calc(pi*180/pi)",3.141592653589793},{"calc(log(e)*90)",1.5707963267948966},
        {"calc(pow(3,2)*10)",1.5707963267948966},{"calc(sqrt(81)*10)",1.5707963267948966},{"hypot(54,72)",1.5707963267948966},
        {"round(nearest,45,90)",1.5707963267948966},{"mod(450,360)",1.5707963267948966},{"rem(-450,360)",-1.5707963267948966},
        {"calc(1000000*1000000)",-1.3962634015954636},{"calc(0)",0.},{"calc(-0*1)",0.},{"calc(-360)",0.},
        {"calc(45deg + .125turn)",1.5707963267948966},{"calc(100grad)",1.5707963267948966},{"calc(1.5707963267948966rad)",1.5707963267948966},
        {"atan2(1,1)",.7853981633974483},{"atan2(25%,50%)",.4636476090008061},{"asin(1)",1.5707963267948966},
        {"acos(-1)",3.141592653589793},{"atan(-1)",-.7853981633974483},{"calc(sign(1px)*90deg)",1.5707963267948966},
        {"calc(sin(90deg))",.017453292519943295},{"sign(90deg)",.017453292519943295},{"calc(720deg + 45deg)",.7853981633974483}
    };
    for (unsigned i = 0u; i < sizeof(values)/sizeof(*values); ++i) {
    it("folds SVG Number or Angle math to authored radians without borrowing glyph work case=%u",i) {
        double result = 1234.; check_equal(gty_svg_math_orientation(owner,vstr_from_cstr(values[i].source),&result),GTY_OK); check_within(result,values[i].radians,4e-15); check_equal(owner->math_count,0u); check_equal(owner->glyph_work,UINT64_C(0)); if (values[i].radians == 0.) check_false(signbit(result));
    }
    }
    static const char *orientation_invalid[] = {
        "","90","90deg","auto","auto-start-reverse","pi","(90)","calc()","calc(1px)","calc(0%)","calc(25%)","calc(50% + 50%)",
        "calc(90 + 1deg)","calc(90deg + 0)","min(90,90deg)","calc(1deg*1deg)","calc(1/1deg)","calc(90/0)","calc(90deg/0)",
        "calc(sqrt(-1))","calc(pow(-2,.5))","calc(log(0))","tan(90deg)","asin(1.1)","atan2(25%,1px)","calc(45+45)",
        "calc(45 +45)","calc(45+ 45)","calc(var(--orient))","calc(NaN)","calc(infinity)","calc(1s)","calc(90) junk","calc(1px - 1px)"
    };
    for (unsigned i = 0u; i < sizeof(orientation_invalid)/sizeof(*orientation_invalid); ++i) {
    it("rejects marker orientation type grammar and domain failures without touching a retained length slice case=%u",i) {
        gty_svg_tile_length prior; check_equal(gty_svg_math_used_length(owner,vstr_from_cstr("calc(25% + 1px)"),&prior),GTY_OK); unsigned checkpoint = owner->math_count; uint64_t hash = orientation_pool_hash(owner); double result = 1234.; check_equal(gty_svg_math_orientation(owner,vstr_from_cstr(orientation_invalid[i]),&result),GTY_INVALID_DATA); check_equal(result,1234.); check_equal(owner->math_count,checkpoint); check_equal(orientation_pool_hash(owner),hash); check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    for (unsigned error = 0u; error < 5u; ++error) {
    it("propagates orientation intermediate and radians-conversion limits atomically error=%u",error) {
        static const char *bad[] = {"calc(1000000*1000000*1000000)","calc(1deg/1e-300)","calc(1deg*1e-300*1e-300)","calc(1e-300deg*1e-22)","calc(exp(-1000))"}; double result = 1234.; check_equal(gty_svg_math_orientation(owner,vstr_from_cstr(bad[error]),&result),GTY_CAPACITY_EXCEEDED); check_equal(result,1234.); check_equal(owner->math_count,0u);
    }
    }
    it("preserves a tiny nonzero orientation until radians conversion actually underflows") {
        double result = 1234.; check_equal(gty_svg_math_orientation(owner,vstr_from_cstr("calc(1e-300deg*1e-21)"),&result),GTY_OK); check_greater(result,0.); check_within(result,1.4821969375237396e-323,4.9406564584124654e-324); check_equal(owner->glyph_work,UINT64_C(0));
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("charges exact orientation source work before atomic publication excess=%u",excess) {
        vstr input = vstr_from_cstr("clamp(none,45 + 45,180)"); owner->work_left = input.len-excess; double result = 1234.; check_equal(gty_svg_math_orientation(owner,input,&result),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (excess) check_equal(result,1234.); else check_equal(result,1.5707963267948966); check_equal(owner->work_left,excess ? input.len-1u : 0u); check_equal(owner->glyph_work,UINT64_C(0)); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("enforces the exact128-operation orientation bound without using document pool capacity excess=%u",excess) {
        text = tstr_dup(excess ? "abs(abs(calc(" : "abs(calc("); check_not_null(text); for (unsigned i = 0u; i < 64u; ++i) { text = tstr_cat(text,i ? " + 1" : "1"); check_not_null(text); } text = tstr_cat(text,excess ? ")))" : "))"); check_not_null(text); double result = 1234.; check_equal(gty_svg_math_orientation(owner,tstr_to_v(text),&result),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (excess) check_equal(result,1234.); else check_within(result,1.117010721276371,1e-15); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("bounds orientation nesting at the existing32 levels excess=%u",excess) {
        text = tstr_new(); check_not_null(text); for (unsigned i = 0u; i < GTY_SVG_DEPTH+excess; ++i) { text = tstr_cat(text,"calc("); check_not_null(text); } text = tstr_cat(text,"90"); check_not_null(text); for (unsigned i = 0u; i < GTY_SVG_DEPTH+excess; ++i) { text = tstr_cat(text,")"); check_not_null(text); } double result = 1234.; check_equal(gty_svg_math_orientation(owner,tstr_to_v(text),&result),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (excess) check_equal(result,1234.); else check_equal(result,1.5707963267948966); check_equal(owner->math_count,0u);
    }
    }
    it("folds repeated orientations beside a full immutable length pool without retaining instructions") {
        gty_svg_tile_length prior; check_equal(gty_svg_math_used_length(owner,vstr_from_cstr("calc(25% + 1px)"),&prior),GTY_OK); owner->math_count = GTY_SVG_MATH_DOCUMENT_OPS; uint64_t hash = orientation_pool_hash(owner);
        for (unsigned i = 0u; i < 64u; ++i) { double result; check_equal(gty_svg_math_orientation(owner,vstr_from_cstr("calc(45 + 45)"),&result),GTY_OK); check_equal(result,1.5707963267948966); check_equal(owner->math_count,(unsigned)GTY_SVG_MATH_DOCUMENT_OPS); check_equal(orientation_pool_hash(owner),hash); check_equal(owner->glyph_work,UINT64_C(0)); }
    }
}
suite("bounded CSS gradient angle mathematics") {
    static tstr text;
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; tstr_free(text); text = NULL; }
    for (unsigned i = 0; i < sizeof(angles)/sizeof(*angles); ++i) {
    it("reduces context-independent mixed angle units and nested typed arithmetic to degrees case=%u",i) {
        double result = NAN; check_equal(gty_svg_math_angle(owner,vstr_from_cstr(angles[i].text),&result),GTY_OK); check_within(result,angles[i].degrees,fabs(angles[i].degrees)*2e-15+1e-323); check_equal(owner->math_count,0u); check_equal(owner->glyph_work,UINT64_MAX);
    }
    }
    for (unsigned small = 0; small < 2u; ++small) {
    it("preserves tiny nonzero atan2 angles or fails actual zero-producing underflow small=%u",small) {
        double result = 1234.; check_equal(gty_svg_math_angle(owner,vstr_from_cstr(small ? "atan2(pow(1e-160,2),1000000*1000000)" : "atan2(1e-300,1000000*1000000)"),&result),small ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (small) check_equal(result,1234.); else { check_greater(result,0.); check_less(result,1e-308); } check_equal(owner->math_count,0u);
    }
    }
    for (unsigned i = 0; i < sizeof(invalid_angles)/sizeof(*invalid_angles); ++i) {
    it("rejects invalid angle syntax types and zero division without touching prior length bytecode case=%u",i) {
        gty_svg_tile_length prior; check_equal(gty_svg_math_length(owner,vstr_from_cstr("calc(50% + 1px)"),&prior),GTY_OK); unsigned checkpoint = owner->math_count; double result = 1234.; check_equal(gty_svg_math_angle(owner,vstr_from_cstr(invalid_angles[i]),&result),GTY_INVALID_DATA); check_equal(result,1234.); check_equal(owner->math_count,checkpoint); check_equal(gty_svg_math_evaluate(owner,prior.math,8.,&result),GTY_OK); check_equal(result,5.);
    }
    }
    for (unsigned i = 3u; i < sizeof(angles)/sizeof(*angles); ++i) {
    it("keeps angle units out of the length grammar even inside nested or zero-valued math case=%u",i) {
        gty_svg_tile_length actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); check_equal(gty_svg_math_length(owner,vstr_from_cstr(angles[i].text),&actual),GTY_INVALID_DATA); check_equal(&actual,&original,sizeof(actual)); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned form = 0; form < 2u; ++form) for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds angle function and parenthesis nesting at32 levels form=%u excess=%u",form,excess) {
        text = tstr_new(); check_not_null(text); for (unsigned i = 0; i < GTY_SVG_DEPTH+excess; ++i) { text = tstr_cat(text,!form || !i ? "calc(" : "("); check_not_null(text); } text = tstr_cat(text,"90deg"); check_not_null(text); for (unsigned i = 0; i < GTY_SVG_DEPTH+excess; ++i) { text = tstr_cat(text,")"); check_not_null(text); } double result = 1234.; check_equal(gty_svg_math_angle(owner,tstr_to_v(text),&result),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(result,excess ? 1234. : 90.); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds constant angle operations even though no bytecode is retained excess=%u",excess) {
        text = tstr_dup("calc("); check_not_null(text); for (unsigned i = 0; i < GTY_SVG_MATH_EXPRESSION_OPS/2u+excess; ++i) { text = tstr_append_format(text,"{}1deg",i ? " + " : ""); check_not_null(text); } text = tstr_cat(text,")"); check_not_null(text); double result = 1234.; check_equal(gty_svg_math_angle(owner,tstr_to_v(text),&result),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(result,excess ? 1234. : 64.); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned kind = 0; kind < 6u; ++kind) {
    it("propagates angle numeric overflow positive underflow and token magnitude failures kind=%u",kind) {
        static const char *bad[] = {"calc(10000000deg*10000000)","calc(1deg/1e-300)","calc(1e-300deg*1e-300)","calc(0deg + 1e-301deg)","10000001deg","calc(1deg/(1e-300*1e-300))"}; double result = 1234.; check_equal(gty_svg_math_angle(owner,vstr_from_cstr(bad[kind]),&result),GTY_CAPACITY_EXCEEDED); check_equal(result,1234.); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("charges exact angle parse work and leaves output unchanged at one-less budget excess=%u",excess) {
        vstr input = vstr_from_cstr("clamp(none,45deg + .125turn,1turn)"); owner->work_left = input.len-excess; owner->glyph_work = 0u; double result = 1234.; check_equal(gty_svg_math_angle(owner,input,&result),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(result,excess ? 1234. : 90.); check_equal(owner->work_left,excess ? (uint64_t)input.len-1u : UINT64_C(0)); check_equal(owner->glyph_work,UINT64_C(0)); check_equal(owner->math_count,0u);
    }
    }
    it("does not consume the document bytecode pool when reducing repeated angles beside a full length pool") {
        gty_svg_tile_length value; for (unsigned i = 0; i < GTY_SVG_MATH_DOCUMENT_OPS; ++i) check_equal(gty_svg_math_length(owner,vstr_from_cstr("calc(1px)"),&value),GTY_OK);
        for (unsigned i = 0; i < 64u; ++i) { double result; check_equal(gty_svg_math_angle(owner,vstr_from_cstr("calc(45deg + .125turn)"),&result),GTY_OK); check_equal(result,90.); check_equal(owner->math_count,(unsigned)GTY_SVG_MATH_DOCUMENT_OPS); }
        double prior; check_equal(gty_svg_math_evaluate(owner,value.math,0.,&prior),GTY_OK); check_equal(prior,1.);
    }
    it("keeps mutated angle grammar bounded without publishing invalid output or retaining bytecode") {
        uint32_t seed = UINT32_C(0x7a9214c3); unsigned accepted = 0u,rejected = 0u; static const char alphabet[] = "0129degtrun%px()+-*/,. \t";
        for (unsigned run = 0; run < 16u; ++run) for (unsigned i = 3u; i < sizeof(angles)/sizeof(*angles); ++i) {
            char input[128]; size_t length = strlen(angles[i].text); check_less(length,sizeof(input)); memcpy(input,angles[i].text,length); seed = seed*UINT32_C(1664525)+UINT32_C(1013904223); size_t at = seed%length; seed = seed*UINT32_C(1664525)+UINT32_C(1013904223); input[at] = alphabet[seed%(sizeof(alphabet)-1u)]; double result = 1234.; gty_status status = gty_svg_math_angle(owner,vstr_from_buf(input,length),&result);
            if (status == GTY_OK) { ++accepted; check_true(isfinite(result)); check_less_equal(fabs(result),1e12); }
            else { ++rejected; check_true(status == GTY_INVALID_DATA || status == GTY_CAPACITY_EXCEEDED); check_equal(result,1234.); }
            check_equal(owner->math_count,0u);
        }
        check_greater(accepted,5u); check_greater(rejected,50u);
    }
}
suite("fixed-reference SVG length mathematics") {
    static tstr text;
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = 0u; owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; tstr_free(text); text = NULL; }
    for (unsigned i = 0u; i < sizeof(expressions)/sizeof(*expressions); ++i) for (unsigned reference = 0u; reference < 5u; ++reference) {
    it("folds typed math at an explicit reference against independent numeric oracles without glyph work case=%u reference=%u",i,reference) {
        static const double references[] = {-16,0,8,40,128}; owner->math_count = GTY_SVG_MATH_DOCUMENT_OPS; double value = 1234.; check_equal(gty_svg_math_resolved_length(owner,vstr_from_cstr(expressions[i].text),references[reference],&value),GTY_OK); check_within(value,expressions[i].expected[reference],1e-12); check_equal(owner->glyph_work,UINT64_C(0)); check_equal(owner->math_count,(unsigned)GTY_SVG_MATH_DOCUMENT_OPS);
    }
    }
    static const struct { const char *source; double value; } roots[] = {
        {"100%",1024},{"50%",512},{"1.e2%",1024},{"calc(25% + 128px)",384},{"calc(sign(25%)*128)",128},
        {"hypot(7.5%,10%)",128},{"min(50%,256px)",256},{"max(25%,128px)",256},{"clamp(64px,25%,384px)",256},
        {"round(nearest,12.5% + 16px,32px)",160},{"mod(25%,192px)",64},{"calc(log(e)*50%)",512},{"calc(sin(90deg)*50%)",512},
        {"calc(cos(atan2(0px,25%))*128px)",128},{"calc(pow(sign(25%),2)*128px)",128},{"calc(0%)",0},{"128.px",128}
    };
    for (unsigned i = 0u; i < sizeof(roots)/sizeof(*roots); ++i) {
    it("folds literal percentages Number roots and whole root dimension functions case=%u",i) {
        double value = 1234.; check_equal(gty_svg_math_resolved_length(owner,vstr_from_cstr(roots[i].source),1024.,&value),GTY_OK); check_within(value,roots[i].value,1e-12); check_equal(owner->math_count,0u); check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    static const char *bad[] = {"pi","e","calc(1px + 1)","calc(1deg)","calc(1s)","calc(sin(1px)*1px)","calc(pi%*1px)","calc(1.px)","calc(64px/sign(50% - 512px))","calc(sin(asin(2*sign(25%)))*1px)","calc(pow(log(sign(25% - 512px)),0)*1px)"};
    for (unsigned i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("rejects syntax types and actual referenced domains without publishing a result or touching mask views case=%u",i) {
        owner->math_count = GTY_SVG_MATH_DOCUMENT_OPS; double value = 1234.; check_equal(gty_svg_math_resolved_length(owner,vstr_from_cstr(bad[i]),1024.,&value),GTY_INVALID_DATA); check_equal(value,1234.); check_equal(owner->math_count,(unsigned)GTY_SVG_MATH_DOCUMENT_OPS);
    }
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    it("rejects nonfinite or out-of-range references before charging source work kind=%u",kind) {
        static const double references[] = {NAN,INFINITY,1e13}; double value = 1234.; check_equal(gty_svg_math_resolved_length(owner,vstr_from_cstr("100%"),references[kind],&value),GTY_INVALID_DATA); check_equal(value,1234.); check_equal(owner->work_left,UINT64_MAX);
    }
    }
    for (unsigned tiny = 0u; tiny < 2u; ++tiny) {
    it("preserves tiny referenced values and fails actual zero-producing underflow tiny=%u",tiny) {
        double value = 1234.; check_equal(gty_svg_math_resolved_length(owner,vstr_from_cstr("1e-300%"),tiny ? 1e-24 : 1e-20,&value),tiny ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (tiny) check_equal(value,1234.); else { check_greater(value,0.); check_within(value,1e-322,1e-323); }
    }
    }
    for (unsigned excess = 0u; excess < 2u; ++excess) {
    it("admits128 fixed-reference instructions and rejects instruction overflow without document pool use excess=%u",excess) {
        text = tstr_dup("abs(calc("); check_not_null(text); for (unsigned i = 0u; i < 64u+excess; ++i) { text = tstr_cat(text,i ? " + 1%" : "1%"); check_not_null(text); } text = tstr_cat(text,"))"); check_not_null(text); double value = 1234.; check_equal(gty_svg_math_resolved_length(owner,tstr_to_v(text),100.,&value),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(value,excess ? 1234. : 64.); check_equal(owner->math_count,0u);
    }
    it("bounds fixed-reference nesting without partial results excess=%u",excess) {
        text = tstr_new(); check_not_null(text); for (unsigned i = 0u; i < GTY_SVG_DEPTH+excess; ++i) { text = tstr_cat(text,"calc("); check_not_null(text); } text = tstr_cat(text,"25%"); check_not_null(text); for (unsigned i = 0u; i < GTY_SVG_DEPTH+excess; ++i) { text = tstr_cat(text,")"); check_not_null(text); } double value = 1234.; check_equal(gty_svg_math_resolved_length(owner,tstr_to_v(text),128.,&value),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(value,excess ? 1234. : 32.);
    }
    it("requires the exact document compile budget without substituting glyph work excess=%u",excess) {
        vstr source = vstr_from_cstr("calc(25% + 128px)"); owner->work_left = source.len-excess; double value = 1234.; check_equal(gty_svg_math_resolved_length(owner,source,1024.,&value),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); check_equal(value,excess ? 1234. : 384.); if (!excess) check_equal(owner->work_left,UINT64_C(0)); check_equal(owner->glyph_work,UINT64_C(0));
    }
    }
    it("rejects a finite used dimension beyond the geometry bound before publication") {
        double value = 1234.; check_equal(gty_svg_math_resolved_length(owner,vstr_from_cstr("calc(100%*1000000)"),1024.,&value),GTY_CAPACITY_EXCEEDED); check_equal(value,1234.); check_equal(owner->math_count,0u);
    }
}

suite("bounded CSS mask length mathematics") {
    before_each() { owner = calloc(1u,sizeof(*owner)); check_not_null(owner); owner->memory.allocator = gty_heap_allocator(); owner->glyph_work = owner->work_left = UINT64_MAX; }
    after_each() { check_equal(owner->temp_bytes,(size_t)0u); free(owner); owner = NULL; }
    for (unsigned i = 0; i < sizeof(expressions)/sizeof(*expressions); ++i) for (unsigned reference = 0; reference < 5u; ++reference) {
    it("evaluates typed math against independent fixed/percentage/negative-space values expression=%u reference=%u",i,reference) {
        static const double references[] = {-16,0,8,40,128}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(expressions[i].text),&value),GTY_OK); check_equal(value.unit,GTY_SVG_TILE_MATH); double actual = NAN; check_equal(gty_svg_math_evaluate(owner,value.math,references[reference],&actual),GTY_OK); check_within(actual,expressions[i].expected[reference],1e-12);
    }
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    it("defers scalar sign divisors until their percentage reference is resolved and preserves failure outputs kind=%u",kind) {
        static const char *values[] = {"calc(4px/sign(25% - 2px))","calc(4px/(sign(25% - 2px) + 1))","calc(4px/abs(sign(25% - 2px)))"}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(values[kind]),&value),GTY_OK);
        static const double refs[] = {0.,8.,40.}; for (unsigned i = 0; i < 3u; ++i) { double result = 1234.; bool zero = kind == 1u ? i == 0u : i == 1u; check_equal(gty_svg_math_evaluate(owner,value.math,refs[i],&result),zero ? GTY_INVALID_DATA : GTY_OK); if (zero) check_equal(result,1234.); else check_equal(result,kind == 0u && i == 0u ? -4. : kind == 1u && i == 2u ? 2. : 4.); }
    }
    }
    for (int base = -4; base <= 4; ++base) for (int exponent = -4; exponent <= 6; ++exponent) {
        if (!base && exponent < 0) continue;
    it("matches bounded integer and reciprocal power oracles including signs and zero exponent base=%d exponent=%d",base,exponent) {
        int product = 1; for (int i = 0; i < (exponent < 0 ? -exponent : exponent); ++i) product *= base; double expected = exponent < 0 ? 1./product : product; tstr text = tstr_format("calc(pow({},{})*1px)",base,exponent); check_not_null(text); gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),GTY_OK); tstr_free(text); double result; check_equal(gty_svg_math_evaluate(owner,value.math,16.,&result),GTY_OK); check_within(result,expected,fabs(expected)*2e-15+1e-300);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds exponent operands operators and enclosing scalar math at exactly128 instructions excess=%u",excess) {
        tstr text = tstr_dup("calc("); check_not_null(text); for (unsigned i = 0; i < 3u+excess; ++i) { text = tstr_cat(text,"abs("); check_not_null(text); } for (unsigned i = 0; i < 31u; ++i) { text = tstr_append_format(text,"{}pow(1,2)",i ? " + " : ""); check_not_null(text); } for (unsigned i = 0; i < 3u+excess; ++i) { text = tstr_cat(text,")"); check_not_null(text); } text = tstr_cat(text,"*1px)"); check_not_null(text); gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); tstr_free(text); if (excess) check_equal(owner->math_count,0u); else { check_equal(value.math.count,128u); double result; check_equal(gty_svg_math_evaluate(owner,value.math,16.,&result),GTY_OK); check_equal(result,31.); }
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("enforces32-level nesting across type-changing forward and inverse calls excess=%u",excess) {
        tstr text = tstr_dup("calc("); check_not_null(text); for (unsigned i = 0; i < 31u+excess; ++i) { text = tstr_cat(text,i%2u ? "asin(" : "sin("); check_not_null(text); } text = tstr_cat(text,"0"); check_not_null(text); for (unsigned i = 0; i < 31u+excess; ++i) { text = tstr_cat(text,")"); check_not_null(text); } text = tstr_cat(text,"*1px)"); check_not_null(text); gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); tstr_free(text); if (excess) check_equal(owner->math_count,0u); else { double result; check_equal(gty_svg_math_evaluate(owner,value.math,8.,&result),GTY_OK); check_equal(result,0.); }
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) for (int quadrant = -16; quadrant <= 16; ++quadrant) {
    it("uses exact angle quadrants and rejects tangent poles without unit guessing kind=%u quadrant=%d",kind,quadrant) {
        static const char *functions[] = {"sin","cos","tan"}; static const int sine[] = {0,1,0,-1},cosine[] = {1,0,-1,0}; unsigned q = (unsigned)((quadrant%4+4)%4); tstr text = tstr_format("calc({}({}deg)*1px)",functions[kind],quadrant*90); check_not_null(text); gty_svg_tile_length value; bool pole = kind == 2u && quadrant%2 != 0; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),pole ? GTY_INVALID_DATA : GTY_OK); tstr_free(text); if (pole) check_equal(owner->math_count,0u); else { double result; check_equal(gty_svg_math_evaluate(owner,value.math,8.,&result),GTY_OK); check_equal(result,(double)(kind == 0u ? sine[q] : kind == 1u ? cosine[q] : 0)); }
    }
    }
    for (unsigned kind = 0; kind < 2u; ++kind) {
    it("keeps representable near-quadrant inputs distinct from exact axes kind=%u",kind) {
        const char *text = kind ? "calc(tan(90.00000001deg)*1px)" : "calc(cos(90.000000000001deg)*1px)"; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(text),&value),GTY_OK); double result; check_equal(gty_svg_math_evaluate(owner,value.math,8.,&result),GTY_OK); check_less(result,0.); if (kind) { check_greater(result,-1e11); check_less(result,-1e8); }
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("checks inverse and tangent domains after resolving percentage-dependent arguments kind=%u",kind) {
        static const char *values[] = {"calc(sin(asin(2*sign(25%)))*1px)","calc(cos(acos(2*sign(25%)))*1px)","calc(tan(asin(sign(25%)))*1px)"}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(values[kind]),&value),GTY_OK); static const double refs[] = {-16,0,16}; for (unsigned i = 0; i < 3u; ++i) { double result = 1234.; check_equal(gty_svg_math_evaluate(owner,value.math,refs[i],&result),i == 1u ? GTY_OK : GTY_INVALID_DATA); check_equal(result,i == 1u ? 0. : 1234.); }
    }
    }
    for (unsigned kind = 0; kind < 2u; ++kind) {
    it("fails excessive finite tangent values instead of censoring them kind=%u",kind) {
        gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(kind ? "calc(tan(90.000000000001deg)*1px)" : "calc(tan(pi/2)*1px)"),&value),GTY_CAPACITY_EXCEEDED); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned kind = 0u; kind < 5u; ++kind) {
    it("propagates reference-dependent exponent and logarithm domain errors without replacing the output kind=%u",kind) {
        static const char *values[] = {"calc(sqrt(sign(25%))*1px)","calc(log(sign(25%))*1px)","calc(pow(0,sign(25%))*1px)","calc(log(4,sign(25%) + 1)*1px)","calc(pow(log(sign(25%)),0)*1px)"}; static const double references[] = {-16.,0.,16.}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(values[kind]),&value),GTY_OK); for (unsigned i = 0; i < 3u; ++i) { bool bad = kind == 0u || kind == 2u ? i == 0u : i < 2u; double result = 1234.; check_equal(gty_svg_math_evaluate(owner,value.math,references[i],&result),bad ? GTY_INVALID_DATA : GTY_OK); if (bad) check_equal(result,1234.); else check_equal(result,kind == 3u ? 2. : kind == 1u ? 0. : kind == 2u ? i == 1u ? 1. : 0. : i == 1u ? 0. : 1.); }
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("preserves representable small nonzero exponent results and rejects only zero-producing underflow kind=%u",kind) {
        static const char *values[] = {"calc(pow(1e-160,2)*1px)","calc(sqrt(1e-300)*1px)","calc(exp(-700)*1px)"}; static const double expected[] = {1e-320,1e-150,9.8596765437597708e-305}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(values[kind]),&value),GTY_OK); double result; check_equal(gty_svg_math_evaluate(owner,value.math,16.,&result),GTY_OK); check_greater(result,0.); check_within(result,expected[kind],expected[kind]*2e-14+5e-324);
    }
    }
    for (unsigned kind = 0; kind < 5u; ++kind) {
    it("rejects finite-profile exponent overflow underflow and magnitude excess atomically kind=%u",kind) {
        static const char *values[] = {"calc(pow(10,13)*1px)","calc(pow(1e-300,2)*1px)","calc(exp(1000)*1px)","calc(exp(-1000)*1px)","calc(pow(2,1000000)*1px)"}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(values[kind]),&value),GTY_CAPACITY_EXCEEDED); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned strategy = 0; strategy < 4u; ++strategy) for (unsigned negative = 0; negative < 2u; ++negative) for (int numerator = -13; numerator <= 13; ++numerator) {
    it("matches integer rational rounding oracles across signs exact multiples and ties strategy=%u negative=%u numerator=%d",strategy,negative,numerator) {
        static const char *strategies[] = {"nearest","up","down","to-zero"}; tstr text = tstr_format("round({},{}px/2,{}3px)",strategies[strategy],numerator,negative ? "-" : ""); check_not_null(text); gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),GTY_OK); tstr_free(text); double result; check_equal(gty_svg_math_evaluate(owner,value.math,16.,&result),GTY_OK); int lower = numerator >= 0 ? numerator/6 : -((5-numerator)/6),upper = numerator%6 ? lower+1 : lower,expected = strategy == 1u ? upper : strategy == 2u ? lower : strategy == 3u ? numerator < 0 ? upper : lower : numerator-lower*6 < upper*6-numerator ? lower : upper; check_equal(result,(double)expected*3.);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds variadic hypot at exactly128 emitted operations excess=%u",excess) {
        tstr text = tstr_dup("hypot("); check_not_null(text); for (unsigned i = 0; i < 64u+excess; ++i) { text = tstr_append_format(text,"{}1px",i ? "," : ""); check_not_null(text); } text = tstr_cat(text,")"); check_not_null(text); gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); tstr_free(text); if (excess) check_equal(owner->math_count,0u); else { check_equal(value.math.count,128u); double result; check_equal(gty_svg_math_evaluate(owner,value.math,8.,&result),GTY_OK); check_within(result,8.,1e-13); }
    }
    }
    it("evaluates small vector norms without squaring their components into zero") {
        gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr("hypot(1e-300px,1e-300px)"),&value),GTY_OK); double result; check_equal(gty_svg_math_evaluate(owner,value.math,8.,&result),GTY_OK); check_greater(result,0.); check_within(result,1.4142135623730951e-300,1e-314);
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    it("resolves signed step percentages at use and rejects zero steps without partial output kind=%u",kind) {
        static const char *values[] = {"round(10px,25%)","mod(10px,25%)","rem(10px,25%)"}; static const double refs[] = {-16,0,8,40,128},expected[][5] = {{12,0,10,10,0},{-2,0,0,0,10},{2,0,0,0,10}}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(values[kind]),&value),GTY_OK); for (unsigned i = 0u; i < 5u; ++i) { double result = 1234.; check_equal(gty_svg_math_evaluate(owner,value.math,refs[i],&result),i == 1u ? GTY_INVALID_DATA : GTY_OK); check_equal(result,i == 1u ? 1234. : expected[kind][i]); }
    }
    }
    for (unsigned kind = 0u; kind < 3u; ++kind) {
    it("fails norm overflow rounded magnitude overflow and unrepresentable open modulus endpoints kind=%u",kind) {
        static const char *values[] = {"hypot(1000000px*1000000,1000000px*1000000)","round(up,1000000px*1000000,700000px*1000000)","mod(-1e-300px,1000000px*1000000)"}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(values[kind]),&value),GTY_CAPACITY_EXCEEDED); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned kind = 0; kind < 4u; ++kind) {
    it("keeps internal computed signed zeros and censors top-level zero for unary functions kind=%u",kind) {
        static const char *values[] = {"calc(sign(0px* -1)*1px)","abs(0px* -1)","calc(min(0,sign(0px* -1))*1px)","calc(max(sign(0px* -1),0)*1px)"}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(values[kind]),&value),GTY_OK); double result = 1.; check_equal(gty_svg_math_evaluate(owner,value.math,8.,&result),GTY_OK); check_equal(result,0.); check_false(signbit(result));
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("charges unary instructions to the exact128-op expression bound and rolls back excess=%u",excess) {
        tstr text = tstr_new(); check_not_null(text); for (unsigned i = 0; i < 3u+excess; ++i) { text = tstr_cat(text,"abs("); check_not_null(text); } text = tstr_cat(text,"calc("); check_not_null(text); for (unsigned i = 0; i < 63u; ++i) { text = tstr_append_format(text,"{}1px",i ? " + " : ""); check_not_null(text); } text = tstr_cat(text,")"); check_not_null(text); for (unsigned i = 0; i < 3u+excess; ++i) { text = tstr_cat(text,")"); check_not_null(text); } gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); tstr_free(text); if (excess) check_equal(owner->math_count,0u); else { check_equal(value.math.count,128u); double result; check_equal(gty_svg_math_evaluate(owner,value.math,16.,&result),GTY_OK); check_equal(result,63.); }
    }
    }
    for (unsigned i = 0; i < sizeof(invalid)/sizeof(*invalid); ++i) {
    it("rejects invalid numeric grammar/types/functions and zero division atomically case=%u",i) {
        gty_svg_tile_length value,original; memset(&value,0x5a,sizeof(value)); memcpy(&original,&value,sizeof(value)); check_equal(gty_svg_math_length(owner,vstr_from_cstr(invalid[i]),&value),GTY_INVALID_DATA); check_equal(&value,&original,sizeof(value)); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned unit = 0; unit < 7u; ++unit) for (unsigned negative = 0; negative < 2u; ++negative) {
    it("converts absolute CSS units at96px/in without a font or device DPI unit=%u negative=%u",unit,negative) {
        static const char *units[] = {"96px","1in","2.54cm","25.4mm","101.6Q","72pt","6pc"}; tstr text = tstr_format("{}{}",negative ? "-" : "",units[unit]); check_not_null(text); gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),GTY_OK); tstr_free(text); check_equal(value.unit,GTY_SVG_TILE_LENGTH); check_within(value.value,negative ? -96. : 96.,3e-14); check_equal(owner->math_count,0u); check_equal(value.math.count,0u);
    }
    }
    for (unsigned reference = 0; reference < 5u; ++reference) {
    it("re-evaluates branch-dependent used sizes and edge offsets across changing and negative available space reference=%u",reference) {
        static const double areas[] = {4,8,12,40,128}; double width = areas[reference]; gty_svg_tile_style style = {0}; gty_svg_tile_size size; check_equal(gty_svg_tile_parse_size(owner,vstr_from_cstr("clamp(6px,50%,20px) 2px"),&size),GTY_OK); memcpy(style.size,size.axis,sizeof(style.size)); check_equal(gty_svg_tile_parse_position(owner,vstr_from_cstr("right min(25%,2px) bottom calc(50% - 1px)"),style.position),GTY_OK);
        gty_svg_tile_rect area = {10,20,width,8}; gty_svg_tiles tiles; check_equal(gty_svg_tiles_layout(owner,&style,4u,2u,area,&tiles),GTY_OK); double expected = fmax(6.,fmin(width*.5,20.)),space = width-expected; check_equal(tiles.axis[0].extent,expected); check_equal(tiles.axis[0].origin,10.+space-fmin(space*.25,2.)); check_equal(tiles.axis[1].origin,24.);
    }
    }
    for (unsigned value = 0; value < 4u; ++value) {
    it("applies nonnegative used-size range to math while rejecting negative literal sizes value=%u",value) {
        static const char *values[] = {"calc(-1px)","calc(5px - 10px)","min(-1px,50%)","clamp(-5px,-2px,-1px)"}; gty_svg_tile_style style = {0}; gty_svg_tile_size size; check_equal(gty_svg_tile_parse_size(owner,vstr_from_cstr(values[value]),&size),GTY_OK); memcpy(style.size,size.axis,sizeof(style.size)); gty_svg_tile_rect area = {0,0,8,8}; gty_svg_tiles tiles; check_equal(gty_svg_tiles_layout(owner,&style,4u,2u,area,&tiles),GTY_OK); check_true(tiles.empty); check_equal(tiles.axis[0].extent,0.); check_equal(tiles.axis[1].extent,0.); check_equal(gty_svg_tile_parse_size(owner,vstr_from_cstr("-1px"),&size),GTY_INVALID_DATA);
    }
    }
    for (unsigned kind = 0; kind < 2u; ++kind) {
    it("rolls back incomplete multi-axis compilation without changing earlier immutable expressions kind=%u",kind) {
        gty_svg_tile_length first; check_equal(gty_svg_math_length(owner,vstr_from_cstr("calc(50% + 1px)"),&first),GTY_OK); unsigned checkpoint = owner->math_count; gty_svg_tile_size size,original_size; gty_svg_tile_position position[2],original_position[2]; memset(&size,0x5a,sizeof(size)); memcpy(&original_size,&size,sizeof(size)); memset(position,0x5a,sizeof(position)); memcpy(original_position,position,sizeof(position));
        check_equal(kind ? gty_svg_tile_parse_position(owner,vstr_from_cstr("calc(25% + 2px) bad"),position) : gty_svg_tile_parse_size(owner,vstr_from_cstr("calc(25% + 2px) bad"),&size),GTY_INVALID_DATA); check_equal(owner->math_count,checkpoint); check_equal(&size,&original_size,sizeof(size)); check_equal(position,original_position,sizeof(position)); double result; check_equal(gty_svg_math_evaluate(owner,first.math,8.,&result),GTY_OK); check_equal(result,5.);
    }
    }
    for (unsigned form = 0; form < 2u; ++form) for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds nested functions and parentheses at the shared32-level limit form=%u excess=%u",form,excess) {
        tstr text = tstr_new(); check_not_null(text); unsigned nesting = GTY_SVG_DEPTH+excess; for (unsigned i = 0; i < nesting; ++i) { text = tstr_cat(text,!form || !i ? "calc(" : "("); check_not_null(text); } text = tstr_cat(text,"1px"); check_not_null(text); for (unsigned i = 0; i < nesting; ++i) { text = tstr_cat(text,")"); check_not_null(text); }
        gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); tstr_free(text); if (!excess) { double result; check_equal(gty_svg_math_evaluate(owner,value.math,8.,&result),GTY_OK); check_equal(result,1.); } else check_equal(owner->math_count,0u);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds individual expressions while admitting at least the CSS minimum20 terms excess=%u",excess) {
        tstr text = tstr_dup("calc("); check_not_null(text); for (unsigned i = 0; i < GTY_SVG_MATH_EXPRESSION_OPS/2u+excess; ++i) { text = tstr_append_format(text,"{}1px",i ? " + " : ""); check_not_null(text); } text = tstr_cat(text,")"); check_not_null(text); gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&value),excess ? GTY_CAPACITY_EXCEEDED : GTY_OK); tstr_free(text); if (!excess) { check_equal(value.math.count,127u); double result; check_equal(gty_svg_math_evaluate(owner,value.math,0.,&result),GTY_OK); check_equal(result,64.); } else check_equal(owner->math_count,0u);
    }
    }
    it("admits exactly the document bytecode capacity and preserves old slices on overflow") {
        tstr text = tstr_dup("calc("); check_not_null(text); for (unsigned i = 0; i < 64u; ++i) { text = tstr_append_format(text,"{}1px",i ? " + " : ""); check_not_null(text); } text = tstr_cat(text,")"); check_not_null(text); gty_svg_tile_length first; check_equal(gty_svg_math_length(owner,tstr_to_v(text),&first),GTY_OK); gty_svg_tile_length last = first;
        while (owner->math_count+127u <= GTY_SVG_MATH_DOCUMENT_OPS) check_equal(gty_svg_math_length(owner,tstr_to_v(text),&last),GTY_OK); tstr_free(text); while (owner->math_count < GTY_SVG_MATH_DOCUMENT_OPS) check_equal(gty_svg_math_length(owner,vstr_from_cstr("calc(1px)"),&last),GTY_OK);
        gty_svg_tile_length original = last; check_equal(gty_svg_math_length(owner,vstr_from_cstr("calc(1px)"),&last),GTY_CAPACITY_EXCEEDED); check_equal(&last,&original,sizeof(last)); check_equal(owner->math_count,(unsigned)GTY_SVG_MATH_DOCUMENT_OPS); double result; check_equal(gty_svg_math_evaluate(owner,first.math,0.,&result),GTY_OK); check_equal(result,64.); check_equal(gty_svg_math_evaluate(owner,last.math,0.,&result),GTY_OK); check_equal(result,1.);
    }
    for (unsigned kind = 0; kind < 4u; ++kind) {
    it("rejects arithmetic overflow/underflow during compilation without publishing a slice kind=%u",kind) {
        static const char *values[] = {"calc(10000000px*10000000)","calc(1px/(1e-300*1e-300))","calc(1px/1e-300)","calc(1e-301%)"}; gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(values[kind]),&value),GTY_CAPACITY_EXCEEDED); check_equal(owner->math_count,0u);
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("propagates reference-dependent overflow/underflow and invalid references without changing output kind=%u",kind) {
        gty_svg_tile_length value; check_equal(gty_svg_math_length(owner,vstr_from_cstr(kind == 1u ? "calc(1e-300%)" : "calc(100%*10000000)"),&value),GTY_OK); double actual = 1234.; check_equal(gty_svg_math_evaluate(owner,value.math,kind == 0u ? 1e6 : kind == 1u ? 1e-100 : NAN,&actual),kind == 2u ? GTY_INVALID_DATA : GTY_CAPACITY_EXCEEDED); check_equal(actual,1234.);
    }
    }
    for (unsigned budget = 0; budget < 3u; ++budget) {
    it("admits exact parse/evaluation work and rejects one less atomically budget=%u",budget) {
        const vstr text = vstr_from_cstr("abs(clamp(1px,50% + 1px,8px)/sign(50%))"); uint64_t used = 0u;
        for (unsigned run = 0; run < 3u; ++run) { owner->glyph_work = owner->work_left = UINT64_MAX; owner->math_count = 0u; gty_svg_tile_length value,original; memset(&value,0x5a,sizeof(value)); memcpy(&original,&value,sizeof(value)); if (budget == 0u && run) owner->work_left = text.len-(run == 2u ? 1u : 0u);
            gty_status status = gty_svg_math_length(owner,text,&value); if (budget == 0u) { check_equal(status,run == 2u ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (run == 1u) check_equal(owner->work_left,UINT64_C(0)); if (run == 2u) { check_equal(&value,&original,sizeof(value)); check_equal(owner->math_count,0u); } }
            else { check_equal(status,GTY_OK); if (run) { if (budget == 1u) owner->glyph_work = used-(run == 2u ? 1u : 0u); else owner->work_left = used-(run == 2u ? 1u : 0u); } uint64_t before = budget == 1u ? owner->glyph_work : owner->work_left; double result = 1234.; check_equal(gty_svg_math_evaluate(owner,value.math,8.,&result),run == 2u ? GTY_CAPACITY_EXCEEDED : GTY_OK); if (!run) used = before-(budget == 1u ? owner->glyph_work : owner->work_left); else if (run == 1u) { check_equal(budget == 1u ? owner->glyph_work : owner->work_left,UINT64_C(0)); check_equal(result,5.); } else check_equal(result,1234.); }
        }
    }
    }
    for (unsigned kind = 0; kind < 3u; ++kind) {
    it("does not commit tile layout after mathematical size/edge-offset/work failure kind=%u",kind) {
        gty_svg_tile_style style = {0}; gty_svg_tile_size size; check_equal(gty_svg_tile_parse_size(owner,vstr_from_cstr(kind == 0u ? "calc(100%*10000000) 2px" : "4px 2px"),&size),GTY_OK); memcpy(style.size,size.axis,sizeof(style.size)); check_equal(gty_svg_tile_parse_position(owner,vstr_from_cstr(kind == 1u ? "right calc(1e-300px) top" : "calc(25% + 1px) 0"),style.position),GTY_OK); if (kind == 2u) owner->glyph_work = 128u;
        gty_svg_tile_rect area = {0,0,kind == 0u ? 1e6 : 8.,8.}; gty_svg_tiles actual,original; memset(&actual,0x5a,sizeof(actual)); memcpy(&original,&actual,sizeof(actual)); check_equal(gty_svg_tiles_layout(owner,&style,4u,2u,area,&actual),GTY_CAPACITY_EXCEEDED); check_equal(&actual,&original,sizeof(actual));
    }
    }
    it("keeps grammar mutation inputs bounded and preserves every failed compile transaction") {
        uint32_t seed = UINT32_C(0x193a728d); unsigned accepted = 0u,rejected = 0u;
        static const char alphabet[] = "0123456789px%+-*/,(). abcdefinlmnotXYZ\t";
        for (unsigned i = 0; i < sizeof(expressions)/sizeof(*expressions); ++i) for (unsigned mutation = 0; mutation < 128u; ++mutation) {
            char text[256]; size_t length = strlen(expressions[i].text); check_less(length,sizeof(text)); memcpy(text,expressions[i].text,length); seed = seed*UINT32_C(1664525)+UINT32_C(1013904223); size_t at = seed%length; seed = seed*UINT32_C(1664525)+UINT32_C(1013904223); text[at] = alphabet[seed%(sizeof(alphabet)-1u)]; owner->math_count = 0u;
            gty_svg_tile_length value,original; memset(&value,0x5a,sizeof(value)); memcpy(&original,&value,sizeof(value)); gty_status status = gty_svg_math_length(owner,vstr_from_buf(text,length),&value);
            if (status == GTY_OK) { ++accepted; if (value.unit == GTY_SVG_TILE_MATH) { check_less_equal(value.math.count,(unsigned)GTY_SVG_MATH_EXPRESSION_OPS); check_equal(owner->math_count,(unsigned)value.math.count); for (unsigned reference = 0; reference < 3u; ++reference) { static const double references[] = {-16.,0.,128.}; double actual = 1234.; status = gty_svg_math_evaluate(owner,value.math,references[reference],&actual); check_true(status == GTY_OK || status == GTY_CAPACITY_EXCEEDED || status == GTY_INVALID_DATA); if (status == GTY_OK) check_true(isfinite(actual)); else check_equal(actual,1234.); } } }
            else { ++rejected; check_true(status == GTY_INVALID_DATA || status == GTY_CAPACITY_EXCEEDED); check_equal(&value,&original,sizeof(value)); check_equal(owner->math_count,0u); }
        }
        check_greater(accepted,50u); check_greater(rejected,50u);
    }
}
