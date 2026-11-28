#ifndef CLEARTTY_SVG_MASK_FIXTURE_H
#define CLEARTTY_SVG_MASK_FIXTURE_H
#include "svg_font_fixture.h"
#include <core/fmt.h>

#define TEST_MASK_RECT "x='64' y='-768' width='128' height='128'"
#define TEST_MASK_DYNAMIC "<mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor'/></mask>"
/* Authored two-pixel geometry; expected colors below come from the independent
 * source-over and SVG luminance equations, without reading a constructor tape. */
static inline tstr test_svg_mask_document(unsigned kind,bool reference) {
    static const char *content[] = {
        "<rect " TEST_MASK_RECT " fill='red' mask='url(#m)'/>",
        "<rect " TEST_MASK_RECT " fill='currentColor' mask='url(#m)'/>",
        "<rect " TEST_MASK_RECT " fill='blue' mask='url(#m)'/>",
        "<rect " TEST_MASK_RECT " fill='currentColor' mask='url(#m)'/>",
        "<rect " TEST_MASK_RECT " fill='blue' opacity='.5'/><rect " TEST_MASK_RECT " fill='red' mask='url(#m)'/>",
        "<rect " TEST_MASK_RECT " fill='red' mask='url(#m)'/><rect " TEST_MASK_RECT " fill='blue' opacity='.5'/>",
        "<g opacity='.5' clip-path='url(#c)'><rect " TEST_MASK_RECT " fill='red' mask='url(#m)'/></g>",
        "<rect " TEST_MASK_RECT " fill='red' mask='url(#m)'/>",
        "<rect " TEST_MASK_RECT " fill='red'/>",
        "<path d='M64 -768H192' fill='none' marker-start='url(#v)'/>",
        "<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><rect width='128' height='128' fill='red' mask='url(#m)'/></svg>",
        "<rect " TEST_MASK_RECT " fill='currentColor' mask='url(#m)'/>"
    };
    static const char *definitions[] = {
        TEST_MASK_DYNAMIC,
        "<mask id='m' maskContentUnits='objectBoundingBox' mask-type='alpha'><rect width='1' height='1' fill='currentColor'/></mask>",
        "<mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='url(#p)'/></mask><linearGradient id='p'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient>",
        "<mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor' mask='url(#n)'/></mask><mask id='n' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor'/></mask>",
        TEST_MASK_DYNAMIC,TEST_MASK_DYNAMIC,
        TEST_MASK_DYNAMIC "<clipPath id='c'><rect " TEST_MASK_RECT "/></clipPath>",
        "<mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor' opacity='.5'/><rect width='1' height='1' fill='lime' opacity='.5'/></mask>",
        TEST_MASK_DYNAMIC,
        TEST_MASK_DYNAMIC "<marker id='v' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='128'><rect width='128' height='128' fill='red' mask='url(#m)'/></marker>",
        TEST_MASK_DYNAMIC,
        "<mask id='m' mask-type='alpha' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor' mask='url(#n)'/></mask><mask id='n' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor'/></mask>"
    };
    if (kind == 8u) return reference ? tstr_format("<svg xmlns='http://www.w3.org/2000/svg' id='glyph2' mask='url(#m)'><use href='#piece'/><defs><g id='piece'>{}</g>{}</defs></svg>",content[kind],definitions[kind]) : tstr_format("<svg xmlns='http://www.w3.org/2000/svg' id='glyph2' mask='url(#m)'>{}<defs>{}</defs></svg>",content[kind],definitions[kind]);
    return reference ? tstr_format(TEST_SVG_BEGIN "<use id='glyph2' href='#piece'/><defs><g id='piece'>{}</g>{}</defs>" TEST_SVG_END,content[kind],definitions[kind]) : tstr_format(TEST_SVG_BEGIN "<g id='glyph2'>{}</g><defs>{}</defs>" TEST_SVG_END,content[kind],definitions[kind]);
}
static inline void test_svg_mask_expected(unsigned kind,unsigned x,const uint8_t ink[4],double rgb[3],double *alpha) {
    double fg[3] = {ink[0]/255.,ink[1]/255.,ink[2]/255.};
    double k = .2125*fg[0]+.7154*fg[1]+.0721*fg[2];
    rgb[0] = 1.; rgb[1] = rgb[2] = 0.; *alpha = k;
    if (kind == 1u || kind == 3u || kind == 11u) { for (unsigned c = 0; c < 3u; ++c) rgb[c] = fg[c]; *alpha = kind == 1u ? 1. : kind == 3u ? k*k : k; }
    if (kind == 2u) { double t = (x+.5)/2.; rgb[0] = 0.; rgb[2] = 1.; *alpha = .2125*(1.-t)+k*t; }
    if (kind == 4u) { *alpha = k+.5*(1.-k); rgb[0] = k/(*alpha); rgb[2] = .5*(1.-k)/(*alpha); }
    if (kind == 5u) { *alpha = .5+.5*k; rgb[0] = .5*k/(*alpha); rgb[2] = .5/(*alpha); }
    if (kind == 6u) *alpha *= .5;
    if (kind == 7u) *alpha = .25*k+.5*.7154;
}
/* Local-source layer equations are independent of constructor tape lowering. */
static inline unsigned test_svg_layer_count(unsigned arrangement) { static const unsigned counts[] = {2u,3u,3u,3u,3u,2u,1u,2u}; return counts[arrangement]; }
static inline int test_svg_layer_source(unsigned arrangement,unsigned i) { static const int sources[][3] = {{0,1,-1},{0,1,2},{-1,1,2},{0,-1,2},{0,1,-1},{0,0,-1},{0,-1,-1},{-1,-1,-1}}; return sources[arrangement][i]; }
static inline unsigned test_svg_layer_mode(unsigned mode,unsigned i) { return mode < 3u ? mode : i%2u ? 2u : 1u; }
static inline unsigned test_svg_layer_op(unsigned op,unsigned i) { static const unsigned alternate[] = {1u,0u},extra[] = {3u,2u,1u,0u}; return op < 4u ? op : op == 4u ? alternate[i%2u] : extra[i%4u]; }
static inline tstr test_svg_mask_layers_document(unsigned op,unsigned mode,unsigned arrangement,unsigned syntax) {
    static const char *operators[] = {"add","subtract","intersect","exclude","subtract,add","exclude,intersect,subtract,add"},*modes[] = {"match-source","alpha","luminance","alpha,luminance"},*names[] = {"url(#a)","url(#b)","url(#c)"};
    tstr list = tstr_new(); if (!list) return NULL;
    for (unsigned i = 0; i < test_svg_layer_count(arrangement); ++i) {
        int source = test_svg_layer_source(arrangement,i); const char *name = source < 0 ? "none" : names[source];
        if (syntax == 1u) list = tstr_append_format(list,"{}{} {} {}",i ? "," : "",name,modes[test_svg_layer_mode(mode,i)],operators[test_svg_layer_op(op,i)]);
        else list = tstr_append_format(list,"{}{}",i ? "," : "",name);
        if (!list) return NULL;
    }
    tstr style = syntax == 1u ? tstr_format("mask:{}",list) : syntax == 3u ? tstr_format("mask-composite:{};mask:none;mask-image:{};mask-mode:{}",operators[op],list,modes[mode]) : tstr_format("mask-image:{};mask-mode:{};mask-composite:{}",list,modes[mode],operators[op]); tstr_free(list); if (!style) return NULL;
    tstr xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' style='{}'><rect " TEST_MASK_RECT " fill='red' {}/></g><defs>"
        "<mask id='a' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor' opacity='.5'/></mask>"
        "<mask id='b' maskContentUnits='objectBoundingBox' mask-type='alpha'><rect width='1' height='1' fill='red' opacity='.25'/></mask>"
        "<mask id='c' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='lime' opacity='.75'/></mask>"
        "</defs>" TEST_SVG_END,style,syntax == 2u ? "style='mask-image:inherit;mask-mode:inherit;mask-composite:inherit'" : ""); tstr_free(style); return xml;
}
static inline double test_svg_mask_layers_expected(unsigned op,unsigned mode,unsigned arrangement,const uint8_t ink[4]) {
    if (arrangement == 7u) return 1.;
    double result = 0.,luma = (.2125*ink[0]+.7154*ink[1]+.0721*ink[2])/255.;
    for (unsigned j = test_svg_layer_count(arrangement); j > 0u;) {
        unsigned i = --j,m = test_svg_layer_mode(mode,i); int source = test_svg_layer_source(arrangement,i); double s = source < 0 ? 0. : source == 0 ? .5 : source == 1 ? .25 : .75;
        if (m == 2u || (!m && source != 1)) s *= source == 0 ? luma : source == 1 ? .2125 : .7154;
        if (i+1u == test_svg_layer_count(arrangement)) result = s;
        else { unsigned operation = test_svg_layer_op(op,i); double d = result; result = operation == 0u ? s+d*(1.-s) : operation == 1u ? s*(1.-d) : operation == 2u ? s*d : s*(1.-d)+d*(1.-s); }
    }
    return result;
}
#endif
