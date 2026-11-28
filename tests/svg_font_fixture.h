#ifndef CLEARTTY_SVG_FONT_FIXTURE_H
#define CLEARTTY_SVG_FONT_FIXTURE_H
#include <cmeta/compiler.h>
#include "sbix_overlay_fixture.h"
#include <core/tstr.h>
#include <zlib.h>

/* Authored vector geometry over the existing authored5-glyph SFNT. The sbix
 * table is removed; unchanged glyf/hmtx exercise representation selection. */
enum { TEST_SVG_VALID,TEST_SVG_VERSION,TEST_SVG_RESERVED,TEST_SVG_OFFSET,
    TEST_SVG_LENGTH,TEST_SVG_RANGE,TEST_SVG_OVERLAP,TEST_SVG_GZIP_CRC,
    TEST_SVG_GZIP_TRUNCATED,TEST_SVG_GZIP_TRAILING,TEST_SVG_SHARED,TEST_SVG_PARTIAL,TEST_SVG_SEPARATE };
static hb_blob_t *test_svg_font(vstr xml,bool gzip,unsigned last,unsigned fault) {
    hb_blob_t *base = test_sbix_overlay_font(TEST_SBIX_OVERLAY),*result = NULL;
    hb_face_t *source = NULL,*builder = NULL; tstr table = NULL,compressed = NULL;
    unsigned records = fault == TEST_SVG_SHARED || fault == TEST_SVG_PARTIAL || fault == TEST_SVG_OVERLAP || fault == TEST_SVG_SEPARATE ? 2u : 1u;
    unsigned header = 12u+records*12u;
    if (!base || xml.len > 2u*1024u*1024u) goto cleanup;
    if (gzip) {
        compressed = tstr_new_len(NULL,compressBound((uLong)xml.len)+32u); if (!compressed) goto cleanup;
        z_stream z = {0}; if (deflateInit2(&z,6,Z_DEFLATED,31,8,Z_DEFAULT_STRATEGY) != Z_OK) goto cleanup;
        z.next_in = (Bytef *)xml.data; z.avail_in = (uInt)xml.len; z.next_out = (Bytef *)compressed; z.avail_out = (uInt)tstr_len(compressed);
        int code = deflate(&z,Z_FINISH); unsigned length = (unsigned)z.total_out; (void)deflateEnd(&z);
        if (code != Z_STREAM_END) goto cleanup;
        xml = vstr_from_buf(compressed,length);
    }
    unsigned copies = fault == TEST_SVG_SEPARATE ? 2u : 1u;
    table = tstr_new_len(NULL,header+xml.len*copies+1u); if (!table) goto cleanup;
    memset(table,0,header+xml.len*copies+1u); uint8_t *p = (uint8_t *)table;
    test_bitmap_u32(p+2u,10u); test_bitmap_u16(p+10u,records);
    for (unsigned i = 0; i < records; ++i) {
        uint8_t *r = p+12u+i*12u; test_bitmap_u16(r,2u+i); test_bitmap_u16(r+2u,records == 1u ? last : 2u+i);
        test_bitmap_u32(r+4u,header-10u+(copies == 2u ? i*(unsigned)xml.len : 0u)); test_bitmap_u32(r+8u,(unsigned)xml.len);
    }
    for (unsigned i = 0; i < copies; ++i) memcpy(p+header+i*xml.len,xml.data,xml.len);
    unsigned length = (unsigned)(header+xml.len*copies);
    if (fault == TEST_SVG_VERSION) test_bitmap_u16(p,1u);
    if (fault == TEST_SVG_RESERVED) p[9] = 1u;
    if (fault == TEST_SVG_OFFSET) test_bitmap_u32(p+16u,2u);
    if (fault == TEST_SVG_LENGTH) test_bitmap_u32(p+20u,(unsigned)xml.len+1u);
    if (fault == TEST_SVG_RANGE) test_bitmap_u16(p+14u,5u);
    if (fault == TEST_SVG_OVERLAP) test_bitmap_u16(p+24u,2u);
    if (fault == TEST_SVG_PARTIAL) { test_bitmap_u32(p+28u,header-9u); test_bitmap_u32(p+32u,(unsigned)xml.len-1u); }
    if (fault == TEST_SVG_GZIP_CRC && xml.len > 8u) p[length-8u] ^= 1u;
    if (fault == TEST_SVG_GZIP_TRUNCATED) { --length; test_bitmap_u32(p+20u,(unsigned)xml.len-1u); }
    if (fault == TEST_SVG_GZIP_TRAILING) { ++length; test_bitmap_u32(p+20u,(unsigned)xml.len+1u); }
    source = hb_face_create(base,0); builder = hb_face_builder_create(); hb_tag_t tags[64]; unsigned count = 64;
    if (hb_face_get_table_tags(source,0,&count,tags) > 64u) goto cleanup;
    for (unsigned i = 0; i < count; ++i) {
        if (tags[i] == HB_TAG('s','b','i','x')) continue;
        hb_blob_t *b = hb_face_reference_table(source,tags[i]); bool ok = hb_face_builder_add_table(builder,tags[i],b); hb_blob_destroy(b); if (!ok) goto cleanup;
    }
    if (!test_bitmap_table(builder,HB_TAG('S','V','G',' '),table,length)) goto cleanup;
    result = hb_face_reference_blob(builder); if (!hb_blob_get_length(result)) { hb_blob_destroy(result); result = NULL; }
cleanup:
    tstr_free(table); tstr_free(compressed); if (builder) hb_face_destroy(builder); if (source) hb_face_destroy(source); if (base) hb_blob_destroy(base); return result;
}
/* Pair independently authored root documents at glyph2/glyph3. Reuse the same
 * original SFNT and codecs, then join their intact encoded SVG payloads. */
static inline hb_blob_t *test_svg_pair_font(vstr actual,vstr expected,bool gzip) {
    hb_blob_t *base[2] = {test_svg_font(actual,gzip,2u,0u),NULL},*tables[2] = {0},*result = NULL;
    hb_face_t *source[2] = {0},*builder = NULL; tstr table = NULL;
    base[1] = test_svg_font(expected,gzip,3u,0u); if (!base[0] || !base[1]) goto cleanup;
    unsigned length[2]; const char *bytes[2];
    for (unsigned i = 0u; i < 2u; ++i) { source[i] = hb_face_create(base[i],0u); tables[i] = hb_face_reference_table(source[i],HB_TAG('S','V','G',' ')); bytes[i] = hb_blob_get_data(tables[i],&length[i]); if (length[i] < 24u) goto cleanup; length[i] -= 24u; }
    size_t total = 36u+(size_t)length[0]+length[1]; if (total > UINT32_MAX) goto cleanup;
    table = tstr_new_len(NULL,total); if (!table) goto cleanup; memset(table,0,36u); uint8_t *p = (uint8_t *)table; test_bitmap_u32(p+2u,10u); test_bitmap_u16(p+10u,2u);
    unsigned at = 36u;
    for (unsigned i = 0u; i < 2u; ++i) { uint8_t *r = p+12u+i*12u; test_bitmap_u16(r,(uint16_t)(2u+i)); test_bitmap_u16(r+2u,(uint16_t)(2u+i)); test_bitmap_u32(r+4u,at-10u); test_bitmap_u32(r+8u,length[i]); memcpy(table+at,bytes[i]+24u,length[i]); at += length[i]; }
    builder = hb_face_builder_create(); hb_tag_t tags[64]; unsigned count = 64u; if (hb_face_get_table_tags(source[0],0u,&count,tags) > 64u) goto cleanup;
    for (unsigned i = 0u; i < count; ++i) { if (tags[i] == HB_TAG('S','V','G',' ')) continue; hb_blob_t *b = hb_face_reference_table(source[0],tags[i]); bool ok = hb_face_builder_add_table(builder,tags[i],b); hb_blob_destroy(b); if (!ok) goto cleanup; }
    if (!test_bitmap_table(builder,HB_TAG('S','V','G',' '),table,(unsigned)total)) goto cleanup;
    result = hb_face_reference_blob(builder); if (!hb_blob_get_length(result)) { hb_blob_destroy(result); result = NULL; }
cleanup:
    tstr_free(table); if (builder) hb_face_destroy(builder); for (unsigned i = 0u; i < 2u; ++i) { if (tables[i]) hb_blob_destroy(tables[i]); if (source[i]) hb_face_destroy(source[i]); if (base[i]) hb_blob_destroy(base[i]); } return result;
}

enum { TEST_SVG_CPAL_V0,TEST_SVG_CPAL_V1,TEST_SVG_CPAL_V1_NO_METADATA,TEST_SVG_CPAL_MAX,
    TEST_SVG_CPAL_EMPTY,TEST_SVG_CPAL_SHORT,TEST_SVG_CPAL_VERSION,TEST_SVG_CPAL_NO_ENTRIES,
    TEST_SVG_CPAL_NO_PALETTES,TEST_SVG_CPAL_NO_RECORDS,TEST_SVG_CPAL_HEADER,
    TEST_SVG_CPAL_COLORS_OFFSET,TEST_SVG_CPAL_COLORS_LENGTH,TEST_SVG_CPAL_PALETTE_RANGE,
    TEST_SVG_CPAL_OTHER_RANGE,TEST_SVG_CPAL_TYPES_OFFSET,TEST_SVG_CPAL_TYPES_LENGTH,
    TEST_SVG_CPAL_RESERVED,TEST_SVG_CPAL_LABELS_OFFSET,TEST_SVG_CPAL_LABELS_LENGTH,
    TEST_SVG_CPAL_ENTRY_OFFSET,TEST_SVG_CPAL_ENTRY_LENGTH,TEST_SVG_CPAL_FAULTS };
/* Palette0 starts at record1; palette1 starts at0, sharing two records. Orange
 * alpha128, opaque blue and transparent black are authored straight BGRA facts. */
static inline hb_blob_t *test_svg_palette_font(vstr xml,bool gzip,unsigned last,unsigned svg_fault,unsigned kind) {
    hb_blob_t *base = test_svg_font(xml,gzip,last,svg_fault),*result = NULL;
    hb_face_t *source = NULL,*builder = NULL; uint8_t cpal[62] = {0},*table = cpal; tstr large = NULL;
    bool version1 = kind != TEST_SVG_CPAL_V0; unsigned header = version1 ? 28u : 16u,length = version1 ? 62u : 32u;
    if (!base) goto cleanup;
    test_bitmap_u16(cpal,version1 ? 1u : 0u); test_bitmap_u16(cpal+2u,3u); test_bitmap_u16(cpal+4u,2u); test_bitmap_u16(cpal+6u,4u);
    test_bitmap_u32(cpal+8u,header); test_bitmap_u16(cpal+12u,1u);
    const uint8_t colors[] = {0,255,0,255,0,128,255,128,255,0,0,255,0,0,0,0}; memcpy(cpal+header,colors,sizeof(colors));
    if (version1) {
        test_bitmap_u32(cpal+16u,44u); test_bitmap_u32(cpal+20u,52u); test_bitmap_u32(cpal+24u,56u);
        test_bitmap_u32(cpal+44u,1u); test_bitmap_u32(cpal+48u,2u); test_bitmap_u16(cpal+52u,UINT16_MAX); test_bitmap_u16(cpal+56u,UINT16_MAX); test_bitmap_u16(cpal+60u,1u);
    }
    switch (kind) {
    case TEST_SVG_CPAL_V1_NO_METADATA: memset(cpal+16u,0,12u); length = 44u; break;
    case TEST_SVG_CPAL_EMPTY: length = 0u; break;
    case TEST_SVG_CPAL_SHORT: length = 11u; break;
    case TEST_SVG_CPAL_VERSION: test_bitmap_u16(cpal,2u); break;
    case TEST_SVG_CPAL_NO_ENTRIES: test_bitmap_u16(cpal+2u,0u); break;
    case TEST_SVG_CPAL_NO_PALETTES: test_bitmap_u16(cpal+4u,0u); break;
    case TEST_SVG_CPAL_NO_RECORDS: test_bitmap_u16(cpal+6u,0u); break;
    case TEST_SVG_CPAL_HEADER: length = 27u; break;
    case TEST_SVG_CPAL_COLORS_OFFSET: test_bitmap_u32(cpal+8u,27u); break;
    case TEST_SVG_CPAL_COLORS_LENGTH: test_bitmap_u32(cpal+8u,UINT32_MAX); break;
    case TEST_SVG_CPAL_PALETTE_RANGE: test_bitmap_u16(cpal+12u,2u); break;
    case TEST_SVG_CPAL_OTHER_RANGE: test_bitmap_u16(cpal+14u,UINT16_MAX); break;
    case TEST_SVG_CPAL_TYPES_OFFSET: test_bitmap_u32(cpal+16u,27u); break;
    case TEST_SVG_CPAL_TYPES_LENGTH: test_bitmap_u32(cpal+16u,55u); break;
    case TEST_SVG_CPAL_RESERVED: test_bitmap_u32(cpal+48u,UINT32_C(0x80000000)); break;
    case TEST_SVG_CPAL_LABELS_OFFSET: test_bitmap_u32(cpal+20u,27u); break;
    case TEST_SVG_CPAL_LABELS_LENGTH: test_bitmap_u32(cpal+20u,59u); break;
    case TEST_SVG_CPAL_ENTRY_OFFSET: test_bitmap_u32(cpal+24u,27u); break;
    case TEST_SVG_CPAL_ENTRY_LENGTH: test_bitmap_u32(cpal+24u,57u); break;
    default: break;
    }
    if (kind == TEST_SVG_CPAL_MAX) {
        length = 14u+4u*UINT16_MAX; large = tstr_new_len(NULL,length); if (!large) goto cleanup; table = (uint8_t *)large; memset(table,0,length);
        test_bitmap_u16(table+2u,UINT16_MAX); test_bitmap_u16(table+4u,1u); test_bitmap_u16(table+6u,UINT16_MAX); test_bitmap_u32(table+8u,14u);
        table[length-4u] = 255u; table[length-1u] = 255u;
    }
    source = hb_face_create(base,0); builder = hb_face_builder_create(); hb_tag_t tags[64]; unsigned count = 64u;
    if (hb_face_get_table_tags(source,0,&count,tags) > 64u) goto cleanup;
    for (unsigned i = 0; i < count; ++i) {
        hb_blob_t *b = hb_face_reference_table(source,tags[i]); bool ok = hb_face_builder_add_table(builder,tags[i],b); hb_blob_destroy(b); if (!ok) goto cleanup;
    }
    if (!test_bitmap_table(builder,HB_TAG('C','P','A','L'),table,length)) goto cleanup;
    result = hb_face_reference_blob(builder); if (!hb_blob_get_length(result)) { hb_blob_destroy(result); result = NULL; }
cleanup:
    tstr_free(large); if (builder) hb_face_destroy(builder); if (source) hb_face_destroy(source); if (base) hb_blob_destroy(base); return result;
}
#define TEST_SVG_BEGIN "<svg xmlns='http://www.w3.org/2000/svg'>"
#define TEST_SVG_RECT "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='#804020'/>"
#define TEST_SVG_END "</svg>"
static inline const char *test_svg_frame_document(unsigned kind,bool reference) {
    static const char *documents[4][2] = {
        {TEST_SVG_BEGIN "<svg id='glyph2' x='64' y='-768' width='128' height='128' viewBox='0 0 64 64' fill='var(--color0)' opacity='.5'><rect width='64' height='64'/></svg>" TEST_SVG_END,
         TEST_SVG_BEGIN "<use id='glyph2' href='#s' x='64' y='-768' width='128' height='128' fill='var(--color0)' opacity='.5'/><symbol id='s' viewBox='0 0 64 64'><rect width='64' height='64'/></symbol>" TEST_SVG_END},
        {TEST_SVG_BEGIN "<svg id='glyph2' x='64' y='-768' width='128' height='128' viewBox='0 0 64 64' opacity='.5'><rect width='64' height='64' fill='url(#p)'/></svg><linearGradient id='p' gradientUnits='userSpaceOnUse' x2='100%'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient>" TEST_SVG_END,
         TEST_SVG_BEGIN "<use id='glyph2' href='#s' x='64' y='-768' width='128' height='128' opacity='.5'/><symbol id='s' viewBox='0 0 64 64'><rect width='64' height='64' fill='url(#p)'/></symbol><linearGradient id='p' gradientUnits='userSpaceOnUse' x2='100%'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient>" TEST_SVG_END},
        {TEST_SVG_BEGIN "<use id='glyph2' href='#s' x='64' y='-768' width='128' height='128' fill='url(#p)' opacity='.5'/><defs><svg id='s' viewBox='0 0 64 64'><rect width='64' height='64' fill='context-fill'/></svg></defs><linearGradient id='p' gradientUnits='userSpaceOnUse' x2='12.5%'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient>" TEST_SVG_END,
         TEST_SVG_BEGIN "<use id='glyph2' href='#s' x='64' y='-768' width='128' height='128' fill='url(#p)' opacity='.5'/><symbol id='s' viewBox='0 0 64 64'><rect width='64' height='64' fill='context-fill'/></symbol><linearGradient id='p' gradientUnits='userSpaceOnUse' x2='12.5%'><stop stop-color='red'/><stop offset='1' stop-color='currentColor'/></linearGradient>" TEST_SVG_END},
        {TEST_SVG_BEGIN "<svg id='glyph2' transform='matrix(0 1 -1 0 192 -768)' width='128' height='128' fill='currentColor' opacity='.5'><rect x='-64' width='256' height='128'/></svg>" TEST_SVG_END,
         TEST_SVG_BEGIN "<use id='glyph2' href='#s' transform='matrix(0 1 -1 0 192 -768)' width='128' height='128' fill='currentColor' opacity='.5'/><symbol id='s'><rect x='-64' width='256' height='128'/></symbol>" TEST_SVG_END}
    };
    return documents[kind][reference ? 1u : 0u];
}
static inline const char *test_svg_palette_document(unsigned kind,bool reference) {
    static const char *documents[3][2] = {
        {TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='var(--color0)' opacity='.5'/>" TEST_SVG_END,
         TEST_SVG_BEGIN "<use id='glyph2' href='#p' fill='var(--color0)' opacity='.5'/><defs><rect id='p' x='64' y='-768' width='128' height='128'/></defs>" TEST_SVG_END},
        {TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#g)' opacity='.5'/><linearGradient id='g'><stop stop-color='var(--color0)'/><stop offset='1' stop-color='currentColor'/></linearGradient>" TEST_SVG_END,
         TEST_SVG_BEGIN "<use id='glyph2' href='#p' fill='url(#g)' opacity='.5'/><defs><rect id='p' x='64' y='-768' width='128' height='128'/><linearGradient id='g' href='#base'/><linearGradient id='base'><stop stop-color='var(--color0)'/><stop offset='1' stop-color='currentColor'/></linearGradient></defs>" TEST_SVG_END},
        {TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' fill='url(#g)' opacity='.5'/><linearGradient id='g'><stop stop-color='var(--color0)'/><stop offset='1' stop-color='var(--color2)'/></linearGradient>" TEST_SVG_END,
         TEST_SVG_BEGIN "<use id='glyph2' href='#p' fill='url(#g)' opacity='.5'/><defs><rect id='p' x='64' y='-768' width='128' height='128'/><linearGradient id='g' href='#base'/><linearGradient id='base'><stop stop-color='var(--color0)'/><stop offset='1' stop-color='var(--color2)'/></linearGradient></defs>" TEST_SVG_END}
    };
    return documents[kind][reference ? 1u : 0u];
}
#define TEST_SVG_CLIP_GROUP(ink) "<g id='glyph2' fill='" ink "' opacity='.5' clip-path='url(#c)'><rect x='64' y='-768' width='256' height='128'/><rect x='64' y='-768' width='256' height='128'/></g>"
#define TEST_SVG_CLIP_DIRECT "<defs><clipPath id='c'><rect x='64' y='-768' width='96' height='128' fill='none' opacity='0'/></clipPath></defs>"
#define TEST_SVG_CLIP_USE "<defs><clipPath id='c'><use href='#mask'/></clipPath><rect id='mask' x='64' y='-768' width='96' height='128' fill='none' opacity='0'/></defs>"
CMETA_LOCAL const char *test_svg_clip_document(bool foreground,bool reference) {
    static const char *documents[2][2] = {
        {TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("red") TEST_SVG_CLIP_DIRECT TEST_SVG_END,
         TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("red") TEST_SVG_CLIP_USE TEST_SVG_END},
        {TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("currentColor") TEST_SVG_CLIP_DIRECT TEST_SVG_END,
         TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("currentColor") TEST_SVG_CLIP_USE TEST_SVG_END}};
    return documents[foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_BOX_DIRECT "<defs><clipPath id='c' clipPathUnits='objectBoundingBox'><rect width='.375' height='1' fill='none' opacity='0'/></clipPath></defs>"
#define TEST_SVG_BOX_USE "<defs><clipPath id='c' clipPathUnits='objectBoundingBox'><use href='#mask'/></clipPath><rect id='mask' width='.375' height='1' fill='none' opacity='0'/></defs>"
CMETA_LOCAL const char *test_svg_box_document(bool foreground,bool reference) {
    static const char *documents[2][2] = {
        {TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("red") TEST_SVG_BOX_DIRECT TEST_SVG_END,
         TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("red") TEST_SVG_BOX_USE TEST_SVG_END},
        {TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("currentColor") TEST_SVG_BOX_DIRECT TEST_SVG_END,
         TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("currentColor") TEST_SVG_BOX_USE TEST_SVG_END}};
    return documents[foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_LINEAR_SHAPE "<g id='glyph2' opacity='.5'><rect x='64' y='-768' width='128' height='128' fill='url(#paint)'/></g>"
#define TEST_SVG_LINEAR_FIXED "<stop offset='0' stop-color='red'/><stop offset='1' stop-color='blue'/>"
#define TEST_SVG_LINEAR_CURRENT "<stop offset='0' stop-color='currentColor' stop-opacity='0'/><stop offset='1' stop-color='currentColor'/>"
#define TEST_SVG_LINEAR_OBJECT(stops) "<defs><linearGradient id='paint'>" stops "</linearGradient></defs>"
#define TEST_SVG_LINEAR_USER(stops) "<defs><linearGradient id='paint' gradientUnits='userSpaceOnUse' gradientTransform='translate(64 -768)' x2='128'>" stops "</linearGradient></defs>"
CMETA_LOCAL const char *test_svg_linear_document(bool foreground,bool user) {
    static const char *documents[2][2] = {
        {TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_LINEAR_OBJECT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
         TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_LINEAR_USER(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
        {TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_LINEAR_OBJECT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
         TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_LINEAR_USER(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}};
    return documents[foreground ? 1u : 0u][user ? 1u : 0u];
}
#define TEST_SVG_RADIAL_OBJECT(stops) "<defs><radialGradient id='paint' cx='.25' cy='.25' r='1'>" stops "</radialGradient></defs>"
#define TEST_SVG_RADIAL_USER(stops) "<defs><radialGradient id='paint' gradientUnits='userSpaceOnUse' cx='96' cy='-736' r='128'>" stops "</radialGradient></defs>"
CMETA_LOCAL const char *test_svg_radial_document(bool foreground,bool user) {
    static const char *documents[2][2] = {
        {TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_RADIAL_OBJECT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
         TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_RADIAL_USER(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
        {TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_RADIAL_OBJECT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
         TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_RADIAL_USER(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}};
    return documents[foreground ? 1u : 0u][user ? 1u : 0u];
}
#define TEST_SVG_TEMPLATE_LINEAR_OBJECT(stops) "<defs><linearGradient id='paint' href='#bridge'/><radialGradient id='bridge' href='#base'/><linearGradient id='base' x2='100%'>" stops "</linearGradient></defs>"
#define TEST_SVG_TEMPLATE_LINEAR_USER(stops) "<defs><linearGradient id='paint' href='#bridge'/><radialGradient id='bridge' href='#base'/><linearGradient id='base' gradientUnits='userSpaceOnUse' gradientTransform='translate(64 -768)' x2='128'>" stops "</linearGradient></defs>"
#define TEST_SVG_TEMPLATE_RADIAL_OBJECT(stops) "<defs><radialGradient id='paint' href='#bridge'/><linearGradient id='bridge' href='#base'/><radialGradient id='base' cx='.25' cy='.25' r='1'>" stops "</radialGradient></defs>"
#define TEST_SVG_TEMPLATE_RADIAL_USER(stops) "<defs><radialGradient id='paint' href='#bridge'/><linearGradient id='bridge' href='#base'/><radialGradient id='base' gradientUnits='userSpaceOnUse' cx='96' cy='-736' r='128'>" stops "</radialGradient></defs>"
CMETA_LOCAL const char *test_svg_template_document(bool radial,bool foreground,bool user) {
    static const char *documents[2][2][2] = {
        {{TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_TEMPLATE_LINEAR_OBJECT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_TEMPLATE_LINEAR_USER(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_TEMPLATE_LINEAR_OBJECT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_TEMPLATE_LINEAR_USER(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}},
        {{TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_TEMPLATE_RADIAL_OBJECT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_TEMPLATE_RADIAL_USER(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_TEMPLATE_RADIAL_OBJECT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_LINEAR_SHAPE TEST_SVG_TEMPLATE_RADIAL_USER(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}}};
    return documents[radial ? 1u : 0u][foreground ? 1u : 0u][user ? 1u : 0u];
}
#define TEST_SVG_NESTED_USER_DIRECT "<defs><clipPath id='c' transform='translate(64 -768)' clip-path='url(#n)' opacity='0'><rect width='256' height='128' fill='none'/></clipPath><clipPath id='n'><rect width='96' height='128'/></clipPath></defs>"
#define TEST_SVG_NESTED_USER_USE "<defs><clipPath id='c'><use href='#mask' x='64' y='-768' clip-path='url(#n)'/></clipPath><rect id='mask' width='256' height='128' clip-path='url(#leaf)'/><clipPath id='n'><rect width='96' height='128'/></clipPath><clipPath id='leaf' clipPathUnits='objectBoundingBox'><rect width='1' height='1'/></clipPath></defs>"
#define TEST_SVG_NESTED_BOX_DIRECT "<defs><clipPath id='c' clipPathUnits='objectBoundingBox' clip-path='url(#n)'><rect width='1' height='1'/></clipPath><clipPath id='n' clipPathUnits='objectBoundingBox'><rect width='.375' height='1'/></clipPath></defs>"
#define TEST_SVG_NESTED_BOX_USE "<defs><clipPath id='c' clipPathUnits='objectBoundingBox'><use href='#mask' clip-path='url(#n)'/></clipPath><rect id='mask' width='1' height='1'/><clipPath id='n' clipPathUnits='objectBoundingBox'><rect width='.375' height='1'/></clipPath></defs>"
CMETA_LOCAL const char *test_svg_nested_clip_document(bool object,bool foreground,bool reference) {
    static const char *documents[2][2][2] = {
        {{TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("red") TEST_SVG_NESTED_USER_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("red") TEST_SVG_NESTED_USER_USE TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("currentColor") TEST_SVG_NESTED_USER_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("currentColor") TEST_SVG_NESTED_USER_USE TEST_SVG_END}},
        {{TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("red") TEST_SVG_NESTED_BOX_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("red") TEST_SVG_NESTED_BOX_USE TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("currentColor") TEST_SVG_NESTED_BOX_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_CLIP_GROUP("currentColor") TEST_SVG_NESTED_BOX_USE TEST_SVG_END}}};
    return documents[object ? 1u : 0u][foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_STROKE_GROUP(ink) "<g id='glyph2' stroke='" ink "' stroke-width='128' opacity='.5'>"
#define TEST_SVG_STROKE_DIRECT "<path d='M64 -704H160'/></g>"
#define TEST_SVG_STROKE_USE "<use href='#piece'/></g><defs><path id='piece' d='M64 -704H160'/></defs>"
#define TEST_SVG_STROKE_GRADIENT(stops) "<linearGradient id='paint' gradientUnits='userSpaceOnUse' x1='64' x2='192'>" stops "</linearGradient>"
CMETA_LOCAL const char *test_svg_stroke_document(bool gradient,bool foreground,bool reference) {
    static const char *documents[2][2][2] = {
        {{TEST_SVG_BEGIN TEST_SVG_STROKE_GROUP("red") TEST_SVG_STROKE_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_STROKE_GROUP("red") TEST_SVG_STROKE_USE TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_STROKE_GROUP("currentColor") TEST_SVG_STROKE_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_STROKE_GROUP("currentColor") TEST_SVG_STROKE_USE TEST_SVG_END}},
        {{TEST_SVG_BEGIN TEST_SVG_STROKE_GROUP("url(#paint)") TEST_SVG_STROKE_DIRECT TEST_SVG_STROKE_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_STROKE_GROUP("url(#paint)") TEST_SVG_STROKE_USE TEST_SVG_STROKE_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_STROKE_GROUP("url(#paint)") TEST_SVG_STROKE_DIRECT TEST_SVG_STROKE_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_STROKE_GROUP("url(#paint)") TEST_SVG_STROKE_USE TEST_SVG_STROKE_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}}};
    return documents[gradient ? 1u : 0u][foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_DASH_GROUP(ink) "<g id='glyph2' stroke='" ink "' stroke-width='128' stroke-dasharray='64 64' opacity='.5'>"
#define TEST_SVG_DASH_DIRECT "<path d='M64 -704H320'/></g>"
#define TEST_SVG_DASH_USE "<use href='#piece'/></g><defs><path id='piece' d='M64 -704H320'/></defs>"
#define TEST_SVG_DASH_GRADIENT(stops) "<linearGradient id='paint' gradientUnits='userSpaceOnUse' x1='64' x2='320'>" stops "</linearGradient>"
CMETA_LOCAL const char *test_svg_dash_document(bool gradient,bool foreground,bool reference) {
    static const char *documents[2][2][2] = {
        {{TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("red") TEST_SVG_DASH_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("red") TEST_SVG_DASH_USE TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("currentColor") TEST_SVG_DASH_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("currentColor") TEST_SVG_DASH_USE TEST_SVG_END}},
        {{TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("url(#paint)") TEST_SVG_DASH_DIRECT TEST_SVG_DASH_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("url(#paint)") TEST_SVG_DASH_USE TEST_SVG_DASH_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("url(#paint)") TEST_SVG_DASH_DIRECT TEST_SVG_DASH_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("url(#paint)") TEST_SVG_DASH_USE TEST_SVG_DASH_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}}};
    return documents[gradient ? 1u : 0u][foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_ZERO_DASH_GROUP(ink) "<g id='glyph2' stroke='" ink "' stroke-width='128' stroke-dasharray='1 6.25%' stroke-dashoffset='2' opacity='.5'>"
#define TEST_SVG_ZERO_DASH_DIRECT "<path d='M64 -704H256' pathLength='0'/></g>"
#define TEST_SVG_ZERO_DASH_USE "<use href='#piece'/></g><defs><path id='piece' d='M64 -704H256' pathLength='0'/></defs>"
CMETA_LOCAL const char *test_svg_zero_dash_document(bool gradient,bool foreground,bool reference) {
    static const char *documents[2][2][2] = {
        {{TEST_SVG_BEGIN TEST_SVG_ZERO_DASH_GROUP("red") TEST_SVG_ZERO_DASH_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_ZERO_DASH_GROUP("red") TEST_SVG_ZERO_DASH_USE TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_ZERO_DASH_GROUP("currentColor") TEST_SVG_ZERO_DASH_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_ZERO_DASH_GROUP("currentColor") TEST_SVG_ZERO_DASH_USE TEST_SVG_END}},
        {{TEST_SVG_BEGIN TEST_SVG_ZERO_DASH_GROUP("url(#paint)") TEST_SVG_ZERO_DASH_DIRECT TEST_SVG_DASH_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_ZERO_DASH_GROUP("url(#paint)") TEST_SVG_ZERO_DASH_USE TEST_SVG_DASH_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_ZERO_DASH_GROUP("url(#paint)") TEST_SVG_ZERO_DASH_DIRECT TEST_SVG_DASH_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_ZERO_DASH_GROUP("url(#paint)") TEST_SVG_ZERO_DASH_USE TEST_SVG_DASH_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}}};
    return documents[gradient ? 1u : 0u][foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_ORDER_GROUP(fill,stroke,order) "<g id='glyph2' fill='" fill "' stroke='" stroke "' stroke-width='128' fill-opacity='.5' stroke-opacity='.25' opacity='.5' paint-order='" order "'>"
#define TEST_SVG_ORDER_DIRECT "<rect x='128' y='-704' width='128' height='128'/></g>"
#define TEST_SVG_ORDER_USE "<use href='#piece'/></g><defs><rect id='piece' x='128' y='-704' width='128' height='128'/></defs>"
CMETA_LOCAL const char *test_svg_order_document(bool stroke_first,bool foreground,bool reference) {
    static const char *documents[2][2][2] = {
        {{TEST_SVG_BEGIN TEST_SVG_ORDER_GROUP("red","blue","normal") TEST_SVG_ORDER_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_ORDER_GROUP("red","blue","normal") TEST_SVG_ORDER_USE TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_ORDER_GROUP("currentColor","currentColor","normal") TEST_SVG_ORDER_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_ORDER_GROUP("currentColor","currentColor","normal") TEST_SVG_ORDER_USE TEST_SVG_END}},
        {{TEST_SVG_BEGIN TEST_SVG_ORDER_GROUP("red","blue","stroke") TEST_SVG_ORDER_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_ORDER_GROUP("red","blue","stroke") TEST_SVG_ORDER_USE TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_ORDER_GROUP("currentColor","currentColor","stroke") TEST_SVG_ORDER_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_ORDER_GROUP("currentColor","currentColor","stroke") TEST_SVG_ORDER_USE TEST_SVG_END}}};
    return documents[stroke_first ? 1u : 0u][foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_VECTOR_DIRECT "<path d='M0 0H96' vector-effect='non-scaling-stroke' transform='matrix(2 0 0 3 64 -704)'/></g>"
#define TEST_SVG_VECTOR_USE "<use href='#piece' transform='matrix(2 0 0 3 64 -704)'/></g><defs><path id='piece' d='M0 0H96' vector-effect='non-scaling-stroke'/></defs>"
#define TEST_SVG_VECTOR_GRADIENT(stops) "<linearGradient id='paint' gradientUnits='userSpaceOnUse' x1='0' x2='128'>" stops "</linearGradient>"
CMETA_LOCAL const char *test_svg_vector_document(bool gradient,bool foreground,bool reference) {
    static const char *documents[2][2][2] = {
        {{TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("red") TEST_SVG_VECTOR_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("red") TEST_SVG_VECTOR_USE TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("currentColor") TEST_SVG_VECTOR_DIRECT TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("currentColor") TEST_SVG_VECTOR_USE TEST_SVG_END}},
        {{TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("url(#paint)") TEST_SVG_VECTOR_DIRECT TEST_SVG_VECTOR_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("url(#paint)") TEST_SVG_VECTOR_USE TEST_SVG_VECTOR_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("url(#paint)") TEST_SVG_VECTOR_DIRECT TEST_SVG_VECTOR_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_DASH_GROUP("url(#paint)") TEST_SVG_VECTOR_USE TEST_SVG_VECTOR_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}}};
    return documents[gradient ? 1u : 0u][foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_MARKER_GROUP "<g id='glyph2' opacity='.5'>"
#define TEST_SVG_MARKER_DIRECT "<path d='M64 -768H192' fill='none' marker-start='url(#m)' marker-end='url(#m)'/></g>"
#define TEST_SVG_MARKER_USE "<use href='#piece' fill='none' marker-start='url(#m)' marker-end='url(#m)'/></g><defs><path id='piece' d='M64 -768H192'/></defs>"
#define TEST_SVG_MARKER_DEFINITION(ink) "<defs><marker id='m' markerUnits='userSpaceOnUse' markerWidth='64' markerHeight='128' fill='" ink "'><rect width='64' height='128'/></marker></defs>"
#define TEST_SVG_MARKER_GRADIENT(stops) "<linearGradient id='paint' gradientUnits='userSpaceOnUse' x1='0' x2='100%'>" stops "</linearGradient>"
CMETA_LOCAL const char *test_svg_marker_document(bool gradient,bool foreground,bool reference) {
    static const char *documents[2][2][2] = {
        {{TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_MARKER_DIRECT TEST_SVG_MARKER_DEFINITION("red") TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_MARKER_USE TEST_SVG_MARKER_DEFINITION("red") TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_MARKER_DIRECT TEST_SVG_MARKER_DEFINITION("currentColor") TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_MARKER_USE TEST_SVG_MARKER_DEFINITION("currentColor") TEST_SVG_END}},
        {{TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_MARKER_DIRECT TEST_SVG_MARKER_DEFINITION("url(#paint)") TEST_SVG_MARKER_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_MARKER_USE TEST_SVG_MARKER_DEFINITION("url(#paint)") TEST_SVG_MARKER_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_MARKER_DIRECT TEST_SVG_MARKER_DEFINITION("url(#paint)") TEST_SVG_MARKER_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_MARKER_USE TEST_SVG_MARKER_DEFINITION("url(#paint)") TEST_SVG_MARKER_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}}};
    return documents[gradient ? 1u : 0u][foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_CONTEXT_ATTRIBUTES(ink) " fill='" ink "' fill-opacity='0' marker-start='url(#m)' marker-end='url(#m)'"
#define TEST_SVG_CONTEXT_DIRECT(ink) "<path d='M64 -768V-640H192V-768'" TEST_SVG_CONTEXT_ATTRIBUTES(ink) "/></g>"
#define TEST_SVG_CONTEXT_USE(ink) "<use href='#piece'" TEST_SVG_CONTEXT_ATTRIBUTES(ink) "/></g><defs><path id='piece' d='M64 -768V-640H192V-768' fill='context-fill'/></defs>"
#define TEST_SVG_CONTEXT_GRADIENT(stops) "<linearGradient id='paint' gradientUnits='userSpaceOnUse' x1='6.25%' x2='18.75%'>" stops "</linearGradient>"
CMETA_LOCAL const char *test_svg_context_document(bool gradient,bool foreground,bool reference) {
    static const char *documents[2][2][2] = {
        {{TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_CONTEXT_DIRECT("red") TEST_SVG_MARKER_DEFINITION("context-fill") TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_CONTEXT_USE("red") TEST_SVG_MARKER_DEFINITION("context-fill") TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_CONTEXT_DIRECT("currentColor") TEST_SVG_MARKER_DEFINITION("context-fill") TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_CONTEXT_USE("currentColor") TEST_SVG_MARKER_DEFINITION("context-fill") TEST_SVG_END}},
        {{TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_CONTEXT_DIRECT("url(#paint)") TEST_SVG_MARKER_DEFINITION("context-fill") TEST_SVG_CONTEXT_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_CONTEXT_USE("url(#paint)") TEST_SVG_MARKER_DEFINITION("context-fill") TEST_SVG_CONTEXT_GRADIENT(TEST_SVG_LINEAR_FIXED) TEST_SVG_END},
         {TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_CONTEXT_DIRECT("url(#paint)") TEST_SVG_MARKER_DEFINITION("context-fill") TEST_SVG_CONTEXT_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,
          TEST_SVG_BEGIN TEST_SVG_MARKER_GROUP TEST_SVG_CONTEXT_USE("url(#paint)") TEST_SVG_MARKER_DEFINITION("context-fill") TEST_SVG_CONTEXT_GRADIENT(TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}}};
    return documents[gradient ? 1u : 0u][foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_CIRCLE_DIRECT "<g id='glyph2' opacity='.5'><rect x='64' y='-768' width='192' height='128' fill='url(#p)'/></g>"
#define TEST_SVG_CIRCLE_USE "<use id='glyph2' href='#piece' fill='url(#p)' opacity='.5'/><defs><rect id='piece' x='64' y='-768' width='192' height='128'/></defs>"
#define TEST_SVG_CIRCLE_GRADIENT(attributes,stops) "<radialGradient id='p' gradientUnits='userSpaceOnUse' cx='96' cy='-736' " attributes ">" stops "</radialGradient>"
#define TEST_SVG_CIRCLE_DOCS(attributes) {{TEST_SVG_BEGIN TEST_SVG_CIRCLE_DIRECT TEST_SVG_CIRCLE_GRADIENT(attributes,TEST_SVG_LINEAR_FIXED) TEST_SVG_END,TEST_SVG_BEGIN TEST_SVG_CIRCLE_USE TEST_SVG_CIRCLE_GRADIENT(attributes,TEST_SVG_LINEAR_FIXED) TEST_SVG_END},{TEST_SVG_BEGIN TEST_SVG_CIRCLE_DIRECT TEST_SVG_CIRCLE_GRADIENT(attributes,TEST_SVG_LINEAR_CURRENT) TEST_SVG_END,TEST_SVG_BEGIN TEST_SVG_CIRCLE_USE TEST_SVG_CIRCLE_GRADIENT(attributes,TEST_SVG_LINEAR_CURRENT) TEST_SVG_END}}
CMETA_LOCAL const char *test_svg_circle_document(unsigned kind,bool foreground,bool reference) {
    static const char *documents[3][2][2] = {
        TEST_SVG_CIRCLE_DOCS("r='128' fr='32'"),
        TEST_SVG_CIRCLE_DOCS("r='128' fx='224' fy='-736' spreadMethod='repeat'"),
        TEST_SVG_CIRCLE_DOCS("r='64' fx='224' fy='-736'")};
    return documents[kind][foreground ? 1u : 0u][reference ? 1u : 0u];
}
#define TEST_SVG_MIXED_RED "<rect x='64' y='-768' width='128' height='128' fill='red' opacity='.5'/>"
#define TEST_SVG_MIXED_FOREGROUND "<rect x='64' y='-768' width='128' height='128' fill='currentColor' opacity='.5'/>"
#define TEST_SVG_MIXED_BLUE "<rect x='64' y='-768' width='128' height='128' fill='blue' opacity='.25'/>"
#define TEST_SVG_MIXED_GRADIENT "<rect x='64' y='-768' width='128' height='128' fill='url(#p)'/>"
#define TEST_SVG_MIXED_DEFS "<clipPath id='c'><rect x='64' y='-768' width='96' height='128'/></clipPath><linearGradient id='p'><stop stop-color='red'/><stop offset='1' stop-color='currentColor' stop-opacity='.5'/></linearGradient>"
#define TEST_SVG_MIXED_DOCS_WITH(content,definitions) {TEST_SVG_BEGIN "<g id='glyph2' opacity='.5' clip-path='url(#c)'>" content "</g>" definitions TEST_SVG_END,TEST_SVG_BEGIN "<g id='glyph2' opacity='.5' clip-path='url(#c)'><use href='#piece'/></g><defs><g id='piece'>" content "</g>" definitions "</defs>" TEST_SVG_END}
#define TEST_SVG_MIXED_DOCS(content) TEST_SVG_MIXED_DOCS_WITH(content,TEST_SVG_MIXED_DEFS)
#define TEST_SVG_MIXED_RADIAL_DEFS "<clipPath id='c'><rect x='64' y='-768' width='96' height='128'/></clipPath><radialGradient id='p' cx='.25' cy='.25' r='1' fr='.25'><stop stop-color='red'/><stop offset='1' stop-color='currentColor' stop-opacity='.5'/></radialGradient>"
CMETA_LOCAL const char *test_svg_mixed_document(unsigned kind,bool reference) {
    static const char *documents[5][2] = {
        TEST_SVG_MIXED_DOCS(TEST_SVG_MIXED_RED TEST_SVG_MIXED_FOREGROUND),
        TEST_SVG_MIXED_DOCS(TEST_SVG_MIXED_FOREGROUND TEST_SVG_MIXED_RED),
        TEST_SVG_MIXED_DOCS(TEST_SVG_MIXED_RED TEST_SVG_MIXED_FOREGROUND TEST_SVG_MIXED_BLUE),
        TEST_SVG_MIXED_DOCS(TEST_SVG_MIXED_GRADIENT),
        TEST_SVG_MIXED_DOCS_WITH(TEST_SVG_MIXED_GRADIENT,TEST_SVG_MIXED_RADIAL_DEFS)};
    return documents[kind][reference ? 1u : 0u];
}
#define TEST_SVG_CSS_DOCS(attributes,definitions) {TEST_SVG_BEGIN "<rect id='glyph2' x='64' y='-768' width='128' height='128' opacity='.5' " attributes "/>" definitions TEST_SVG_END,TEST_SVG_BEGIN "<use id='glyph2' href='#piece' opacity='.5' " attributes "/><defs><rect id='piece' x='64' y='-768' width='128' height='128'/>" definitions "</defs>" TEST_SVG_END}
#define TEST_SVG_CSS_TRANSPARENT "<linearGradient id='p'><stop stop-color='hsla(0,100%,50%,.5)' stop-opacity='.5'/><stop offset='1' stop-color='transparent' stop-opacity='.5'/></linearGradient>"
#define TEST_SVG_CSS_MIXED "<linearGradient id='p'><stop stop-color='#f008'/><stop offset='1' stop-color='CURRENTCOLOR' stop-opacity='.5'/></linearGradient>"
CMETA_LOCAL const char *test_svg_css_document(unsigned kind,bool reference) {
    static const char *documents[6][2] = {
        TEST_SVG_CSS_DOCS("fill='rgba(255,128,0,.5)'",""),
        TEST_SVG_CSS_DOCS("color='hsla(120 100% 50% / .5)' fill='CURRENTCOLOR' fill-opacity='.5'",""),
        TEST_SVG_CSS_DOCS("fill='url(#p)'",TEST_SVG_CSS_TRANSPARENT),
        TEST_SVG_CSS_DOCS("fill='url(#p)'",TEST_SVG_CSS_MIXED),
        TEST_SVG_CSS_DOCS("fill='ReBeCcApUrPlE' fill-opacity='.5'",""),
        TEST_SVG_CSS_DOCS("fill='hsl(30deg 100% 50% /50%)'","")};
    return documents[kind][reference ? 1u : 0u];
}
#endif
