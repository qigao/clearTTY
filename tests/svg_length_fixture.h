#ifndef CLEARTTY_SVG_LENGTH_FIXTURE_H
#define CLEARTTY_SVG_LENGTH_FIXTURE_H
#include "svg_font_fixture.h"
#include "raster_fixture.h"

enum { TEST_SVG_LENGTH_CASES = 14u };
/* Each expression glyph is paired with independently authored numeric geometry.
 * Neither the reference nor the pixel comparison evaluates the source formula. */
static inline tstr test_svg_length_document(unsigned kind) {
    static const char *content[][2] = {
        {"<rect x='calc(1in - 32px)' y='calc(-8in)' width='hypot(76.8px,102.4px)' height='clamp(1in,8pc,2in)' rx='min(1pc,32px)' ry='calc(8px*2)'/>",
         "<rect x='64' y='-768' width='128' height='128' rx='16' ry='16'/>"},
        {"<circle cx='calc(8pc)' cy='calc(-44pc)' r='calc(sqrt(4096)*1px)'/>",
         "<circle cx='128' cy='-704' r='64'/>"},
        {"<ellipse cx='calc(pow(2,7)*1px)' cy='calc(-22*32px)' rx='4pc' ry='calc(1in/3)'/>",
         "<ellipse cx='128' cy='-704' rx='64' ry='32'/>"},
        {"<line x1='mod(-32px,96px)' y1='calc(-44pc)' x2='calc(2in)' y2='calc(-44pc)' stroke='currentColor' stroke-width='calc(cos(0)*64px)'/>",
         "<line x1='64' y1='-704' x2='192' y2='-704' stroke='currentColor' stroke-width='64'/>"},
        {"<svg x='calc(4pc)' y='calc(-8in)' width='calc(log(65536,2)*8px)' height='calc(exp(0)*128px)' viewBox='0 0 128 128'><rect width='128' height='128'/></svg>",
         "<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg>"},
        {"<use href='#ls' x='calc(4pc)' y='calc(-48pc)' width='abs(-8pc)' height='round(nearest,127px,64px)'/><defs><symbol id='ls' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol></defs>",
         "<use href='#lr' x='64' y='-768' width='128' height='128'/><defs><symbol id='lr' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol></defs>"},
        {"<use href='#us' x='calc(1in - 32px)' y='calc(-8in)'/><defs><rect id='us' width='calc(8pc)' height='calc(8pc)'/></defs>",
         "<use href='#ur' x='64' y='-768'/><defs><rect id='ur' width='128' height='128'/></defs>"},
        {"<rect x='64' y='-768' width='128' height='128' fill='url(#gs)'/><defs><linearGradient id='gs' gradientUnits='userSpaceOnUse' x1='calc(4pc)' y1='calc(-8in)' x2='calc(2in)' y2='calc(-48pc)'><stop stop-color='transparent'/><stop offset='1' stop-color='currentColor'/></linearGradient></defs>",
         "<rect x='64' y='-768' width='128' height='128' fill='url(#gr)'/><defs><linearGradient id='gr' gradientUnits='userSpaceOnUse' x1='64' y1='-768' x2='192' y2='-768'><stop stop-color='transparent'/><stop offset='1' stop-color='currentColor'/></linearGradient></defs>"},
        {"<rect x='64' y='-768' width='128' height='128' fill='url(#rs)'/><defs><radialGradient id='rs' gradientUnits='userSpaceOnUse' cx='calc(8pc)' cy='calc(-44pc)' r='calc(sin(90deg)*64px)' fx='calc(6pc)' fy='calc(-44pc)' fr='calc(log(1)*1px)'><stop stop-color='transparent'/><stop offset='1' stop-color='currentColor'/></radialGradient></defs>",
         "<rect x='64' y='-768' width='128' height='128' fill='url(#rr)'/><defs><radialGradient id='rr' gradientUnits='userSpaceOnUse' cx='128' cy='-704' r='64' fx='96' fy='-704' fr='0'><stop stop-color='transparent'/><stop offset='1' stop-color='currentColor'/></radialGradient></defs>"},
        {"<path d='M96 -736H97' fill='none' marker-start='url(#ms)'/><defs><marker id='ms' markerUnits='userSpaceOnUse' markerWidth='calc(8pc)' markerHeight='calc(8pc)' refX='calc(2pc)' refY='calc(2pc)' fill='currentColor'><rect width='128' height='128'/></marker></defs>",
         "<path d='M96 -736H97' fill='none' marker-start='url(#mr)'/><defs><marker id='mr' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='128' refX='32' refY='32' fill='currentColor'><rect width='128' height='128'/></marker></defs>"},
        {"<rect x='64' y='-768' width='128' height='128' mask='url(#ks)'/><defs><mask id='ks' maskUnits='userSpaceOnUse' x='calc(4pc)' y='calc(-8in)' width='calc(8pc)' height='calc(8pc)'><rect x='64' y='-768' width='128' height='128' fill='white' opacity='.5'/></mask></defs>",
         "<rect x='64' y='-768' width='128' height='128' mask='url(#kr)'/><defs><mask id='kr' maskUnits='userSpaceOnUse' x='64' y='-768' width='128' height='128'><rect x='64' y='-768' width='128' height='128' fill='white' opacity='.5'/></mask></defs>"},
        {"<rect x='64' y='-768' width='128' height='128' clip-path='url(#cs)'/><defs><clipPath id='cs'><rect x='calc(4pc)' y='calc(-8in)' width='calc(rem(160px,96px))' height='calc(8pc)'/></clipPath></defs>",
         "<rect x='64' y='-768' width='128' height='128' clip-path='url(#cr)'/><defs><clipPath id='cr'><rect x='64' y='-768' width='64' height='128'/></clipPath></defs>"},
        {"<g stroke-width='calc(4pc)' stroke-dasharray='max(2pc,4pc),6.25%' stroke-dashoffset='calc(-4pc)'><path d='M64 -736H320' fill='none' stroke='currentColor' stroke-width='0' style='stroke-width:inherit;stroke-dasharray:inherit;stroke-dashoffset:inherit' pathLength='512'/></g>",
         "<path d='M64 -736H320' fill='none' stroke='currentColor' stroke-width='64' stroke-dasharray='64,6.25%' stroke-dashoffset='-64' pathLength='512'/>"},
        {NULL,NULL}
    };
    if (kind == 13u) {
        tstr uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); if (!uri) return NULL;
        tstr result = tstr_format(TEST_SVG_BEGIN "<g id='glyph2'><image x='calc(4pc)' y='calc(-8in)' width='calc(8pc)' height='calc(8pc)' href='{}'/></g><g id='glyph3'><image x='64' y='-768' width='128' height='128' href='{}'/></g>" TEST_SVG_END,uri,uri); tstr_free(uri); return result;
    }
    return tstr_format("<svg xmlns='http://www.w3.org/2000/svg' width='calc(64pc)' height='calc(pow(2,10)*1px)'><g id='glyph2' fill='currentColor'>{}</g><g id='glyph3' fill='currentColor'>{}</g></svg>",content[kind][0],content[kind][1]);
}
enum { TEST_SVG_USED_STROKE_CASES = 19u };
static inline tstr test_svg_used_stroke_document(unsigned kind) {
    static const char *widths[] = {"calc(6.25% + 32px)","min(12.5%,64px)","max(6.25%,32px)","clamp(32px,6.25%,96px)","hypot(3.75%,5%)","round(nearest,6.25% + 16px,32px)","calc(sin(atan2(3.75%,5%))*hypot(3.75%,5%))","calc(sign(25%)*64)","mod(6.25% + 32px,64px)"};
    static const unsigned reference[] = {96,64,64,64,64,96,0,64,32};
    tstr actual = NULL,expected = NULL;
    if (kind < 9u) {
        actual = tstr_format("<path d='M64 -704H192' stroke-width='{}'/>",widths[kind]);
        expected = kind == 6u ? tstr_dup("<path d='M64 -704H192' stroke-width='38.4'/>") : tstr_format("<path d='M64 -704H192' stroke-width='{}'/>",reference[kind]);
    } else if (kind == 9u) {
        actual = tstr_dup("<g stroke-width='calc(12.5% + 16px)'><svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><path d='M0 64H128' stroke-width='0' style='stroke-width:inherit'/></svg></g>");
        expected = tstr_dup("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><path d='M0 64H128' stroke-width='32'/></svg>");
    } else if (kind == 10u) {
        actual = tstr_dup("<use href='#ws' x='64' y='-768' width='128' height='128' stroke-width='calc(12.5% + 16px)'/><defs><symbol id='ws' viewBox='0 0 128 128'><path d='M0 64H128'/></symbol></defs>");
        expected = tstr_dup("<use href='#wr' x='64' y='-768' width='128' height='128' stroke-width='32'/><defs><symbol id='wr' viewBox='0 0 128 128'><path d='M0 64H128'/></symbol></defs>");
    } else if (kind == 11u) {
        actual = tstr_dup("<path d='M64 -768H65' stroke='none' stroke-width='calc(6.25% + 32px)' marker-start='url(#ws)'/><defs><marker id='ws' markerWidth='1' markerHeight='1' fill='currentColor' stroke='none'><rect width='1' height='1'/></marker></defs>");
        expected = tstr_dup("<path d='M64 -768H65' stroke='none' stroke-width='96' marker-start='url(#wr)'/><defs><marker id='wr' markerWidth='1' markerHeight='1' fill='currentColor' stroke='none'><rect width='1' height='1'/></marker></defs>");
    } else if (kind == 12u) {
        const char *mask = "mask-image:linear-gradient(90deg,transparent,currentColor);mask-mode:alpha;mask-origin:stroke-box;mask-clip:stroke-box";
        actual = tstr_format("<path d='M64 -704H192' stroke-width='calc(6.25% + 32px)' style='{}'/>",mask);
        expected = tstr_format("<path d='M64 -704H192' stroke-width='96' style='{}'/>",mask);
    } else if (kind == 13u) {
        actual = tstr_dup("<g transform='scale(2)' stroke-width='calc(3.125% + 16px)'><path d='M32 -352H96' vector-effect='non-scaling-stroke'/></g>");
        expected = tstr_dup("<g transform='scale(2)'><path d='M32 -352H96' vector-effect='non-scaling-stroke' stroke-width='48'/></g>");
    } else if (kind == 14u) {
        actual = tstr_dup("<g stroke-width='calc(64px/sign(50% - 512px))'><path d='M64 -704H192' style='stroke-width:64'/></g>");
        expected = tstr_dup("<path d='M64 -704H192' stroke-width='64'/>");
    } else if (kind < 18u) {
        const char *aspect = kind == 17u ? "xMinYMin slice" : "xMinYMin meet";
        actual = tstr_format("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' preserveAspectRatio='{}'><path d='M0 32H448' stroke-width='{}' {}/></svg>",aspect,kind == 16u ? "32" : kind == 15u ? "20%" : "calc(10% + 32px)",kind == 16u ? "stroke-dasharray='20% 20%' stroke-dashoffset='10%'" : "");
        expected = tstr_format("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' preserveAspectRatio='{}'><path d='M0 32H448' stroke-width='{}' {}/></svg>",aspect,kind == 16u ? "32" : "64",kind == 16u ? "stroke-dasharray='64 64' stroke-dashoffset='32'" : "");
    } else {
        actual = tstr_dup("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><use href='#sharedw'/></svg><svg x='256' y='-768' width='128' height='128' viewBox='0 0 256 256'><use href='#sharedw'/></svg><defs><path id='sharedw' d='M0 64H128' stroke-width='calc(12.5% + 16px)'/></defs>");
        expected = tstr_dup("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><path d='M0 64H128' stroke-width='32'/></svg><svg x='256' y='-768' width='128' height='128' viewBox='0 0 256 256'><path d='M0 64H128' stroke-width='48'/></svg>");
    }
    tstr result = actual && expected ? tstr_format(TEST_SVG_BEGIN "<g id='glyph2' fill='none' stroke='currentColor'>{}</g><g id='glyph3' fill='none' stroke='currentColor'>{}</g>" TEST_SVG_END,actual,expected) : NULL;
    tstr_free(actual); tstr_free(expected); return result;
}
enum { TEST_SVG_FRAME_MATH_CASES = 20u };
static inline tstr test_svg_frame_math_document(unsigned kind) {
    tstr actual = NULL,expected = NULL;
    if (kind == 0u) {
        actual = tstr_dup("<svg x='calc(6.25%)' y='calc(-75%)' width='hypot(7.5%,10%)' height='clamp(64px,12.5%,192px)' viewBox='0 0 128 128'><rect width='128' height='128'/></svg>");
        expected = tstr_dup("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg>");
    } else if (kind == 1u) {
        actual = tstr_dup("<use href='#fa' x='calc(6.25%)' y='calc(-75%)' width='calc(64px/sign(50% - 512px))'/><defs><rect id='fa' width='128' height='128'/></defs>");
        expected = tstr_dup("<use href='#fr' x='64' y='-768'/><defs><rect id='fr' width='128' height='128'/></defs>");
    } else if (kind == 2u || kind == 15u) {
        actual = tstr_format("<use href='#fa' x='calc(6.25%)' y='calc(-75%)' width='calc(6.25% + 64px)' height='calc(12.5%)'/><defs><symbol id='fa' width='{}' height='calc(25%)' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol></defs>",kind == 15u ? "calc(64px/sign(50% - 512px))" : "calc(25%)");
        expected = tstr_dup("<use href='#fr' x='64' y='-768' width='128' height='128'/><defs><symbol id='fr' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol></defs>");
    } else if (kind == 3u) {
        actual = tstr_dup("<use href='#fa' x='calc(3.125%)' y='calc(-37.5%)'/><defs><symbol id='fa' x='calc(3.125%)' y='calc(-37.5%)' width='calc(12.5%)' height='calc(12.5%)' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol></defs>");
        expected = tstr_dup("<rect x='64' y='-768' width='128' height='128'/>");
    } else if (kind == 4u) {
        actual = tstr_dup("<use href='#fa' x='calc(3.125%)' y='calc(-37.5%)' width='calc(12.5%)'/><defs><svg id='fa' x='calc(3.125%)' y='calc(-37.5%)' width='calc(25%)' height='calc(12.5%)' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></defs>");
        expected = tstr_dup("<use href='#fr' x='32' y='-384' width='128'/><defs><svg id='fr' x='32' y='-384' width='256' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></defs>");
    } else if (kind < 8u || kind >= 18u) {
        const char *aspect = kind == 6u || kind == 19u ? "xMinYMin slice" : kind == 7u ? "none" : "xMinYMin meet";
        actual = tstr_format("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' preserveAspectRatio='{}' overflow='visible'><svg x='{}' y='{}' width='{}' height='{}' viewBox='0 0 112 32'><rect width='112' height='32'/></svg></svg>",aspect,kind >= 18u ? "25%" : "calc(25%)",kind >= 18u ? "25%" : "calc(25%)",kind >= 18u ? "25%" : "calc(25%)",kind >= 18u ? "50%" : "calc(50%)");
        expected = tstr_format("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' preserveAspectRatio='{}' overflow='visible'><svg x='112' y='16' width='112' height='32' viewBox='0 0 112 32'><rect width='112' height='32'/></svg></svg>",aspect);
    } else if (kind == 8u) {
        tstr uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); if (!uri) return NULL;
        actual = tstr_format("<image x='calc(6.25%)' y='calc(-75%)' width='calc(6.25% + 64px)' height='calc(12.5%)' href='{}'/>",uri);
        expected = tstr_format("<image x='64' y='-768' width='128' height='128' href='{}'/>",uri); tstr_free(uri);
    } else if (kind < 13u) {
        bool object = ((kind-9u)&1u) != 0u,content = ((kind-9u)&2u) != 0u;
        const char *units = object ? "objectBoundingBox" : "userSpaceOnUse",*content_units = content ? "objectBoundingBox" : "userSpaceOnUse",*rect = content ? "width='1' height='1'" : "x='64' y='-768' width='128' height='128'";
        actual = tstr_format("<rect x='64' y='-768' width='128' height='128' mask='url(#fa)'/><defs><mask id='fa' maskUnits='{}' maskContentUnits='{}' x='{}' y='{}' width='{}' height='{}'><rect {} fill='white'/></mask></defs>",units,content_units,object ? "calc(25% - .25px)" : "calc(6.25%)",object ? "calc(0%)" : "calc(-75%)",object ? "calc(25% + .25px)" : "calc(6.25%)",object ? "calc(25% + .75px)" : "calc(12.5%)",rect);
        expected = tstr_format("<rect x='64' y='-768' width='128' height='128' mask='url(#fr)'/><defs><mask id='fr' maskUnits='{}' maskContentUnits='{}' x='{}' y='{}' width='{}' height='{}'><rect {} fill='white'/></mask></defs>",units,content_units,object ? "0" : "64",object ? "0" : "-768",object ? ".5" : "64",object ? "1" : "128",rect);
    } else if (kind == 13u) {
        actual = tstr_dup("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' overflow='visible'><rect width='448' height='448' mask='url(#fa)'/><defs><mask id='fa' maskUnits='userSpaceOnUse' x='calc(0%)' y='calc(100% - 64px)' width='calc(100%)' height='calc(100% + 384px)'><rect width='448' height='448' fill='white'/></mask></defs></svg>");
        expected = tstr_dup("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' overflow='visible'><rect width='448' height='448' mask='url(#fr)'/><defs><mask id='fr' maskUnits='userSpaceOnUse' x='0' y='0' width='448' height='448'><rect width='448' height='448' fill='white'/></mask></defs></svg>");
    } else if (kind == 14u) {
        actual = tstr_dup("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><use href='#fa'/></svg><svg x='256' y='-768' width='128' height='128' viewBox='0 0 256 256'><use href='#fa'/></svg><defs><svg id='fa' x='calc(25%)' y='calc(25%)' width='calc(50%)' height='calc(50%)' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></defs>");
        expected = tstr_dup("<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><svg x='32' y='32' width='64' height='64' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></svg><svg x='256' y='-768' width='128' height='128' viewBox='0 0 256 256'><svg x='64' y='64' width='128' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></svg>");
    } else if (kind == 16u) {
        actual = tstr_dup("<use href='#fa' x='calc(6.25% - 128px)' y='calc(-12.5%)'/><defs><rect id='fa' x='128' y='-640' width='128' height='128'/></defs>");
        expected = tstr_dup("<use href='#fr' x='-64' y='-128'/><defs><rect id='fr' x='128' y='-640' width='128' height='128'/></defs>");
    } else {
        actual = tstr_dup("<rect x='64' y='-768' width='128' height='128' clip-path='url(#ca)'/><defs><clipPath id='ca'><use href='#fa' x='calc(6.25%)' y='calc(-75%)'/></clipPath><rect id='fa' width='64' height='128'/></defs>");
        expected = tstr_dup("<rect x='64' y='-768' width='128' height='128' clip-path='url(#cr)'/><defs><clipPath id='cr'><use href='#fr' x='64' y='-768'/></clipPath><rect id='fr' width='64' height='128'/></defs>");
    }
    tstr result = actual && expected ? tstr_format(TEST_SVG_BEGIN "<g id='glyph2' fill='currentColor'>{}</g><g id='glyph3' fill='currentColor'>{}</g>" TEST_SVG_END,actual,expected) : NULL;
    tstr_free(actual); tstr_free(expected); return result;
}
static inline tstr test_svg_frame_width_document(unsigned kind,const char *width) {
    if (kind == 0u) return tstr_format(TEST_SVG_BEGIN "<svg id='glyph2' x='64' y='-768' width='{}' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg>" TEST_SVG_END,width);
    if (kind == 1u) return tstr_format(TEST_SVG_BEGIN "<use id='glyph2' href='#f' x='64' y='-768' width='{}' height='128'/><defs><svg id='f' width='128' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></defs>" TEST_SVG_END,width);
    if (kind == 2u) return tstr_format(TEST_SVG_BEGIN "<use id='glyph2' href='#f' x='64' y='-768'/><defs><symbol id='f' width='{}' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol></defs>" TEST_SVG_END,width);
    if (kind == 3u) {
        tstr uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); if (!uri) return NULL;
        tstr result = tstr_format(TEST_SVG_BEGIN "<image id='glyph2' x='64' y='-768' width='{}' height='128' href='{}'/>" TEST_SVG_END,width,uri); tstr_free(uri); return result;
    }
    return tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' mask='url(#f)'/><defs><mask id='f' maskUnits='{}' maskContentUnits='objectBoundingBox' x='{}' y='{}' width='{}' height='{}'><rect width='1' height='1' fill='white'/></mask></defs>" TEST_SVG_END,kind == 5u ? "objectBoundingBox" : "userSpaceOnUse",kind == 5u ? "0" : "64",kind == 5u ? "0" : "-768",width,kind == 5u ? "1" : "128");
}
enum { TEST_SVG_CSS_GEOMETRY_CASES = 44u,TEST_SVG_CSS_GEOMETRY_ROOT_FIRST = 38u };
static inline tstr test_svg_css_geometry_document(unsigned kind) {
    static const char *body[][2] = {
        {"<rect x='0' y='0' width='16' height='16' style='x:6.25%;y:calc(-75%);width:calc(12.5%);height:128px;rx:16px;ry:32px'/>","<rect x='64' y='-768' width='128' height='128' rx='16' ry='32'/>"},
        {"<circle style='cx:calc(12.5%);cy:-68.75%;r:6.25%'/>","<circle cx='128' cy='-704' r='64'/>"},
        {"<ellipse style='cx:128px;cy:-704px;rx:calc(6.25%);ry:32px'/>","<ellipse cx='128' cy='-704' rx='64' ry='32'/>"},
        {"<rect x='64' y='-768' height='128' style='width:64px!important;width:128px;width:96px !IMPORTANT;width:192px'/>","<rect x='64' y='-768' width='96' height='128'/>"},
        {"<rect style='width:128px;height:128px;x:64px;y:-768px' width='16' height='16' x='1' y='1'/>","<rect x='64' y='-768' width='128' height='128'/>"},
        {"<g style='x:64px;y:-768px;width:128px;height:128px'><rect style='x:inherit;y:inherit;width:inherit;height:inherit'/></g>","<g><rect x='64' y='-768' width='128' height='128'/></g>"},
        {"<g style='x:256px;y:256px;width:256px;height:256px'><rect x='64' y='-768' width='128' height='128'/></g>","<g><rect x='64' y='-768' width='128' height='128'/></g>"},
        {"<rect x='64' y='-768' width='128' height='128' style='width:initial;height:unset'/><rect x='64' y='-768' width='128' height='128'/>","<rect x='64' y='-768' width='0' height='0'/><rect x='64' y='-768' width='128' height='128'/>"},
        {"<rect x='64' y='-768' width='128' height='128' rx='0' ry='32' style='rx:initial'/>","<rect x='64' y='-768' width='128' height='128' rx='32' ry='32'/>"},
        {"<rect x='64' y='-768' width='128' height='128' rx='auto' ry='32'/>","<rect x='64' y='-768' width='128' height='128' rx='32' ry='32'/>"},
        {"<ellipse cx='128' cy='-704' rx='auto' ry='32'/>","<ellipse cx='128' cy='-704' rx='32' ry='32'/>"},
        {"<ellipse cx='128' cy='-704' rx='64' ry='0' style='ry:auto'/>","<ellipse cx='128' cy='-704' rx='64' ry='64'/>"},
        {"<ellipse cx='128' cy='-704' rx='64' ry='32' style='rx:auto;ry:auto'/><rect x='64' y='-768' width='128' height='128'/>","<ellipse cx='128' cy='-704' rx='0' ry='0'/><rect x='64' y='-768' width='128' height='128'/>"},
        {"<circle cx='128' cy='-704' r='64' style='r:initial'/><rect x='64' y='-768' width='128' height='128'/>","<circle cx='128' cy='-704' r='0'/><rect x='64' y='-768' width='128' height='128'/>"},
        {"<g style='r:calc(6.25%)'><circle cx='128' cy='-704' style='r:inherit'/></g>","<g><circle cx='128' cy='-704' r='64'/></g>"},
        {"<use href='#p' style='width:64px'/><use href='#p' y='64' style='width:128px'/><defs><rect id='p' x='64' y='-768' height='64' style='width:inherit'/></defs>","<use href='#q'/><use href='#s' y='64'/><defs><rect id='q' x='64' y='-768' width='64' height='64'/><rect id='s' x='64' y='-768' width='128' height='64'/></defs>"},
        {"<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><g style='width:50%'><rect height='128' style='width:inherit'/></g></svg>","<rect x='64' y='-768' width='64' height='128'/>"},
        {"<rect style='x:64px;y:-768px;width:128px;height:128px' clip-path='url(#p)'/><clipPath id='p' clipPathUnits='objectBoundingBox'><rect style='x:25%;width:50%;height:100%'/></clipPath>","<rect x='64' y='-768' width='128' height='128' clip-path='url(#q)'/><clipPath id='q' clipPathUnits='objectBoundingBox'><rect x='.25' width='.5' height='1'/></clipPath>"},
        {"<rect style='x:64px;y:-768px;width:128px;height:128px' clip-path='url(#p)'/><clipPath id='p' clipPathUnits='objectBoundingBox'><rect style='width:25%;height:100%'/><rect style='x:75%;width:25%;height:100%'/></clipPath>","<rect x='64' y='-768' width='128' height='128' clip-path='url(#q)'/><clipPath id='q' clipPathUnits='objectBoundingBox'><rect width='.25' height='1'/><rect x='.75' width='.25' height='1'/></clipPath>"},
        {"<rect x='64' y='-768' width='128' height='128' mask='url(#p)'/><mask id='p' maskContentUnits='objectBoundingBox'><rect style='width:50%;height:100%' fill='white'/></mask>","<rect x='64' y='-768' width='128' height='128' mask='url(#q)'/><mask id='q' maskContentUnits='objectBoundingBox'><rect width='.5' height='1' fill='white'/></mask>"},
        {"<ellipse style='cx:128px;cy:-704px;rx:64px;ry:32px' fill='url(#p)'/><linearGradient id='p'><stop stop-color='currentColor'/><stop offset='1' stop-color='blue'/></linearGradient>","<ellipse cx='128' cy='-704' rx='64' ry='32' fill='url(#q)'/><linearGradient id='q'><stop stop-color='currentColor'/><stop offset='1' stop-color='blue'/></linearGradient>"},
        {"<rect style='x:64px;y:-736px;width:128px;height:128px' fill='none' stroke='currentColor' stroke-width='16' vector-effect='non-scaling-stroke' stroke-dasharray='64 32'/>","<rect x='64' y='-736' width='128' height='128' fill='none' stroke='currentColor' stroke-width='16' vector-effect='non-scaling-stroke' stroke-dasharray='64 32'/>"},
        {"<rect style='x:64px;y:-736px;width:128px;height:64px' fill='none' marker-start='url(#p)'/><marker id='p' markerUnits='userSpaceOnUse' markerWidth='32' markerHeight='32'><rect style='width:100%;height:100%' fill='currentColor'/></marker>","<rect x='64' y='-736' width='128' height='64' fill='none' marker-start='url(#q)'/><marker id='q' markerUnits='userSpaceOnUse' markerWidth='32' markerHeight='32'><rect width='32' height='32' fill='currentColor'/></marker>"},
        {"<path d='M64 -768H192V-640H64Z' style='x:10000000px;width:10000000px'/>","<path d='M64 -768H192V-640H64Z'/>"},
        {"<rect style='X:64PX;Y:-768px;Width:128px;HEIGHT:128px'/>","<rect x='64' y='-768' width='128' height='128'/>"},
        {"<rect x='64' y='-768' width='auto' height='128'/><rect x='64' y='-768' width='128' height='128'/>","<rect x='64' y='-768' width='0' height='128'/><rect x='64' y='-768' width='128' height='128'/>"},
        {"<svg style='x:64px;y:-768px;width:128px;height:128px' viewBox='0 0 64 64'><rect style='width:50%;height:100%'/></svg>","<svg x='64' y='-768' width='128' height='128' viewBox='0 0 64 64'><rect width='32' height='64'/></svg>"},
        {"<use href='#p' style='x:64px;y:-768px;width:128px;height:128px'/><symbol id='p' viewBox='0 0 128 128' style='width:256px;height:256px'><rect width='128' height='128'/></symbol>","<use href='#q' x='64' y='-768' width='128' height='128'/><symbol id='q' width='256' height='256' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol>"},
        {"<use href='#p' style='x:64px;y:-768px;width:auto;height:auto'/><symbol id='p' viewBox='0 0 128 128' style='width:128px;height:128px'><rect width='128' height='128'/></symbol>","<use href='#q' x='64' y='-768' width='auto' height='auto'/><symbol id='q' width='128' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></symbol>"},
        {"<svg x='64' y='-768' width='128' height='128'><use href='#p' width='auto' height='auto'/></svg><symbol id='p' viewBox='0 0 128 128' style='width:auto;height:auto'><rect width='128' height='128'/></symbol>","<rect x='64' y='-768' width='128' height='128'/>"},
        {"<svg x='64' y='-768' width='128' height='128'><svg width='auto' height='auto' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></svg>","<rect x='64' y='-768' width='128' height='128'/>"},
        {"<rect x='64' y='-768' width='128' height='128' rx='16' ry='0' style='ry:unset'/>","<rect x='64' y='-768' width='128' height='128' rx='16' ry='16'/>"}
    };
    if (kind < 32u) return tstr_format(TEST_SVG_BEGIN "<g id='glyph2'>{}</g><g id='glyph3'>{}</g>" TEST_SVG_END,body[kind][0],body[kind][1]);
    tstr uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); if (!uri) return NULL;
    static const char *images[] = {
        "x='64' y='-768' width='auto' height='128'", "x='64' y='-768' width='128' height='auto'",
        "x='1' y='-12' transform='scale(64)' style='width:auto;height:auto'",
        "x='0' y='0' width='64' height='64' style='x:64px;y:-768px;width:128px;height:auto'",
        "style='x:inherit;y:inherit;width:inherit;height:inherit'",
        "x='64' y='-768' style='width:calc(6.25% + 64px);height:auto'"
    };
    const char *prefix = kind == 36u ? "<g id='glyph2' style='x:64px;y:-768px;width:128px;height:auto'>" : "<g id='glyph2'>";
    tstr result = tstr_format(TEST_SVG_BEGIN "{}<image {} href='{}'/></g><g id='glyph3'><image x='64' y='-768' width='128' height='128' href='{}'/></g>" TEST_SVG_END,prefix,images[kind-32u],uri,uri); tstr_free(uri); return result;
}
static inline hb_blob_t *test_svg_css_geometry_root_font(unsigned kind,bool gzip) {
    static const char *roots[] = {"style='width:50%;height:50%'", "width='1024' height='1024' style='width:512px;height:512px'", "style='width:calc(50% + 0px);height:calc(50%*1deg/1deg)'", "width='512' height='512' style='width:initial;height:unset'", "width='calc(50% + 0px)' height='50%'", "width='512' height='512' style='width:inherit;height:inherit'"};
    bool inherited = kind == 40u || kind == 42u,full = kind >= 41u && kind != 42u;
    const char *actual = inherited ? "x='64' y='-768' height='128' style='width:inherit'" : full ? "style='x:6.25%;y:-75%;width:12.5%;height:12.5%'" : "style='x:12.5%;y:-150%;width:25%;height:25%'";
    tstr a = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' {}><rect id='glyph2' {}/></svg>",roots[kind-TEST_SVG_CSS_GEOMETRY_ROOT_FIRST],actual);
    tstr b = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' width='{}' height='{}'><rect id='glyph3' x='64' y='-768' width='{}' height='128'/></svg>",full ? "1024" : "512",full ? "1024" : "512",inherited ? "256" : "128");
    hb_blob_t *result = a && b ? test_svg_pair_font(tstr_to_v(a),tstr_to_v(b),gzip) : NULL; tstr_free(a); tstr_free(b); return result;
}
enum { TEST_SVG_GEOMETRY_MATH_CASES = 25u };
static inline tstr test_svg_geometry_math_document(unsigned kind) {
    static const char *body[][2] = {
        {"<rect x='6.25%' y='-75%' width='12.5%' height='12.5%' rx='1.5625%' ry='3.125%'/>","<rect x='64' y='-768' width='128' height='128' rx='16' ry='32'/>"},
        {"<rect x='calc(3.125% + 32px)' y='calc(-75%)' width='min(12.5%,192px)' height='max(6.25%,128px)' rx='clamp(8px,1.5625%,32px)'/>","<rect x='64' y='-768' width='128' height='128' rx='16'/>"},
        {"<circle cx='calc(12.5%)' cy='calc(-68.75%)' r='hypot(3.75%,5%)'/>","<circle cx='128' cy='-704' r='64'/>"},
        {"<ellipse cx='12.5%' cy='-68.75%' rx='calc(3.125% + 32px)' ry='calc(3.125%)'/>","<ellipse cx='128' cy='-704' rx='64' ry='32'/>"},
        {"<line x1='calc(6.25%)' y1='-68.75%' x2='calc(25%*1deg/1deg)' y2='calc(-68.75%)' stroke='currentColor' stroke-width='32'/>","<line x1='64' y1='-704' x2='256' y2='-704' stroke='currentColor' stroke-width='32'/>"},
        {"<svg x='64' y='-768' width='256' height='128' viewBox='0 0 256 128'><rect width='50%' height='50%' rx='6.25%'/></svg>","<svg x='64' y='-768' width='256' height='128' viewBox='0 0 256 128'><rect width='128' height='64' rx='16' ry='16'/></svg>"},
        {"<svg x='64' y='-768' width='256' height='128' viewBox='0 0 256 128'><rect width='50%' height='50%' ry='12.5%'/></svg>","<svg x='64' y='-768' width='256' height='128' viewBox='0 0 256 128'><rect width='128' height='64' rx='16' ry='16'/></svg>"},
        {"<rect x='6.25%' y='-75%' width='12.5%' height='12.5%' rx='200%' ry='200%'/>","<rect x='64' y='-768' width='128' height='128' rx='64' ry='64'/>"},
        {"<svg x='64' y='-768' width='448' height='64' overflow='visible'><circle cx='calc(12.5% + 8px)' cy='100%' r='20%'/></svg>","<svg x='64' y='-768' width='448' height='64' overflow='visible'><circle cx='64' cy='64' r='64'/></svg>"},
        {"<svg x='64' y='-768' width='64' height='64' viewBox='0 0 64 64'><use href='#p'/></svg><svg x='128' y='-768' width='128' height='128' viewBox='0 0 128 128'><use href='#p'/></svg><defs><rect id='p' width='calc(50%)' height='calc(50%)'/></defs>","<rect x='64' y='-768' width='32' height='32'/><rect x='128' y='-768' width='64' height='64'/>"},
        {"<path d='M64 -768H192' fill='none' marker-start='url(#p)'/><marker id='p' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='64'><rect width='calc(50%)' height='100%' fill='currentColor'/></marker>","<path d='M64 -768H192' fill='none' marker-start='url(#q)'/><marker id='q' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='64'><rect width='64' height='64' fill='currentColor'/></marker>"},
        {"<line x1='6.25%' y1='calc(-75%)' x2='calc(25%)' y2='-75%' marker-start='url(#p)' marker-end='url(#p)'/><marker id='p' markerUnits='userSpaceOnUse' markerWidth='32' markerHeight='32' orient='auto'><rect width='100%' height='100%' fill='currentColor'/></marker>","<line x1='64' y1='-768' x2='256' y2='-768' marker-start='url(#q)' marker-end='url(#q)'/><marker id='q' markerUnits='userSpaceOnUse' markerWidth='32' markerHeight='32' orient='auto'><rect width='32' height='32' fill='currentColor'/></marker>"},
        {"<rect x='6.25%' y='-75%' width='12.5%' height='12.5%' clip-path='url(#p)'/><clipPath id='p' clipPathUnits='objectBoundingBox'><rect x='25%' width='calc(50%)' height='100%'/></clipPath>","<rect x='64' y='-768' width='128' height='128' clip-path='url(#q)'/><clipPath id='q' clipPathUnits='objectBoundingBox'><rect x='.25' width='.5' height='1'/></clipPath>"},
        {"<rect x='6.25%' y='-75%' width='12.5%' height='12.5%' clip-path='url(#p)'/><clipPath id='p' clipPathUnits='objectBoundingBox'><rect width='25%' height='100%'/><rect x='75%' width='25%' height='100%'/></clipPath>","<rect x='64' y='-768' width='32' height='128'/><rect x='160' y='-768' width='32' height='128'/>"},
        {"<rect x='6.25%' y='-75%' width='12.5%' height='12.5%' clip-path='url(#p)'/><clipPath id='p' clipPathUnits='objectBoundingBox'><rect width='100%' height='100%' clip-path='url(#q)'/></clipPath><clipPath id='q' clipPathUnits='objectBoundingBox'><circle cx='50%' cy='50%' r='50%'/></clipPath>","<circle cx='128' cy='-704' r='64'/>"},
        {"<rect x='6.25%' y='-75%' width='12.5%' height='12.5%' mask='url(#p)'/><mask id='p' maskContentUnits='objectBoundingBox'><rect width='calc(50%)' height='100%' fill='white'/></mask>","<rect x='64' y='-768' width='128' height='128' mask='url(#q)'/><mask id='q' maskContentUnits='objectBoundingBox'><rect width='.5' height='1' fill='white'/></mask>"},
        {"<rect x='6.25%' y='-75%' width='12.5%' height='12.5%' clip-path='url(#p)'/><clipPath id='p'><ellipse cx='calc(12.5%)' cy='calc(-68.75%)' rx='6.25%' ry='3.125%'/></clipPath>","<rect x='64' y='-768' width='128' height='128' clip-path='url(#q)'/><clipPath id='q'><ellipse cx='128' cy='-704' rx='64' ry='32'/></clipPath>"},
        {"<ellipse cx='calc(12.5%)' cy='-68.75%' rx='6.25%' ry='3.125%' fill='url(#p)'/><linearGradient id='p'><stop stop-color='currentColor'/><stop offset='1' stop-color='blue'/></linearGradient>","<ellipse cx='128' cy='-704' rx='64' ry='32' fill='url(#q)'/><linearGradient id='q'><stop stop-color='currentColor'/><stop offset='1' stop-color='blue'/></linearGradient>"},
        {"<rect x='6.25%' y='-71.875%' width='12.5%' height='12.5%' fill='none' stroke='currentColor' stroke-width='16' pathLength='512' stroke-dasharray='64 32'/>","<rect x='64' y='-736' width='128' height='128' fill='none' stroke='currentColor' stroke-width='16' pathLength='512' stroke-dasharray='64 32'/>"},
        {"<line x1='3.125%' y1='-34.375%' x2='12.5%' y2='-34.375%' transform='scale(2)' stroke='currentColor' stroke-width='16' vector-effect='non-scaling-stroke' stroke-dasharray='32 16'/>","<line x1='32' y1='-352' x2='128' y2='-352' transform='scale(2)' stroke='currentColor' stroke-width='16' vector-effect='non-scaling-stroke' stroke-dasharray='32 16'/>"},
        {"<rect x='64' y='-768' width='calc(50% - 50%)' height='128' stroke='red' stroke-width='64' marker-start='url(#p)'/><rect x='64' y='-768' width='128' height='128'/><marker id='p' markerUnits='userSpaceOnUse'><rect width='calc(1px/sign(50% - 1.5px))' height='1'/></marker>","<rect x='64' y='-768' width='128' height='128'/>"},
        {"<ellipse cx='12.5%' cy='-68.75%' rx='6.25%' ry='0' stroke='red' stroke-width='64'/><rect x='64' y='-768' width='128' height='128'/>","<rect x='64' y='-768' width='128' height='128'/>"},
        {"<svg x='64' y='-768' width='128' height='128' viewBox='32 -32 128 128'><rect x='calc(25%)' y='calc(-25%)' width='100%' height='100%'/></svg>","<rect x='64' y='-768' width='128' height='128'/>"},
        {"<rect x='calc(-6.25%)' y='calc(0%)' width='calc((50%/25%)*64px)' height='calc(12.5%)' transform='translate(128 -768)'/>","<rect x='64' y='-768' width='128' height='128'/>"},
        {"<circle cx='12.5%' cy='-65.625%' r='calc(6.25%)' fill='none' stroke='currentColor' stroke-width='32' stroke-dasharray='50 30'/>","<circle cx='128' cy='-672' r='64' fill='none' stroke='currentColor' stroke-width='32' stroke-dasharray='50 30'/>"}
    };
    return tstr_format(TEST_SVG_BEGIN "<g id='glyph2'>{}</g><g id='glyph3'>{}</g>" TEST_SVG_END,body[kind][0],body[kind][1]);
}
enum { TEST_SVG_DASH_MATH_CASES = 32u };
static inline tstr test_svg_dash_math_document(unsigned kind) {
    static const struct { const char *array,*offset,*numeric,*numeric_offset,*calibration; } cases[] = {
        {"calc(6.25%) 64","calc(3.125%)","6.25% 64","3.125%",""},
        {"calc(3.125% + 32px) 64","calc(1.5625% + 16px)","64 64","32",""},
        {"min(6.25%,64px) max(3.125%,64px)","0","64 64","0",""},
        {"clamp(32px,6.25%,96px) hypot(3.75%,5%)","0","64 6.25%","0",""},
        {"round(nearest,6.25% + 16px,32px),mod(12.5%,96px)","rem(-9.375%,64px)","96 32","-32",""},
        {"calc(6.25%*1deg/1deg) calc((50%/25%)*32)","calc(-3.125%)","6.25% 64","-3.125%",""},
        {"calc(3.125%) 64 calc(3.125%)","calc(-1.5625%)","3.125% 64 3.125%","-1.5625%",""},
        {"64 calc(25% - 256px) 0 64","0","64 0 0 64","0",""},
        {"calc(6.25%) calc(6.25%)","calc(-3.125%)","6.25% 6.25%","-3.125%",""},
        {"calc(sign(25%)*64) 64","calc(sign(-25%)*32)","64 64","-32",""},
        {"calc(cos(atan2(0px,25%))*64px) calc(log(e)*64px)","0","64 64","0",""},
        {"calc((3.125%*6.25%)/3.125%) 64","calc(-3.125%)","6.25% 64","-3.125%",""},
        {"calc(6.25%) calc(6.25%)","calc(3.125%)","6.25% 6.25%","3.125%","pathLength='512'"},
        {"calc(3.125% + 32px) calc(6.25%)","calc(1.5625% + 16px)","64 6.25%","32","pathLength='512'"},
        {"calc(6.25%) 64","calc(3.125%)","6.25% 64","3.125%","pathLength='128'"},
        {"calc(3.125% + 32px) calc(6.25%)","0","64 6.25%","0","pathLength='128'"},
        {"calc(6.25%) calc(6.25%)","calc(-3.125%)","6.25% 6.25%","-3.125%","pathLength='0'"},
        {"calc(3.125% + 32px) calc(6.25%)","0","64 6.25%","0","pathLength='0'"},
        {"calc(6.25%) calc(3.125% + 32px)","0","6.25% 64","0","pathLength='0'"},
        {"calc(sign(25%)*64) 32","calc(sign(25%)*32)","64 32","32","pathLength='0'"},
        {"calc(sign(25%)*1px) calc(6.25%)","calc(3.125%)","1 6.25%","3.125%","pathLength='0'"},
        {"calc(6.25%) calc(sign(25%)*1px)","calc(3.125%)","6.25% 1","3.125%","pathLength='0'"}
    };
    if (kind < 22u) return tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='64' stroke-dasharray='{}' stroke-dashoffset='{}' {}/><path id='glyph3' d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='64' stroke-dasharray='{}' stroke-dashoffset='{}' {}/>" TEST_SVG_END,cases[kind].array,cases[kind].offset,cases[kind].calibration,cases[kind].numeric,cases[kind].numeric_offset,cases[kind].calibration);
    if (kind >= 28u) {
        const char *array = kind == 29u ? "calc(0%) calc(25% - 256px) 0" : "calc(25% - 256px) calc(25% - 256px) calc(25% - 256px)";
        if (kind == 31u) return tstr_dup(TEST_SVG_BEGIN "<g id='glyph2' stroke-dasharray='calc(25% - 512px) 64' stroke-dashoffset='calc(64px/sign(50% - 512px))'><path d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='64' style='stroke-dasharray:none'/></g><path id='glyph3' d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='64'/>" TEST_SVG_END);
        return tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='64' stroke-dasharray='{}' stroke-dashoffset='calc(64px/sign(50% - 512px))' {}/><path id='glyph3' d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='64'/>" TEST_SVG_END,array,kind == 30u ? "pathLength='0'" : "");
    }
    static const char *body[][2] = {
        {"<g stroke-dasharray='calc(25%) calc(25% + 16px)' stroke-dashoffset='calc(12.5%)'><svg x='64' y='-768' width='64' height='128' viewBox='0 0 128 128' preserveAspectRatio='none'><path d='M16 64H112' fill='none' stroke='currentColor' stroke-width='32'/></svg><svg x='128' y='-768' width='64' height='128' viewBox='0 0 256 256' preserveAspectRatio='none'><path d='M32 128H224' fill='none' stroke='currentColor' stroke-width='64'/></svg></g>","<svg x='64' y='-768' width='64' height='128' viewBox='0 0 128 128' preserveAspectRatio='none'><path d='M16 64H112' fill='none' stroke='currentColor' stroke-width='32' stroke-dasharray='32 48' stroke-dashoffset='16'/></svg><svg x='128' y='-768' width='64' height='128' viewBox='0 0 256 256' preserveAspectRatio='none'><path d='M32 128H224' fill='none' stroke='currentColor' stroke-width='64' stroke-dasharray='64 80' stroke-dashoffset='32'/></svg>"},
        {"<path d='M0 0H128' transform='matrix(2 0 .25 1 64 -704)' fill='none' stroke='currentColor' stroke-width='64' vector-effect='non-scaling-stroke' pathLength='512' stroke-dasharray='calc(3.125% + 32px) calc(6.25%)' stroke-dashoffset='calc(1.5625%)'/>","<path d='M0 0H128' transform='matrix(2 0 .25 1 64 -704)' fill='none' stroke='currentColor' stroke-width='64' vector-effect='non-scaling-stroke' pathLength='512' stroke-dasharray='64 6.25%' stroke-dashoffset='1.5625%'/>"},
        {"<path d='M64 -704Q192 -576 320 -704' fill='none' stroke='currentColor' stroke-width='64' stroke-linecap='round' stroke-dasharray='calc(6.25%) 64' stroke-dashoffset='calc(-3.125%)'/>","<path d='M64 -704Q192 -576 320 -704' fill='none' stroke='currentColor' stroke-width='64' stroke-linecap='round' stroke-dasharray='6.25% 64' stroke-dashoffset='-3.125%'/>"},
        {"<g stroke-dasharray='calc(3.125%),64,calc(3.125%)' stroke-dashoffset='calc(-1.5625%)'><path d='M96 -736H288V-608H96Z' fill='none' stroke='currentColor' stroke-width='32' stroke-linejoin='round' style='stroke-dasharray:inherit;stroke-dashoffset:inherit'/></g>","<path d='M96 -736H288V-608H96Z' fill='none' stroke='currentColor' stroke-width='32' stroke-linejoin='round' stroke-dasharray='3.125% 64 3.125%' stroke-dashoffset='-1.5625%'/>"},
        {"<path d='M64 -768H192' fill='none' marker-start='url(#p)'/><marker id='p' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='64' viewBox='0 0 448 64' preserveAspectRatio='none'><path d='M0 32H448' fill='none' stroke='currentColor' stroke-width='32' stroke-dasharray='calc(10% + 16px) calc(10%)'/></marker>","<path d='M64 -768H192' fill='none' marker-start='url(#q)'/><marker id='q' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='64' viewBox='0 0 448 64' preserveAspectRatio='none'><path d='M0 32H448' fill='none' stroke='currentColor' stroke-width='32' stroke-dasharray='48 32'/></marker>"},
        {"<use href='#p' x='64' y='-768' width='128' height='128' stroke='currentColor' stroke-width='32' stroke-dasharray='calc(25%) calc(25% + 16px)' stroke-dashoffset='calc(12.5%)'/><symbol id='p' viewBox='0 0 128 128'><path d='M0 64H128' fill='none'/></symbol>","<use href='#q' x='64' y='-768' width='128' height='128' stroke='currentColor' stroke-width='32' stroke-dasharray='32 48' stroke-dashoffset='16'/><symbol id='q' viewBox='0 0 128 128'><path d='M0 64H128' fill='none'/></symbol>"}
    };
    return tstr_format(TEST_SVG_BEGIN "<g id='glyph2'>{}</g><g id='glyph3'>{}</g>" TEST_SVG_END,body[kind-22u][0],body[kind-22u][1]);
}
enum { TEST_SVG_DIMENSION_MATH_CASES = 14u };
static inline tstr test_svg_dimension_math_document(unsigned kind) {
    static const char *body[][2] = {
        {"<rect x='calc(2px*32px/1px)' y='calc(-8in*1deg/1deg)' width='calc(1in*2px/1.5px)' height='calc(2px*64px/1px)' fill='currentColor'/>","<rect x='64' y='-768' width='128' height='128' fill='currentColor'/>"},
        {"<circle cx='calc(2px*64px/1px)' cy='calc(-704px*1deg/1deg)' r='calc(1/(1/(64px)))' fill='currentColor'/>","<circle cx='128' cy='-704' r='64' fill='currentColor'/>"},
        {"<path d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='calc((50%/25%)*64px)'/>","<path d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='128'/>"},
        {"<path d='M128 -640H320' fill='none' marker-start='url(#p)'/><marker id='p' markerUnits='userSpaceOnUse' markerWidth='calc(2px*64px/1px)' markerHeight='calc(2px*32px/1px)' refX='calc(50%*1deg/1deg)' refY='calc(50%*1px/1px)' orient='calc(45deg*2px/1px)'><rect width='128' height='64' fill='currentColor'/></marker>","<path d='M128 -640H320' fill='none' marker-start='url(#q)'/><marker id='q' markerUnits='userSpaceOnUse' markerWidth='128' markerHeight='64' refX='64' refY='32' orient='90'><rect width='128' height='64' fill='currentColor'/></marker>"},
        {"<rect x='64' y='-768' width='128' height='128' fill='url(#p)'/><linearGradient id='p' gradientUnits='userSpaceOnUse' x1='calc(6.25%*1deg/1deg)' x2='calc(18.75%*1px/1px)'><stop stop-color='currentColor'/><stop offset='100%' stop-color='blue'/></linearGradient>","<rect x='64' y='-768' width='128' height='128' fill='url(#q)'/><linearGradient id='q' gradientUnits='userSpaceOnUse' x1='64' x2='192'><stop stop-color='currentColor'/><stop offset='100%' stop-color='blue'/></linearGradient>"},
        {"<rect x='64' y='-768' width='128' height='128' fill='url(#p)'/><radialGradient id='p' gradientUnits='userSpaceOnUse' cx='calc(12.5%*1deg/1deg)' cy='calc(-704px*1deg/1deg)' r='calc(6.25%*1px/1px)' fr='calc((25%/50%)*32px)'><stop stop-color='currentColor'/><stop offset='100%' stop-color='blue'/></radialGradient>","<rect x='64' y='-768' width='128' height='128' fill='url(#q)'/><radialGradient id='q' gradientUnits='userSpaceOnUse' cx='128' cy='-704' r='64' fr='16'><stop stop-color='currentColor'/><stop offset='100%' stop-color='blue'/></radialGradient>"},
        {"<svg x='64' y='-768' width='calc(6.25%*2px/1px)' height='calc(2px*64px/1px)' viewBox='0 0 128 128'><rect width='128' height='128' fill='currentColor'/></svg>","<svg x='64' y='-768' width='128' height='128' viewBox='0 0 128 128'><rect width='128' height='128' fill='currentColor'/></svg>"},
        {"<rect x='64' y='-768' width='128' height='128' fill='currentColor' mask='url(#p)'/><mask id='p' maskUnits='userSpaceOnUse' x='64' y='-768' width='calc(6.25%*2px/1px)' height='calc(2px*64px/1px)'><rect x='64' y='-768' width='128' height='128' fill='white'/></mask>","<rect x='64' y='-768' width='128' height='128' fill='currentColor' mask='url(#q)'/><mask id='q' maskUnits='userSpaceOnUse' x='64' y='-768' width='128' height='128'><rect x='64' y='-768' width='128' height='128' fill='white'/></mask>"},
        {"<path d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='64' stroke-dasharray='calc(32px*2px/1px),64' stroke-dashoffset='calc(-32px*2px/1px)'/>","<path d='M64 -704H320' fill='none' stroke='currentColor' stroke-width='64' stroke-dasharray='64,64' stroke-dashoffset='-64'/>"},
        {"<rect x='64' y='-768' width='128' height='128' fill='currentColor' style='mask-image:linear-gradient(calc(45deg*2px/1px),white,transparent)'/>","<rect x='64' y='-768' width='128' height='128' fill='currentColor' style='mask-image:linear-gradient(90deg,white,transparent)'/>"},
        {"<rect x='64' y='-768' width='128' height='128' fill='currentColor' clip-path='url(#p)'/><clipPath id='p'><rect x='64' y='-768' width='calc(2px*32px/1px)' height='calc(2px*64px/1px)'/></clipPath>","<rect x='64' y='-768' width='128' height='128' fill='currentColor' clip-path='url(#q)'/><clipPath id='q'><rect x='64' y='-768' width='64' height='128'/></clipPath>"}
    };
    if (kind < 11u) return tstr_format(TEST_SVG_BEGIN "<g id='glyph2'>{}</g><g id='glyph3'>{}</g>" TEST_SVG_END,body[kind][0],body[kind][1]);
    tstr uri = test_raster_uri(vstr_from_buf((const char *)test_raster_png,sizeof(test_raster_png)),false,false); if (!uri) return NULL;
    tstr result = tstr_format(TEST_SVG_BEGIN "<image id='glyph2' x='64' y='-768' width='calc(2px*64px/1px)' height='calc(2px*64px/1px)' href='{}'/><image id='glyph3' x='64' y='-768' width='128' height='128' href='{}'/>" TEST_SVG_END,uri,uri); tstr_free(uri); return result;
}
static inline hb_blob_t *test_svg_dimension_root_math_font(unsigned kind,bool gzip) {
    tstr actual = tstr_format("<svg xmlns='http://www.w3.org/2000/svg' width='{}' height='{}'><rect id='glyph2' x='64' y='-768' width='128' height='128' fill='currentColor'/></svg>",kind == 12u ? "calc(50%*1deg/1deg)" : "calc((50%*50%)/50%)",kind == 12u ? "calc(50%*2px/2px)" : "calc(1/(1/50%))");
    hb_blob_t *result = actual ? test_svg_pair_font(tstr_to_v(actual),vstr_from_cstr("<svg xmlns='http://www.w3.org/2000/svg' width='512' height='512'><rect id='glyph3' x='64' y='-768' width='128' height='128' fill='currentColor'/></svg>"),gzip) : NULL; tstr_free(actual); return result;
}
enum { TEST_SVG_ORIENTATION_MATH_CASES = 24u };
static inline tstr test_svg_orientation_math_document(unsigned kind) {
    static const struct { const char *source,*expected; } cases[] = {
        {"calc(45 + 45)","90"},{"calc(720 + 45)","45"},{"calc(-720 - 45)","-45"},
        {"calc(90deg/1deg)","90"},{"calc(50%/25%*45)","90"},{"atan2(1,1)","45"},{"atan2(-1,1)","-45"},
        {"calc(100grad)","90"},{"calc(1.5707963267948966rad)","90"},{"calc(45deg + .125turn)","90"},
        {"calc(1000000*1000000)","-80"},{"calc(-360)","0"},{"min(45,90)","45"},{"max(-45,-90)","-45"},
        {"clamp(-45,90,45)","45"},{"hypot(27,36)","45"},{"round(nearest,22.5,45)","45"},
        {"mod(405,360)","45"},{"rem(-405,360)","-45"},{"calc(sin(90deg)*45)","45"},
        {"calc(log(e)*45)","45"},{"calc(pow(3,2)*5)","45"},{"calc(sign(-25%)*45)","-45"},{"calc(sqrt(81)*5)","45"}
    };
    bool stroke_units = kind >= 16u; const char *units = stroke_units ? "strokeWidth" : "userSpaceOnUse",*width = stroke_units ? "2" : "128",*height = stroke_units ? "1" : "64";
    const char *path = stroke_units && (kind&1u) ? "stroke-width='64' vector-effect='non-scaling-stroke' transform='matrix(2 0 1 3 512 1280)'" : "stroke-width='64'";
    /* Keep translated oracle glyphs disjoint after the host shear/scale. */
    const char *geometry = stroke_units && (kind&1u) ? "M128 -640H192V-576" : "M128 -640H320V-448";
    return tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='{}' fill='none' {} marker='url(#p)'/><path id='glyph3' d='{}' fill='none' {} marker='url(#q)'/><defs><marker id='p' markerUnits='{}' markerWidth='{}' markerHeight='{}' overflow='visible' orient='{}'><rect width='{}' height='{}' fill='currentColor'/></marker><marker id='q' markerUnits='{}' markerWidth='{}' markerHeight='{}' overflow='visible' orient='{}'><rect width='{}' height='{}' fill='currentColor'/></marker></defs>" TEST_SVG_END,geometry,path,geometry,path,units,width,height,cases[kind].source,width,height,units,width,height,cases[kind].expected,width,height);
}
enum { TEST_SVG_MARKER_MATH_CASES = 20u };
static inline tstr test_svg_marker_math_document(unsigned kind) {
    static const struct { const char *actual,*expected,*path; } cases[] = {
        {"markerWidth='calc(6.25% + 64px)' markerHeight='calc(6.25%)'","markerWidth='128' markerHeight='64'",""},
        {"markerWidth='min(12.5%,128px)' markerHeight='max(3.125%,64px)'","markerWidth='128' markerHeight='64'",""},
        {"markerWidth='hypot(7.5%,10%)' markerHeight='clamp(32px,6.25%,96px)'","markerWidth='128' markerHeight='64'",""},
        {"markerWidth='round(nearest,6.25% + 16px,32px)' markerHeight='mod(12.5%,96px)'","markerWidth='96' markerHeight='32'",""},
        {"markerWidth='128' markerHeight='64' refX='calc(25% + 16px)' refY='calc(50% - 16px)'","markerWidth='128' markerHeight='64' refX='48' refY='16'",""},
        {"markerWidth='calc(12.5%)' markerHeight='calc(6.25%)' viewBox='0 0 256 128' refX='calc(25% + 16px)' refY='calc(25% + 8px)'","markerWidth='128' markerHeight='64' viewBox='0 0 256 128' refX='80' refY='40'",""},
        {"markerWidth='calc(12.5%)' markerHeight='calc(6.25%)' viewBox='7 -11 256 128' preserveAspectRatio='none' refX='calc(25% + 16px)' refY='calc(25% + 8px)'","markerWidth='128' markerHeight='64' viewBox='7 -11 256 128' preserveAspectRatio='none' refX='80' refY='40'",""},
        {"markerWidth='calc(12.5%)' markerHeight='calc(12.5%)' viewBox='0 0 128 64' refX='center' refY='center'","markerWidth='128' markerHeight='128' viewBox='0 0 128 64' refX='64' refY='32'",""},
        {"markerWidth='calc(12.5%)' markerHeight='calc(12.5%)' viewBox='0 0 128 64' preserveAspectRatio='xMidYMid slice' refX='calc(50%)' refY='calc(50%)' orient='auto'","markerWidth='128' markerHeight='128' viewBox='0 0 128 64' preserveAspectRatio='xMidYMid slice' refX='64' refY='32' orient='auto'",""},
        {"markerWidth='calc(25%/1024 + 1px)' markerHeight='calc(12.5%/1024 + .5px)'","markerWidth='1.25' markerHeight='.625'","stroke-width='64'"},
        {"markerWidth='calc(sign(25%)*2)' markerHeight='calc(50%/1024)' refX='calc(50%)' refY='calc(50%)'","markerWidth='2' markerHeight='.5' refX='1' refY='.25'","stroke-width='64'"},
        {"markerWidth='calc(sign(25%)*2)' markerHeight='calc(50%/512)' refX='calc(50%)' refY='calc(50%)'","markerWidth='2' markerHeight='1' refX='1' refY='.5'","stroke-width='64' vector-effect='non-scaling-stroke' transform='matrix(2 0 1 3 512 1280)'"},
        {"markerWidth='12.5%' markerHeight='6.25%' refX='min(50%,32px)' refY='max(25%,8px)'","markerWidth='128' markerHeight='64' refX='32' refY='16'",""},
        {"markerWidth='calc(log(e)*12.5%)' markerHeight='calc(sin(90deg)*6.25%)' refX='calc(-25%)' refY='calc(-50%)'","markerWidth='128' markerHeight='64' refX='-32' refY='-32'",""},
        {"markerWidth='calc(12.5%)' markerHeight='calc(6.25%)' refX='calc(25%)' refY='calc(50%)'","markerWidth='128' markerHeight='64' refX='32' refY='32'","stroke='currentColor' stroke-width='16'"},
        {"markerWidth='calc(6.25% + 32px)' markerHeight='calc(6.25%)' refX='calc(25% - 32px)' refY='calc(25% - 32px)' overflow='visible'","markerWidth='96' markerHeight='64' refX='-8' refY='-16' overflow='visible'",""}
    };
    if (kind < 16u) {
        bool stroke_units = kind >= 9u && kind <= 11u; const char *units = stroke_units ? "strokeWidth" : "userSpaceOnUse",*paint = kind == 14u ? "context-stroke" : "currentColor",*width = stroke_units ? "2" : "256",*height = stroke_units ? "1" : "256";
        return tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640H320' fill='none' {} marker-start='url(#p)'/><path id='glyph3' d='M128 -640H320' fill='none' {} marker-start='url(#q)'/><defs><marker id='p' markerUnits='{}' {}><rect width='{}' height='{}' fill='{}'/></marker><marker id='q' markerUnits='{}' {}><rect width='{}' height='{}' fill='{}'/></marker></defs>" TEST_SVG_END,cases[kind].path,cases[kind].path,units,cases[kind].actual,width,height,paint,units,cases[kind].expected,width,height,paint);
    }
    if (kind < 19u) {
        const char *aspect = kind == 16u ? "none" : kind == 17u ? "xMinYMin meet" : "xMinYMin slice";
        return tstr_format(TEST_SVG_BEGIN "<g id='glyph2'><svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' preserveAspectRatio='{}'><path d='M64 32H320' fill='none' marker-start='url(#p)'/></svg></g><g id='glyph3'><svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' preserveAspectRatio='{}'><path d='M64 32H320' fill='none' marker-start='url(#q)'/></svg></g><defs><marker id='p' markerUnits='userSpaceOnUse' markerWidth='25%' markerHeight='calc(50% + 16px)' refX='calc(25% + 16px)' refY='calc(50%)'><rect width='256' height='256' fill='currentColor'/></marker><marker id='q' markerUnits='userSpaceOnUse' markerWidth='112' markerHeight='48' refX='44' refY='24'><rect width='256' height='256' fill='currentColor'/></marker></defs>" TEST_SVG_END,aspect,aspect);
    }
    return tstr_dup(TEST_SVG_BEGIN "<g id='glyph2'><svg x='64' y='-768' width='64' height='128' viewBox='0 0 128 128' preserveAspectRatio='none'><path d='M32 32H96' fill='none' marker-start='url(#p)'/></svg><svg x='128' y='-768' width='64' height='128' viewBox='0 0 256 256' preserveAspectRatio='none'><path d='M64 64H192' fill='none' marker-start='url(#p)'/></svg></g><g id='glyph3'><svg x='64' y='-768' width='64' height='128' viewBox='0 0 128 128' preserveAspectRatio='none'><path d='M32 32H96' fill='none' marker-start='url(#q)'/></svg><svg x='128' y='-768' width='64' height='128' viewBox='0 0 256 256' preserveAspectRatio='none'><path d='M64 64H192' fill='none' marker-start='url(#s)'/></svg></g><defs><marker id='p' markerUnits='userSpaceOnUse' markerWidth='calc(25% + 16px)' markerHeight='calc(50%)' refX='calc(50%)' refY='calc(25%)'><rect width='256' height='256' fill='currentColor'/></marker><marker id='q' markerUnits='userSpaceOnUse' markerWidth='48' markerHeight='64' refX='24' refY='16'><rect width='256' height='256' fill='currentColor'/></marker><marker id='s' markerUnits='userSpaceOnUse' markerWidth='80' markerHeight='128' refX='40' refY='32'><rect width='256' height='256' fill='currentColor'/></marker></defs>" TEST_SVG_END);
}
enum { TEST_SVG_GRADIENT_MATH_CASES = 24u };
static inline tstr test_svg_gradient_math_document(unsigned kind) {
    static const struct { bool radial,user; const char *actual,*expected; } cases[] = {
        {false,false,"x1='calc(25% - .125px)' y1='calc(10% - .1px)' x2='calc(75% + .125px)' y2='calc(100% - 1px)'","x1='.125' y1='0' x2='.875' y2='0'"},
        {false,false,"x1='min(25%,.125px)' x2='max(75%,.875px)'","x1='.125' x2='.875'"},
        {false,false,"x1='mod(75%,.5px)' x2='round(nearest,80%,.25px)'","x1='.25' x2='.75'"},
        {false,false,"x1='calc(sign(25%)*.125)' x2='hypot(45%,60%)'","x1='.125' x2='.75'"},
        {false,true,"x1='calc(6.25% + 16px)' y1='calc(-75%)' x2='calc(12.5% + 48px)' y2='calc(-50% - 128px)'","x1='80' y1='-768' x2='176' y2='-640'"},
        {false,true,"x1='clamp(32px,6.25%,128px)' x2='calc(sin(90deg)*18.75%)'","x1='64' x2='192'"},
        {false,true,"x1='calc(pow(sign(25%),2)*64)' x2='calc(log(e)*12.5% + 32px)' gradientTransform='translate(16)'","x1='64' x2='160' gradientTransform='translate(16)'"},
        {false,true,"x1='calc(6.25%)' x2='calc(6.25%)' y1='calc(-75%)' y2='calc(-75%)'","x1='64' x2='64' y1='-768' y2='-768'"},
        {true,false,"cx='calc(25% + .25px)' cy='calc(75% - .25px)' r='hypot(30%,40%)'","cx='.5' cy='.5' r='.5'"},
        {true,false,"cx='calc(25% + .25px)' cy='calc(75% - .25px)' r='calc(25% + .5px)' fx='calc(25% + .125px)' fy='calc(75% - .125px)' fr='calc(25% - .125px)'","cx='.5' cy='.5' r='.75' fx='.375' fy='.625' fr='.125'"},
        {true,false,"cx='calc(sign(25%)*.5)' cy='calc(cos(0deg)*50%)' r='clamp(.25px,75%,1px)' spreadMethod='reflect'","cx='.5' cy='.5' r='.75' spreadMethod='reflect'"},
        {true,false,"r='calc(25% - .25px)' fr='calc(50% - .5px)'","r='0' fr='0'"},
        {true,true,"cx='calc(6.25% + 64px)' cy='calc(-75% + 64px)' r='calc(12.5% - 32px)'","cx='128' cy='-704' r='96'"},
        {true,true,"cx='calc(12.5%)' cy='calc(-75% + 64px)' r='calc(6.25% + 32px)' fx='calc(6.25% + 32px)' fy='calc(-75% + 32px)' fr='calc(6.25% - 48px)'","cx='128' cy='-704' r='96' fx='96' fy='-736' fr='16'"},
        {true,true,"cx='calc(12.5%)' cy='calc(-75% + 64px)' r='min(12.5%,96px)' gradientTransform='translate(8)'","cx='128' cy='-704' r='96' gradientTransform='translate(8)'"},
        {true,true,"cx='calc(12.5%)' cy='calc(-75% + 64px)' r='calc(12.5%)' fr='calc(6.25%)' spreadMethod='repeat'","cx='128' cy='-704' r='128' fr='64' spreadMethod='repeat'"}
    };
    const char *stops = "<stop stop-color='currentColor'/><stop offset='100%' stop-color='#2050e0' stop-opacity='.5'/>";
    if (kind < 16u) {
        const char *tag = cases[kind].radial ? "radialGradient" : "linearGradient",*units = cases[kind].user ? "userSpaceOnUse" : "objectBoundingBox";
        return tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><rect id='glyph3' x='64' y='-768' width='128' height='128' fill='url(#q)'/><defs><{} id='p' gradientUnits='{}' {}>{}</{}><{} id='q' gradientUnits='{}' {}>{}</{}></defs>" TEST_SVG_END,tag,units,cases[kind].actual,stops,tag,tag,units,cases[kind].expected,stops,tag);
    }
    if (kind < 22u) {
        bool radial = kind >= 19u; const char *tag = radial ? "radialGradient" : "linearGradient",*aspect = kind%3u == 1u ? "none" : kind%3u == 2u ? "xMinYMin meet" : "xMinYMin slice";
        const char *actual = radial ? "cx='calc(25% + 16px)' cy='calc(50%)' r='calc(20%)' fx='calc(25%)' fy='calc(25%)' fr='calc(5%)'" : "x1='25%' y1='calc(25%)' x2='calc(75%)' y2='75%'";
        const char *expected = radial ? "cx='128' cy='32' r='64' fx='112' fy='16' fr='16'" : "x1='112' y1='16' x2='336' y2='48'";
        return tstr_format(TEST_SVG_BEGIN "<g id='glyph2'><svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' preserveAspectRatio='{}'><rect width='448' height='64' fill='url(#p)'/></svg></g><g id='glyph3'><svg x='64' y='-768' width='128' height='128' viewBox='0 0 448 64' preserveAspectRatio='{}'><rect width='448' height='64' fill='url(#q)'/></svg></g><defs><{} id='p' gradientUnits='userSpaceOnUse' {}>{}</{}><{} id='q' gradientUnits='userSpaceOnUse' {}>{}</{}></defs>" TEST_SVG_END,aspect,aspect,tag,actual,stops,tag,tag,expected,stops,tag);
    }
    if (kind == 22u) return tstr_format(TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#p)'/><rect id='glyph3' x='64' y='-768' width='128' height='128' fill='url(#q)'/><defs><radialGradient id='p' href='#mid' cx='.75'/><radialGradient id='base' cx='calc(25% + .25px)' cy='calc(25% + .25px)' r='calc(50% + .25px)'>{}</radialGradient><radialGradient id='mid' href='#base' cy='calc(75% - .125px)'/><radialGradient id='q' cx='.75' cy='.625' r='.75'>{}</radialGradient></defs>" TEST_SVG_END,stops,stops);
    /* One declaration is used first in a128-unit square, then a256-unit square.
     * Distinct numeric gradients author each context's independent reference. */
    return tstr_format(TEST_SVG_BEGIN "<g id='glyph2'><svg x='64' y='-768' width='64' height='128' viewBox='0 0 128 128' preserveAspectRatio='none'><rect width='128' height='128' fill='url(#p)'/></svg><svg x='128' y='-768' width='64' height='128' viewBox='0 0 256 256' preserveAspectRatio='none'><rect width='256' height='256' fill='url(#p)'/></svg></g><g id='glyph3'><svg x='64' y='-768' width='64' height='128' viewBox='0 0 128 128' preserveAspectRatio='none'><rect width='128' height='128' fill='url(#q)'/></svg><svg x='128' y='-768' width='64' height='128' viewBox='0 0 256 256' preserveAspectRatio='none'><rect width='256' height='256' fill='url(#s)'/></svg></g><defs><linearGradient id='p' gradientUnits='userSpaceOnUse' x1='calc(25% + 16px)' x2='calc(75% - 16px)'>{}</linearGradient><linearGradient id='q' gradientUnits='userSpaceOnUse' x1='48' x2='80'>{}</linearGradient><linearGradient id='s' gradientUnits='userSpaceOnUse' x1='80' x2='176'>{}</linearGradient></defs>" TEST_SVG_END,stops,stops,stops);
}
enum { TEST_SVG_ROOT_MATH_CASES = 16u };
static inline tstr test_svg_root_math_document(unsigned kind,bool expected,bool reverse) {
    static const struct { const char *width,*height; unsigned w,h; } cases[] = {
        {"100%","100%",1024u,1024u},{"50%","50%",512u,512u},{"calc(25% + 128px)","50%",384u,512u},
        {"calc(sign(25%)*512)","calc(50%)",512u,512u},{"hypot(30%,40%)","clamp(256px,50%,768px)",512u,512u},
        {"round(nearest,25% + 32px,64px)","min(75%,512px)",320u,512u},{"mod(50%,384px)","max(25%,128px)",128u,256u},
        {"calc(sin(90deg)*50%)","calc(log(e)*50%)",512u,512u},{"100%","50%",1024u,512u},{"50%","100%",512u,1024u},
        {"calc(cos(atan2(0px,25%))*512px)","calc(pow(sign(25%),2)*512px)",512u,512u},
        {NULL,"50%",1024u,512u},{"50%",NULL,512u,1024u},{"1.e2%","100%",1024u,1024u},
        {"calc(200%/2)","calc(125% - 25%)",1024u,1024u},{"calc(50% - 512px + 256px)","abs(25% - 512px)",256u,256u}
    };
    unsigned width = cases[kind].w,height = cases[kind].h; bool box = (kind&1u) != 0u;
    const char *aspect = kind%3u == 0u ? "none" : kind%3u == 1u ? "xMinYMin meet" : "xMinYMin slice";
    tstr w = expected ? tstr_format("width='{}'",width) : cases[kind].width ? tstr_format("width='{}'",cases[kind].width) : tstr_new();
    tstr h = expected ? tstr_format("height='{}'",height) : cases[kind].height ? tstr_format("height='{}'",cases[kind].height) : tstr_new();
    tstr view = box ? tstr_format("viewBox='0 0 {} {}' preserveAspectRatio='{}'",2u*width,height,aspect) : tstr_new(),body = NULL,result = NULL;
    if (!w || !h || !view) goto cleanup;
    /* Numeric body oracles use only authored dimensions: x=R/16+32,
     * y=-H/2-256. They never call the math parser or infer a used viewport. */
    body = expected ? tstr_format("<g id='glyph3' fill='currentColor'><svg x='{}' y='{}' width='128' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></g>",(box ? 2u*width : width)/16.+32.,-(double)height/2.-256.) : tstr_dup("<g id='glyph2' fill='currentColor'><svg x='calc(6.25% + 32px)' y='calc(-50% - 256px)' width='128' height='128' viewBox='0 0 128 128'><rect width='128' height='128'/></svg></g>");
    if (body) result = reverse ? tstr_format("<svg xmlns='http://www.w3.org/2000/svg' {} {} {}>{}</svg>",view,h,w,body) : tstr_format("<svg xmlns='http://www.w3.org/2000/svg' {} {} {}>{}</svg>",w,h,view,body);
cleanup:
    tstr_free(w); tstr_free(h); tstr_free(view); tstr_free(body); return result;
}
static inline hb_blob_t *test_svg_root_math_font(unsigned kind,bool gzip,bool reverse) {
    tstr actual = test_svg_root_math_document(kind,false,reverse),expected = test_svg_root_math_document(kind,true,!reverse); hb_blob_t *result = actual && expected ? test_svg_pair_font(tstr_to_v(actual),tstr_to_v(expected),gzip) : NULL; tstr_free(actual); tstr_free(expected); return result;
}
#endif
