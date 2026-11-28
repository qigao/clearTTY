#ifndef CLEARTTY_TEST_SVG_CLIP_FIXTURE_H
#define CLEARTTY_TEST_SVG_CLIP_FIXTURE_H
#include "svg_font_fixture.h"
#include <core/fmt.h>

/* Independent single-outline regions. All sibling lists deliberately require
 * Boolean geometry, including opposite winding, overlapping curves and clips
 * on the child/definition. No reference is an alpha composite of the children. */
enum { TEST_SVG_CLIP_CASES = 13 };
static tstr test_svg_union_document(unsigned kind,unsigned transform,unsigned paint,bool masked,bool geometric_reference) {
    static const char *content[] = {
        "<rect x='16' y='16' width='16' height='64' fill='none' opacity='0'/><rect x='32' y='16' width='16' height='64' opacity='0'/>",
        "<rect x='16' y='16' width='32' height='96'/><path d='M16 16V112H48V16Z'/>",
        "<rect x='16' y='16' width='96' height='96'/><rect x='48' y='48' width='96' height='96'/>",
        "<path d='M16 16H112V112Z'/><path d='M16 16L112 112H16Z'/>",
        "<path clip-rule='evenodd' d='M16 16H240V240H16Z M80 80H176V176H80Z'/><rect x='112' y='112' width='32' height='32'/>",
        "<rect x='16' y='16' width='128' height='128' clip-path='url(#n)'/><rect x='80' y='80' width='96' height='96'/>",
        "<rect x='16' y='16' width='96' height='192'/><rect x='112' y='16' width='96' height='192'/>",
        "<use href='#u' x='16' y='16'/><use href='#u' x='48' y='48'/>",
        "<rect x='.0625' y='.0625' width='.375' height='.375'/><rect x='.1875' y='.1875' width='.375' height='.375'/>",
        "<rect width='48' height='96'/><rect x='48' width='48' height='96'/>",
        "<path d='M0 128Q64 0 128 128Z'/><path d='M64 128Q128 0 192 128Z'/>",
        "<path d='M0 128Q64 0 128 128Z'/><path d='M0 128C42.6666666666667 42.6666666666667 85.3333333333333 42.6666666666667 128 128Z'/>",
        "<rect x='16' y='16' width='32' height='96' clip-path='url(#n)'/><rect width='0' height='1'/>"
    };
    static const char *reference[] = {
        "M16 16H48V80H16Z", "M16 16H48V112H16Z", "M16 16H112V48H144V144H48V112H16Z",
        "M16 16H112V112H16Z", "M16 16H240V240H16Z M80 80H176V176H80Z M112 112H144V144H112Z",
        "M48 48H112V80H176V176H80V112H48Z", "M48 48H176V176H48Z", "M16 16H112V48H144V144H48V112H16Z",
        "M48 48H112V112H48Z", "M16 16H112V112H16Z", "M0 128Q48 32 96 80Q144 32 192 128Z",
        "M0 128Q64 0 128 128Z", "M16 16H48V112H16Z"
    };
    static const char *maps[] = {"translate(64 -768)","matrix(1 .25 -.25 1 128 -768)","matrix(-1 0 0 1 320 -768)"};
    const char *clip_attributes = kind == 6u ? "clip-path='url(#n)'" : kind == 8u ? "clipPathUnits='objectBoundingBox' clip-path='url(#n)'" : kind == 9u ? "transform='translate(16 16)'" : "";
    const char *nested = kind == 5u ? "<clipPath id='n'><rect x='48' y='48' width='64' height='64'/></clipPath>" : kind == 6u ? "<clipPath id='n'><rect x='48' y='48' width='128' height='128'/></clipPath>" : kind == 8u ? "<clipPath id='n' clipPathUnits='objectBoundingBox'><rect x='.25' y='.25' width='.5' height='.5'/></clipPath>" : kind == 12u ? "<clipPath id='n'><rect x='16' y='16' width='32' height='96'/></clipPath>" : "";
    const char *fill = paint == 0u ? "red" : paint == 1u ? "currentColor" : "url(#g)";
    return tstr_format(TEST_SVG_BEGIN
        "<g id='glyph2' transform='{}'><g clip-path='url(#c)' {}><rect width='256' height='256' fill='{}'/><rect width='256' height='256' fill='{}' opacity='.25'/></g></g>"
        "<g id='glyph3' transform='{}'><g clip-path='url(#r)' {}><rect width='256' height='256' fill='{}'/><rect width='256' height='256' fill='{}' opacity='.25'/></g></g>"
        "<defs><clipPath id='c' {}>{}</clipPath><clipPath id='r' clip-rule='evenodd'><path d='{}'/>{}</clipPath>{}"
        "<g transform='translate(9000)' clip-rule='evenodd'><rect id='u' width='96' height='96' clip-rule='nonzero'/></g>"
        "<linearGradient id='g' gradientUnits='userSpaceOnUse' x2='256'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient>"
        "<mask id='m' maskUnits='userSpaceOnUse' x='0' y='0' width='256' height='256' mask-type='alpha'><rect width='256' height='256' fill='white' opacity='.5'/></mask>"
        "</defs>" TEST_SVG_END,
        maps[transform],masked ? "opacity='.75' mask='url(#m)'" : "",fill,fill,
        maps[transform],masked ? "opacity='.75' mask='url(#m)'" : "",fill,fill,
        clip_attributes,content[kind],reference[kind],geometric_reference || kind == 4u || kind == 10u || kind == 11u ? "<rect width='0' height='1'/>" : "",nested);
}
#endif
