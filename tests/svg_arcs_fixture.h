#ifndef CLEARTTY_SVG_ARCS_FIXTURE_H
#define CLEARTTY_SVG_ARCS_FIXTURE_H
#include "svg_font_fixture.h"
#include <core/fmt.h>
#include <math.h>

typedef struct test_svg_arcs_point { double x,y; } test_svg_arcs_point;
/* The paired paths are exact degree elevations, independent of the production
 * derivative/intersection code. Separate analytic geometry/pixel tests verify
 * the join itself. Curvatures use a margin inside the strict outer-edge domain. */
static inline tstr test_svg_arcs_path(unsigned shape,bool cubic) {
    test_svg_arcs_point p[5] = {{64.,-520.},{184.,-640.},{304.,-640.},{304.,-520.},{184.,-400.}};
    if (shape) { p[0].y = -736.; p[4].x = 400.; }
    if (shape == 2u) p[4] = (test_svg_arcs_point){304.,-400.};
    if (shape == 3u) p[4] = (test_svg_arcs_point){184.,-640.+120.*sqrt(3.)};
    if (shape == 4u) { p[0].y = -640.+240./9.; p[3] = (test_svg_arcs_point){244.,-640.+60.*sqrt(3.)}; p[4] = (test_svg_arcs_point){184.+48.*sqrt(3.),-592.+120.*sqrt(3.)}; }
    tstr path;
    if (cubic) path = tstr_format("M{:.17g} {:.17g}C{:.17g} {:.17g} {:.17g} {:.17g} {:.17g} {:.17g}",p[0].x,p[0].y,p[0].x+2./3.*(p[1].x-p[0].x),p[0].y+2./3.*(p[1].y-p[0].y),p[2].x+2./3.*(p[1].x-p[2].x),p[2].y+2./3.*(p[1].y-p[2].y),p[2].x,p[2].y);
    else path = tstr_format("M{:.17g} {:.17g}Q{:.17g} {:.17g} {:.17g} {:.17g}",p[0].x,p[0].y,p[1].x,p[1].y,p[2].x,p[2].y);
    if (!path) return NULL;
    if (shape == 2u || shape == 3u) return tstr_append_format(path,"L{:.17g} {:.17g}",p[4].x,p[4].y);
    if (!cubic) return tstr_append_format(path,"Q{:.17g} {:.17g} {:.17g} {:.17g}",p[3].x,p[3].y,p[4].x,p[4].y);
    return tstr_append_format(path,"C{:.17g} {:.17g} {:.17g} {:.17g} {:.17g} {:.17g}",p[2].x+2./3.*(p[3].x-p[2].x),p[2].y+2./3.*(p[3].y-p[2].y),p[4].x+2./3.*(p[3].x-p[4].x),p[4].y+2./3.*(p[3].y-p[4].y),p[4].x,p[4].y);
}
static inline tstr test_svg_arcs_document(unsigned shape,unsigned transform,unsigned paint,bool clipped,unsigned limit,unsigned flags) {
    static const char *transforms[] = {"translate(0 0)","matrix(-1 0 0 1 608 0)","matrix(1 0 .25 1 160 0)"};
    static const char *options[] = {"","stroke-dasharray='240 96' stroke-linecap='round' pathLength='960'","stroke-linecap='square'","vector-effect='non-scaling-stroke'"};
    const char *color = paint == 0u ? "#804020" : paint == 1u ? "currentColor" : "url(#p)",*effects = clipped ? "opacity='.5' clip-path='url(#c)' mask='url(#m)'" : "";
    tstr q = test_svg_arcs_path(shape,false),c = test_svg_arcs_path(shape,true),xml = NULL;
    if (q && c) xml = tstr_format(TEST_SVG_BEGIN "<g id='glyph2' fill='none' stroke='{}' stroke-width='{}' stroke-linejoin='arcs' stroke-miterlimit='{}' transform='{}' {}><path d='{}' {}/></g><g id='glyph3' fill='none' stroke='{}' stroke-width='{}' stroke-linejoin='arcs' stroke-miterlimit='{}' transform='{}' {}><path d='{}' {}/></g><defs><linearGradient id='p' gradientUnits='userSpaceOnUse' x1='64' y1='-640' x2='448' y2='-640'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient><clipPath id='c'><rect x='128' y='-896' width='448' height='512'/></clipPath><mask id='m' maskUnits='userSpaceOnUse' x='0' y='-1024' width='1024' height='1024'><rect x='0' y='-1024' width='1024' height='1024' fill='white' opacity='.5'/></mask></defs>" TEST_SVG_END,color,flags == 3u ? 96u : 240u,limit,transforms[transform],effects,q,options[flags],color,flags == 3u ? 96u : 240u,limit,transforms[transform],effects,c,options[flags]);
    tstr_free(q); tstr_free(c); return xml;
}
#endif
