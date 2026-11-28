#ifndef CLEARTTY_SVG_JOIN_FIXTURE_H
#define CLEARTTY_SVG_JOIN_FIXTURE_H
#include "svg_font_fixture.h"
#include <core/fmt.h>

static const char *test_svg_join_limits[] = {"1","1.25","1.5","4"};
/* Stroke width128, corner128,-768, radius64. The clipping plane is
 * x+y=128-768-sqrt(2)*radius*limit. These polygons are independent of FT. */
static const char *test_svg_join_polygons[] = {
    "M64 -640V-794.509667991878L101.490332008122 -832H256V-704H192V-640Z",
    "M64 -640V-817.137084989848L78.862915010152 -832H256V-704H192V-640Z",
    "M64 -640V-832H256V-704H192V-640Z",
    "M64 -640V-832H256V-704H192V-640Z"
};
static const char *test_svg_join_transforms[] = {"translate(0 64)","matrix(-1 0 0 1 384 64)","matrix(1 0 .5 1 448 64)","matrix(2 0 0 1 0 64)","matrix(0 1 -1 0 -512 -832)"};
static inline tstr test_svg_join_document(unsigned limit,unsigned transform,unsigned paint,bool clipped) {
    const char *source = paint == 0u ? "#804020" : paint == 1u ? "currentColor" : "url(#p)",*reference = paint == 2u ? "url(#q)" : source;
    const char *effects = clipped ? "opacity='.5' clip-path='url(#c)' mask='url(#m)'" : "";
    return tstr_format(TEST_SVG_BEGIN "<path id='glyph2' d='M128 -640V-768H256' fill='none' stroke='{}' stroke-width='128' stroke-linejoin='miter-clip' stroke-miterlimit='{}' transform='{}' {}/><path id='glyph3' d='{}' fill='{}' transform='{}' {}/><defs><linearGradient id='p'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient><linearGradient id='q' gradientUnits='userSpaceOnUse' x1='128' y1='-768' x2='256' y2='-768'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient><clipPath id='c'><rect x='96' y='-832' width='256' height='256'/></clipPath><mask id='m' maskUnits='userSpaceOnUse' x='0' y='-1024' width='1024' height='1024'><rect x='0' y='-1024' width='1024' height='1024' fill='white' opacity='.5'/></mask></defs>" TEST_SVG_END,source,test_svg_join_limits[limit],test_svg_join_transforms[transform],effects,test_svg_join_polygons[limit],reference,test_svg_join_transforms[transform],effects);
}
#endif
