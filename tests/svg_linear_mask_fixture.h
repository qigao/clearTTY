#ifndef CLEARTTY_SVG_LINEAR_MASK_FIXTURE_H
#define CLEARTTY_SVG_LINEAR_MASK_FIXTURE_H
#include "svg_image_mask_fixture.h"

enum { TEST_LINEAR_MASK_CASES = 94u };
/* Authored two-pixel masks. Expected values are cell integrals of ramps,
 * triangles and constant strips, independent of production stop/layout code. */
static inline tstr test_svg_linear_mask_document(unsigned kind,unsigned mode,unsigned syntax,unsigned context) {
    static const char *sources[] = {
        "linear-gradient(transparent,currentColor)",
        "linear-gradient(to right,transparent,currentColor)",
        "linear-gradient(0,transparent,currentColor)",
        "linear-gradient(-90deg,transparent,currentColor)",
        "linear-gradient(to bottom right,transparent 50%,currentColor 50%)",
        "linear-gradient(to right bottom,transparent 25%,currentColor 75%)",
        "linear-gradient(.25turn,transparent 0% 50%,currentColor 50% 100%)",
        "repeating-linear-gradient(100grad,transparent 0%,currentColor 25%)",
        "repeating-linear-gradient(90deg,currentColor 50%,transparent 50%)",
        "linear-gradient(90deg,rgba(0,255,0,.5),currentColor)",
        "linear-gradient(90deg,transparent calc(25% - 32px),currentColor calc(50% + 64px))",
        "linear-gradient(90deg,transparent,rgba(0,255,0,.5),currentColor)",
        "linear-gradient(90deg,transparent 50%,currentColor 25%)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(to top left,transparent 25%,currentColor 75%)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(calc(45deg + .125turn),transparent,currentColor)",
        "linear-gradient(min(100grad,.5turn),transparent,currentColor)",
        "linear-gradient(max(.125turn,90deg),transparent,currentColor)",
        "linear-gradient(clamp(0deg,.5turn,100grad),transparent,currentColor)",
        "linear-gradient(clamp(none,100grad,none),transparent,currentColor)",
        "linear-gradient(calc((1turn - 180deg)/2),transparent,currentColor)",
        "linear-gradient(calc(90deg* -1),transparent,currentColor)",
        "repeating-linear-gradient(calc(45deg + 45deg),transparent 0%,currentColor 25%)",
        "linear-gradient(90deg,transparent,25%,currentColor)",
        "linear-gradient(90deg,transparent,70.71067811865475%,currentColor)",
        "linear-gradient(90deg,transparent,0%,currentColor)",
        "linear-gradient(90deg,transparent,100%,currentColor)",
        "linear-gradient(90deg,transparent,calc(10% + 19.2px),currentColor)",
        "repeating-linear-gradient(90deg,transparent 0%,6.25%,currentColor 25%)",
        "linear-gradient(90deg,rgba(0,255,0,.5),25%,currentColor)",
        "linear-gradient(to bottom right,transparent,70.71067811865475%,currentColor)",
        "linear-gradient(abs(-90deg),transparent,currentColor)",
        "linear-gradient(calc(sign(-1)* -90deg),transparent,currentColor)",
        "linear-gradient(90deg,transparent abs(-25%),currentColor abs(-75%))",
        "linear-gradient(90deg,transparent,abs(-25%),currentColor)",
        "linear-gradient(90deg,transparent,calc(25%/sign(50%)),currentColor)",
        "linear-gradient(90deg,transparent calc(sign(-1)*0px),currentColor calc(abs(-1)*100%))",
        "linear-gradient(hypot(54deg,72deg),transparent,currentColor)",
        "linear-gradient(round(nearest,45deg,90deg),transparent,currentColor)",
        "linear-gradient(round(up,-100deg,90deg),transparent,currentColor)",
        "linear-gradient(round(down,100deg,90deg),transparent,currentColor)",
        "linear-gradient(round(to-zero,100deg,90deg),transparent,currentColor)",
        "linear-gradient(mod(450deg,360deg),transparent,currentColor)",
        "linear-gradient(rem(-450deg,360deg),transparent,currentColor)",
        "linear-gradient(90deg,transparent mod(-75%,100%),currentColor mod(175%,100%))",
        "linear-gradient(90deg,transparent,hypot(15%,20%),currentColor)",
        "linear-gradient(90deg,transparent,round(26%,5%),currentColor)",
        "linear-gradient(90deg,transparent,mod(125%,100%),currentColor)",
        "linear-gradient(90deg,transparent,rem(125%,100%),currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(calc(pow(3,2)*10deg),transparent,currentColor)",
        "linear-gradient(calc(sqrt(81)*10deg),transparent,currentColor)",
        "linear-gradient(calc(log(512,2)*10deg),transparent,currentColor)",
        "linear-gradient(calc(exp(log(9))*10deg),transparent,currentColor)",
        "linear-gradient(calc(log(exp(2))*.125turn),transparent,currentColor)",
        "linear-gradient(90deg,transparent calc(pow(.5,2)*100%),currentColor calc(sqrt(.5625)*100%))",
        "linear-gradient(90deg,transparent,calc(log(2,16)*100%),currentColor)",
        "linear-gradient(90deg,transparent,calc(exp(log(.25))*100%),currentColor)",
        "linear-gradient(90deg,transparent,calc(sqrt(.0625)*100%),currentColor)",
        "linear-gradient(90deg,transparent,calc(pow(.5,2)*100%),currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(asin(1),transparent,currentColor)",
        "linear-gradient(acos(0),transparent,currentColor)",
        "linear-gradient(atan2(1,0),transparent,currentColor)",
        "linear-gradient(atan2(1px,0px),transparent,currentColor)",
        "linear-gradient(atan2(100%,0%),transparent,currentColor)",
        "linear-gradient(calc(atan(1)*2),transparent,currentColor)",
        "linear-gradient(calc(sin(90deg)*100grad),transparent,currentColor)",
        "linear-gradient(calc(cos(0)*100grad),transparent,currentColor)",
        "linear-gradient(calc(tan(45deg)*100grad),transparent,currentColor)",
        "linear-gradient(calc(sin(pi/2)*100grad),transparent,currentColor)",
        "linear-gradient(calc(log(e)*100grad),transparent,currentColor)",
        "linear-gradient(atan2(-1,0),transparent,currentColor)",
        "linear-gradient(asin(-1),transparent,currentColor)",
        "linear-gradient(90deg,transparent calc(sin(30deg)*50%),currentColor calc(cos(60deg)*150%))",
        "linear-gradient(90deg,transparent,calc(sin(30deg)*50%),currentColor)",
        "linear-gradient(90deg,transparent,calc(cos(60deg)*50%),currentColor)",
        "linear-gradient(90deg,transparent,calc(tan(45deg)*25%),currentColor)",
        "linear-gradient(90deg,transparent,calc(sin(atan2(3px,4px))*5% + 22%),currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)",
        "linear-gradient(90deg,transparent,currentColor)"
    },*modes[] = {"match-source","alpha","luminance"};
    const char *size = kind == 13u || kind == 14u ? "64px 64px" : kind == 15u ? "contain" : kind == 16u ? "cover" : kind == 17u || kind == 18u ? "48px 48px" : kind == 20u ? "calc(-1px)" : kind == 42u ? "abs(-128px)" : kind == 55u ? "hypot(76.8px,102.4px)" : kind == 56u ? "round(nearest,127px,64px)" : kind == 57u ? "128px" : kind == 68u ? "calc(pow(2,7)*1px)" : kind == 69u ? "calc(sqrt(16384)*1px)" : kind == 70u ? "calc(log(65536,2)*8px)" : kind == 71u ? "calc(exp(log(128))*1px)" : kind == 91u ? "calc(sin(90deg)*128px)" : kind == 92u ? "calc(cos(atan2(0px,25%))*128px)" : "auto";
    const char *repeat = kind == 14u ? "repeat" : kind == 17u ? "space" : kind == 18u ? "round" : "no-repeat",*position = kind == 13u ? "center" : kind == 57u ? "mod(-128px,128px)" : kind == 72u ? "calc(log(1)*1px)" : kind == 93u ? "calc(cos(90deg)*1px)" : "0";
    tstr style = syntax == 1u ? tstr_format("mask-size:0px;mask-repeat:space;mask-position:99%;mask:{} {} {}/{} fill-box {}",modes[mode],repeat,position,size,sources[kind]) : tstr_format("mask-image:{};mask-mode:{};mask-size:{};mask-position:{};mask-repeat:{};mask-origin:fill-box;mask-clip:fill-box",sources[kind],modes[mode],size,position,repeat);
    if (!style) return NULL;
    /* Inherit independent layout/mode lists while applying the image once. */
    tstr selected = syntax == 2u ? tstr_format("<g style='{};mask-image:none'><g style='mask-image:{};mask-mode:inherit;mask-size:inherit;mask-position:inherit;mask-repeat:inherit;mask-origin:inherit;mask-clip:inherit'>",style,sources[kind]) : tstr_format("<g style='{}'>",style);
    tstr_free(style); if (!selected) return NULL;
    const char *close = syntax == 2u ? "</g></g>" : "</g>"; tstr result;
    if (context == 1u) result = tstr_format(TEST_SVG_BEGIN "<use id='glyph2' href='#piece'/><defs><g id='piece'>{}<rect " TEST_MASK_RECT " fill='red'/>{}</g></defs>" TEST_SVG_END,selected,close);
    else if (context == 2u) result = tstr_format(TEST_SVG_BEGIN "<svg id='glyph2' x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'>{}<rect width='128' height='128' fill='red'/>{}</svg>" TEST_SVG_END,selected,close);
    else if (context == 3u) result = tstr_format(TEST_SVG_BEGIN "<use id='glyph2' href='#s' x='64' y='-768' width='128' height='128'/><defs><symbol id='s' viewBox='0 0 128 128'>{}<rect width='128' height='128' fill='red'/>{}</symbol></defs>" TEST_SVG_END,selected,close);
    else if (context == 4u) result = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' id='glyph2'>{}<rect " TEST_MASK_RECT " fill='red'/>{}</svg>",selected,close);
    else result = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' {}>{}<rect " TEST_MASK_RECT " fill='red'/>{}</g><clipPath id='cut'><rect x='64' y='-768' width='64' height='128'/></clipPath>" TEST_SVG_END,context == 5u ? "opacity='.5' clip-path='url(#cut)'" : context == 6u ? "color='rgba(51,102,153,.25)'" : "",selected,close);
    tstr_free(selected); return result;
}
static inline double test_svg_linear_mask_expected(unsigned kind,unsigned mode,unsigned context,const uint8_t ink[4],unsigned x,unsigned y) {
    double luma = context == 6u ? .2125*.2+.7154*.4+.0721*.6 : (.2125*ink[0]+.7154*ink[1]+.0721*ink[2])/255.,opacity = context == 6u ? .25 : 1.;
    double t = (x+.5)/2.,fixed = 0.;
    if (kind == 0u) t = (y+.5)/2.; else if (kind == 2u) t = 1.-(y+.5)/2.; else if (kind == 3u || kind == 27u || kind == 45u || kind == 49u || kind == 84u || kind == 85u) t = 1.-t;
    else if (kind == 4u) t = (x+y)/2.;
    else if (kind == 5u || kind == 19u) { t = x+y == 0u ? 1./12. : x+y == 2u ? 11./12. : .5; if (kind == 19u) t = 1.-t; }
    else if (kind == 6u || kind == 12u) t = x;
    else if (kind == 7u || kind == 8u || kind == 14u || kind == 28u) t = .5;
    else if (kind == 9u) fixed = .5*(1.-t);
    else if (kind == 11u) { fixed = .25; t = x ? .5 : 0.; }
    else if (kind == 13u) t = x ? .1875 : .0625;
    else if (kind == 17u) t = .28125;
    else if (kind == 18u) t = x ? 7./12. : 5./12.;
    else if (kind == 20u) t = 0.;
    else if (kind == 29u || kind == 33u || kind == 35u) { t = x ? (4.-sqrt(2.))/3. : sqrt(2.)/3.; if (kind == 35u) fixed = .5*(1.-t); }
    else if (kind == 30u) t = x ? 7./12. : 1./12.;
    else if (kind == 31u) t = 1.;
    else if (kind == 32u) t = 0.;
    else if (kind == 34u) t = 2./3.;
    else if (kind == 36u) t = x+y == 0u ? 7./96. : x+y == 2u ? 55./96. : 25./96.;
    else if (kind == 39u || kind == 50u || kind == 63u || kind == 86u) t = x ? .875 : .125;
    else if (kind == 40u || kind == 41u || (kind >= 51u && kind <= 54u) || (kind >= 64u && kind <= 67u) || (kind >= 87u && kind <= 90u)) t = x ? (4.-sqrt(2.))/3. : sqrt(2.)/3.;
    double result = mode == 2u ? fixed*.7154+t*opacity*luma : fixed+t*opacity;
    return context == 5u ? x ? 0. : result*.5 : result;
}
static inline tstr test_svg_linear_mask_layers_document(unsigned op,unsigned mode,unsigned order,bool shorthand) {
    static const char *ops[] = {"add","subtract","intersect","exclude"},*modes[] = {"match-source","alpha","luminance"};
    static const int sources[][4] = {{0,1,2,-1},{2,0,1,-1},{-1,0,2,1},{0,-1,1,2}};
    tstr uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); if (!uri) return NULL;
    tstr list = tstr_new(); if (!list) { tstr_free(uri); return NULL; }
    for (unsigned i = 0; i < 4u; ++i) {
        int entry = sources[order][i]; tstr source = entry == 1 ? tstr_format("url({})",uri) : tstr_dup(entry == 0 ? "linear-gradient(90deg,transparent,currentColor)" : entry == 2 ? "url(#m)" : "none");
        if (!source) { tstr_free(list); tstr_free(uri); return NULL; }
        list = shorthand ? tstr_append_format(list,"{}{} 0/128px 128px no-repeat fill-box {} {}",i ? "," : "",source,modes[mode],ops[op]) : tstr_append_format(list,"{}{}",i ? "," : "",source); tstr_free(source); if (!list) { tstr_free(uri); return NULL; }
    }
    tstr style = shorthand ? tstr_format("mask:{}",list) : tstr_format("mask-image:{};mask-position:0;mask-size:128px 128px;mask-repeat:no-repeat;mask-origin:fill-box;mask-clip:fill-box;mask-mode:{};mask-composite:{}",list,modes[mode],ops[op]); tstr_free(list); tstr_free(uri); if (!style) return NULL;
    tstr result = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' style='{};image-rendering:optimizeSpeed'><rect " TEST_MASK_RECT " fill='red'/></g><mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor' opacity='.5'/></mask>" TEST_SVG_END,style); tstr_free(style); return result;
}
static inline double test_svg_linear_mask_layers_expected(unsigned op,unsigned mode,unsigned order,const uint8_t ink[4],unsigned x,unsigned y) {
    static const int sources[][4] = {{0,1,2,-1},{2,0,1,-1},{-1,0,2,1},{0,-1,1,2}}; double result = 0.,luma = (.2125*ink[0]+.7154*ink[1]+.0721*ink[2])/255.;
    for (unsigned j = 4u; j > 0u;) { unsigned i = --j; int entry = sources[order][i]; double s = entry < 0 ? 0. : entry == 0 ? test_svg_linear_mask_expected(1u,mode,0u,ink,x,y) : entry == 1 ? test_svg_image_mask_expected(0u,mode,0u,x,y) : .5*(mode == 1u ? 1. : luma);
        result = i == 3u ? s : op == 0u ? s+result*(1.-s) : op == 1u ? s*(1.-result) : op == 2u ? s*result : s*(1.-result)+result*(1.-s);
    } return result;
}
#endif
