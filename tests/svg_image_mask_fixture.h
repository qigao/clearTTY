#ifndef CLEARTTY_SVG_IMAGE_MASK_FIXTURE_H
#define CLEARTTY_SVG_IMAGE_MASK_FIXTURE_H
#include "svg_mask_fixture.h"
#include "raster_fixture.h"
/* Authored2x2 RGBA and independent cell areas/mean, never decoder output or
 * production layout/raster functions. Cases2/3 are equivalent offset spellings. */
static inline tstr test_svg_image_mask_document(unsigned kind,unsigned mode,unsigned format,bool percent,bool inherit) {
    static const char *sizes[] = {"128px 128px","64px 64px","64px 64px","64px 64px","64px 64px"};
    static const char *positions[] = {"0 0","0 0","center","right 32px bottom 32px","0 0"},*modes[] = {"match-source","alpha","luminance"};
    tstr source = format ? test_raster_jpeg(format-1u) : tstr_new_len(test_raster_png,sizeof(test_raster_png)); if (!source) return NULL;
    tstr uri = test_raster_uri(tstr_to_v(source),format != 0u,percent); tstr_free(source); if (!uri) return NULL;
    tstr layout = tstr_format("mask-size:{};mask-position:{};mask-repeat:{};mask-origin:fill-box;mask-clip:fill-box;mask-mode:{};image-rendering:{}",sizes[kind],positions[kind],kind == 1u || kind == 4u ? "repeat" : "no-repeat",modes[mode],kind == 4u ? "auto" : "optimizeSpeed");
    if (!layout) { tstr_free(uri); return NULL; }
    tstr result = inherit ? tstr_format(TEST_SVG_BEGIN "<g id='glyph2' style='{}'><rect " TEST_MASK_RECT " fill='red' style='mask-image:url(&quot;{}&quot;);mask-position:inherit;mask-size:inherit;mask-repeat:inherit;mask-origin:inherit;mask-clip:inherit;mask-mode:inherit'/></g>" TEST_SVG_END,layout,uri) : tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " fill='red' style='{};mask-image:url({})'/>" TEST_SVG_END,layout,uri);
    tstr_free(layout); tstr_free(uri); return result;
}
static inline tstr test_svg_image_mask_shorthand(unsigned kind,unsigned mode,unsigned order) {
    static const char *sizes[] = {"128px 128px","64px 64px","64px 64px","64px 64px","64px 64px"},*positions[] = {"0 0","0 0","center","right 32px bottom 32px","0 0"},*modes[] = {"match-source","alpha","luminance"};
    tstr uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,order == 2u); if (!uri) return NULL;
    const char *repeat = kind == 1u || kind == 4u ? "repeat" : "no-repeat"; tstr mask;
    if (!order) mask = tstr_format("url({}) {}/{} {} fill-box {}",uri,positions[kind],sizes[kind],repeat,modes[mode]);
    else if (order == 1u) mask = tstr_format("{} {} fill-box url(&quot;{}&quot;) {} / {}",modes[mode],repeat,uri,positions[kind],sizes[kind]);
    else mask = tstr_format("no-clip {} {} {}/{} url({}) fill-box",repeat,modes[mode],positions[kind],sizes[kind],uri);
    tstr_free(uri); if (!mask) return NULL;
    tstr result = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " fill='red' style='mask-size:0px;mask-repeat:space;mask-origin:view-box;mask-clip:view-box;mask-position:99%;mask:{};image-rendering:{}'/>" TEST_SVG_END,mask,kind == 4u ? "auto" : "optimizeSpeed"); tstr_free(mask); return result;
}
static inline double test_svg_image_mask_expected(unsigned kind,unsigned mode,unsigned format,unsigned x,unsigned y) {
    static const double alpha[] = {1.,128./255.,1.,0.},luma[] = {.2125,.7154*128./255.,.0721,0.};
    if (kind == 1u || kind == 4u) return format ? mode == 2u ? 128./255. : 1. : mode == 2u ? (.2125+.7154*128./255.+.0721)/4. : (2.+128./255.)/4.;
    double value = format ? mode == 2u ? 128./255. : 1. : mode == 2u ? luma[y*2u+x] : alpha[y*2u+x]; return value*(kind == 2u || kind == 3u ? .25 : 1.);
}
/* Equivalent authored geometry to the scalar fixture, expressed with typed
 * calculations/absolute units. Expected coverage stays the independent scalar
 * area oracle; production expression evaluation is never used by the oracle. */
static inline tstr test_svg_image_mask_math_document(unsigned kind,unsigned mode,unsigned syntax) {
    static const char *sizes[] = {"calc(50% + 64px) calc(1in + 2pc)","min(50%,80px) max(32px,50%)","clamp(32px,50%,96px) calc(2pc*2)","calc(1in - 24pt) calc(8pc/2)","clamp(none,50%,64px) clamp(64px,25%,none)"};
    static const char *positions[] = {"calc(10% - 10%) 0","max(0px,-25%) min(0px,25%)","calc(25%*2) clamp(0px,50%,100px)","right calc(1pc + 12pt) bottom min(50%,64px)","calc(0*100%) calc((1 - 1)*1in)"},*modes[] = {"match-source","alpha","luminance"};
    tstr uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,syntax == 2u); if (!uri) return NULL; const char *repeat = kind == 1u || kind == 4u ? "repeat" : "no-repeat";
    tstr style = syntax == 1u ? tstr_format("mask:{} {} {}/{} fill-box url({})",modes[mode],repeat,positions[kind],sizes[kind],uri) : tstr_format("mask-size:{};mask-position:{};mask-repeat:{};mask-origin:fill-box;mask-clip:fill-box;mask-mode:{}",sizes[kind],positions[kind],repeat,modes[mode]);
    if (!style) { tstr_free(uri); return NULL; } tstr result;
    if (syntax == 2u) result = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' style='{};image-rendering:{}'><rect " TEST_MASK_RECT " fill='red' style='mask-image:url(&quot;{}&quot;);mask-size:inherit;mask-position:inherit;mask-repeat:inherit;mask-origin:inherit;mask-clip:inherit;mask-mode:inherit'/></g>" TEST_SVG_END,style,kind == 4u ? "auto" : "optimizeSpeed",uri);
    else result = tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' " TEST_MASK_RECT " fill='red' style='mask-image:url({});{};image-rendering:{}'/>" TEST_SVG_END,uri,style,kind == 4u ? "auto" : "optimizeSpeed");
    tstr_free(uri); tstr_free(style); return result;
}
static inline tstr test_svg_image_mask_layers_document(unsigned operation,unsigned mode,unsigned arrangement,bool shorthand) {
    static const char *ops[] = {"add","subtract","intersect","exclude"},*modes[] = {"match-source","alpha","luminance","alpha,luminance,match-source"},*single_modes[] = {"match-source","alpha","luminance"};
    static const int entries[][3] = {{0,1,-1},{1,0,-1},{-1,0,1},{0,-1,1}}; unsigned count = arrangement < 2u ? 2u : 3u;
    tstr uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); if (!uri) return NULL; tstr list = tstr_new(); if (!list) { tstr_free(uri); return NULL; }
    for (unsigned i = 0; i < count; ++i) {
        int entry = entries[arrangement][i]; tstr source = entry == 0 ? tstr_format("url({})",uri) : tstr_dup(entry == 1 ? "url(#m)" : "none"); if (!source) { tstr_free(uri); tstr_free(list); return NULL; }
        if (shorthand) list = tstr_append_format(list,"{}{} 0/128px 128px no-repeat fill-box {} {}",i ? "," : "",source,ops[operation],single_modes[mode == 3u ? (i+1u)%3u : mode]);
        else list = tstr_append_format(list,"{}{}",i ? "," : "",source); tstr_free(source); if (!list) { tstr_free(uri); return NULL; }
    }
    tstr style = shorthand ? tstr_format("mask:{}",list) : tstr_format("mask-image:{};mask-mode:{};mask-composite:{};mask-size:128px 128px;mask-position:0,center,right;mask-repeat:no-repeat;mask-origin:fill-box;mask-clip:fill-box",list,modes[mode],ops[operation]); tstr_free(list); tstr_free(uri); if (!style) return NULL;
    /* Position cycling must keep the image at0; the other values belong only
     * to local/none sources, where the protocol ignores image layout. */
    if (!shorthand && arrangement != 0u) { style = tstr_cat(style,";mask-position:0"); if (!style) return NULL; }
    tstr result = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' style='{};image-rendering:optimizeSpeed'><rect " TEST_MASK_RECT " fill='red'/></g><mask id='m' maskContentUnits='objectBoundingBox'><rect width='1' height='1' fill='currentColor' opacity='.5'/></mask>" TEST_SVG_END,style); tstr_free(style); return result;
}
static inline double test_svg_image_mask_layers_expected(unsigned operation,unsigned mode,unsigned arrangement,const uint8_t ink[4],unsigned x,unsigned y) {
    static const int entries[][3] = {{0,1,-1},{1,0,-1},{-1,0,1},{0,-1,1}}; unsigned count = arrangement < 2u ? 2u : 3u; double result = 0.;
    for (unsigned j = count; j > 0u;) { unsigned i = --j,m = mode == 3u ? (i+1u)%3u : mode; int entry = entries[arrangement][i]; double source = entry < 0 ? 0. : entry == 0 ? test_svg_image_mask_expected(0u,m,0u,x,y) : m == 1u ? .5 : .5*(.2125*ink[0]+.7154*ink[1]+.0721*ink[2])/255.;
        result = i == count-1u ? source : operation == 0u ? source+result*(1.-source) : operation == 1u ? source*(1.-result) : operation == 2u ? source*result : source*(1.-result)+result*(1.-source);
    }
    return result;
}
#endif
