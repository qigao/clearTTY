#ifndef CLEARTTY_SVG_INITIAL_SIZE_FIXTURE_H
#define CLEARTTY_SVG_INITIAL_SIZE_FIXTURE_H
#include "svg_font_fixture.h"
#include "raster_fixture.h"

enum { TEST_SVG_INITIAL_ELLIPSES = 20u,TEST_SVG_INITIAL_IMAGES = 17u,
       TEST_SVG_INITIAL_SIZE_CASES = TEST_SVG_INITIAL_ELLIPSES+2u*TEST_SVG_INITIAL_IMAGES };

/* Authored4x2 opaque RGBA; no density/aspect metadata. The independent geometry
 * oracle knows the dimensions from these input bytes, never decoder output. */
static inline tstr test_svg_initial_png(void) {
    const uint8_t raw[] = {0,255,0,0,255,255,0,0,255,0,0,255,255,0,0,255,255,
                          0,0,255,0,255,0,255,0,255,255,255,0,255,255,255,0,255};
    uint8_t compressed[128]; uLongf count = sizeof(compressed);
    if (compress2(compressed,&count,raw,sizeof(raw),9) != Z_OK) return NULL;
    tstr result = tstr_new_len(NULL,57u+count); if (!result) return NULL;
    uint8_t *p = (uint8_t *)result; memset(p,0,57u+count); memcpy(p,test_raster_png,8u);
    test_raster_u32(p+8u,13u); memcpy(p+12u,"IHDR",4u);
    test_raster_u32(p+16u,4u); test_raster_u32(p+20u,2u); p[24] = 8u; p[25] = 6u; test_raster_crc(p+12u,13u);
    test_raster_u32(p+33u,(uint32_t)count); memcpy(p+37u,"IDAT",4u); memcpy(p+41u,compressed,count); test_raster_crc(p+37u,(unsigned)count);
    memcpy(p+49u+count,"IEND",4u); test_raster_crc(p+49u+count,0u); return result;
}
static inline tstr test_svg_initial_size_document(unsigned kind) {
    static const char *ellipses[][2] = {
        {"<ellipse cx='128' cy='-704' rx='64'/>","<circle cx='128' cy='-704' r='64'/>"},
        {"<ellipse cx='128' cy='-704' ry='32'/>","<circle cx='128' cy='-704' r='32'/>"},
        {"<ellipse cx='128' cy='-704' rx='6.25%'/>","<circle cx='128' cy='-704' r='64'/>"},
        {"<ellipse cx='128' cy='-704' ry='calc(3.125% + 32px)'/>","<circle cx='128' cy='-704' r='64'/>"},
        {"<svg x='64' y='-736' width='128' height='64' overflow='visible'><ellipse cx='64' cy='32' rx='50%'/></svg>","<circle cx='128' cy='-704' r='64'/>"},
        {"<svg x='64' y='-768' width='128' height='64'><ellipse cx='64' cy='32' ry='50%'/></svg>","<circle cx='128' cy='-736' r='32'/>"},
        {"<svg x='64' y='-768' width='128' height='64' viewBox='0 0 256 128'><ellipse cx='128' cy='64' ry='50%'/></svg>","<circle cx='128' cy='-736' r='32'/>"},
        {"<ellipse cx='128' cy='-704' style='rx:64px'/>","<circle cx='128' cy='-704' r='64'/>"},
        {"<ellipse cx='128' cy='-704' rx='0'/>",""},
        {"<ellipse cx='128' cy='-704'/>",""},
        {"<ellipse cx='128' cy='-704' rx='64' ry='0'/>",""},
        {"<ellipse cx='128' cy='-704' rx='64' ry='32' style='ry:initial'/>","<circle cx='128' cy='-704' r='64'/>"},
        {"<ellipse cx='128' cy='-704' rx='32' ry='64' style='rx:unset'/>","<circle cx='128' cy='-704' r='64'/>"},
        {"<g style='rx:32px'><ellipse cx='128' cy='-704' rx='inherit'/></g>","<circle cx='128' cy='-704' r='32'/>"},
        {"<g style='rx:64px;ry:64px'><ellipse cx='128' cy='-704'/></g>",""},
        {"<svg x='64' y='-768' width='128' height='64'><use href='#p'/><defs><ellipse id='p' cx='64' cy='32' ry='50%'/></defs></svg>","<circle cx='128' cy='-736' r='32'/>"},
        {"<rect x='64' y='-768' width='128' height='128' clip-path='url(#c)'/><clipPath id='c'><ellipse cx='128' cy='-704' rx='64'/></clipPath>","<rect x='64' y='-768' width='128' height='128' clip-path='url(#d)'/><clipPath id='d'><circle cx='128' cy='-704' r='64'/></clipPath>"},
        {"<rect x='64' y='-768' width='128' height='128' mask='url(#c)'/><mask id='c'><ellipse cx='128' cy='-704' ry='64' fill='white'/></mask>","<rect x='64' y='-768' width='128' height='128' mask='url(#d)'/><mask id='d'><circle cx='128' cy='-704' r='64' fill='white'/></mask>"},
        {"<ellipse cx='128' cy='-704' rx='32' fill='none' stroke='currentColor' stroke-width='32'/>","<circle cx='128' cy='-704' r='32' fill='none' stroke='currentColor' stroke-width='32'/>"},
        {"<ellipse cx='128' cy='-704' rx='64' style='ry:32px'/>","<ellipse cx='128' cy='-704' rx='64' ry='32'/>"}
    };
    if (kind < TEST_SVG_INITIAL_ELLIPSES)
        return tstr_format(TEST_SVG_BEGIN
            "<g id='glyph2' fill='currentColor'><rect x='32' y='-768' width='32' height='32'/>{}</g>"
            "<g id='glyph3' fill='currentColor'><rect x='32' y='-768' width='32' height='32'/>{}</g>" TEST_SVG_END,
            ellipses[kind][0],ellipses[kind][1]);
    unsigned image = (kind-TEST_SVG_INITIAL_ELLIPSES)/2u;
    bool jpeg = ((kind-TEST_SVG_INITIAL_ELLIPSES)&1u) != 0u;
    if (image >= TEST_SVG_INITIAL_IMAGES) return NULL;
    static const char *attributes[] = {"","width='128'","height='64'","width='12.5%'","height='6.25%'",
        "width='calc(6.25% + 64px)'","style='width:128px'","style='height:64px'","width='0'","height='0'",
        "width='128' height='64'","width='128' height='128' style='height:initial'","style='width:unset;height:64px'",
        "width='inherit'","width='50%'","width='50%'","width='auto' height='auto'"};
    unsigned width = jpeg ? 2u : 4u,height = 2u;
    if (image == 1u || image == 3u || image == 5u || image == 6u || image == 11u || image == 13u) { width = 128u; height = jpeg ? 128u : 64u; }
    else if (image == 2u || image == 4u || image == 7u || image == 12u) { width = jpeg ? 64u : 128u; height = 64u; }
    else if (image == 8u || image == 9u) width = height = 0u;
    else if (image == 10u) { width = 128u; height = 64u; }
    else if (image == 14u || image == 15u) { width = 64u; height = jpeg ? 64u : 32u; }
    tstr data = jpeg ? test_raster_jpeg(1u) : test_svg_initial_png(),uri = NULL,actual = NULL,reference = NULL,result = NULL;
    if (!data) goto cleanup;
    uri = test_raster_uri(tstr_to_v(data),jpeg,(image&1u) != 0u); if (!uri) goto cleanup;
    const char *position = image == 0u || image == 16u ? "transform='translate(64 -768) scale(32)'" : image >= 14u && image <= 15u ? "" : "x='64' y='-768'";
    actual = tstr_format("<image {} {} href='{}'/>",position,attributes[image],uri);
    reference = tstr_format("<image {} width='{}' height='{}' href='{}'/>",position,width,height,uri);
    if (!actual || !reference) goto cleanup;
    const char *begin = image == 13u ? "<g style='width:128px;height:32px'>" : image == 14u || image == 15u ? "<svg x='64' y='-768' width='128' height='64'>" : "";
    const char *end = image == 13u ? "</g>" : image == 14u || image == 15u ? "</svg>" : "";
    result = image == 15u ? tstr_format(TEST_SVG_BEGIN
        "<g id='glyph2' fill='currentColor'><rect x='32' y='-768' width='32' height='32'/>{}<use href='#p'/><defs><g id='p'>{}</g></defs>{}</g>"
        "<g id='glyph3' fill='currentColor'><rect x='32' y='-768' width='32' height='32'/>{}{}{}</g>" TEST_SVG_END,begin,actual,end,begin,reference,end) :
        tstr_format(TEST_SVG_BEGIN
        "<g id='glyph2' fill='currentColor'><rect x='32' y='-768' width='32' height='32'/>{}{}{}</g>"
        "<g id='glyph3' fill='currentColor'><rect x='32' y='-768' width='32' height='32'/>{}{}{}</g>" TEST_SVG_END,begin,actual,end,begin,reference,end);
cleanup:
    tstr_free(data); tstr_free(uri); tstr_free(actual); tstr_free(reference); return result;
}
#endif
