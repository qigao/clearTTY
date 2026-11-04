#ifndef CLEARTTY_SBIX_OVERLAY_FIXTURE_H
#define CLEARTTY_SBIX_OVERLAY_FIXTURE_H
#include "bitmap_font_fixture.h"
enum { TEST_SBIX_OVERLAY, TEST_SBIX_EMPTY_OUTLINE, TEST_SBIX_NO_OVERLAY,
    TEST_SBIX_MISSING_BITMAP, TEST_SBIX_BAD_PNG, TEST_SBIX_BAD_OUTLINE, TEST_SBIX_MISSING_OUTLINE,
    TEST_SBIX_BAD_FLAGS, TEST_SBIX_BAD_VERSION, TEST_SBIX_DUPLICATE, TEST_SBIX_UNSUPPORTED_IMAGE };
static unsigned test_sbix_u32(const uint8_t *p) { return ((unsigned)p[0]<<24u)|((unsigned)p[1]<<16u)|((unsigned)p[2]<<8u)|p[3]; }
/* Exact16ppem placed bitmap bounds(1,10)..(3,12). Authored outlines span
 * (2.5,9)..(5.5,12), with half-pixel edges and independent8px advances. */
static hb_blob_t *test_sbix_overlay_font(unsigned kind) {
    hb_blob_t *base = test_bitmap_font(TEST_BITMAP_SBIX,kind == TEST_SBIX_MISSING_BITMAP,kind == TEST_SBIX_DUPLICATE), *result = NULL;
    hb_face_t *source = NULL,*builder = NULL; hb_blob_t *sbix_blob = NULL;
    uint8_t glyf[102] = {0},loca[12] = {0},maxp[32] = {0},hmtx[20] = {0},sbix[1024];
    hb_tag_t tags[64]; unsigned count = 64u,length;
    if (base == NULL || kind > TEST_SBIX_UNSUPPORTED_IMAGE) goto cleanup;
    source = hb_face_create(base,0u); builder = hb_face_builder_create();
    sbix_blob = hb_face_reference_table(source,HB_TAG('s','b','i','x'));
    const uint8_t *bytes = (const uint8_t *)hb_blob_get_data(sbix_blob,&length);
    if (length < 12u || length > sizeof(sbix)) goto cleanup;
    memcpy(sbix,bytes,length); test_bitmap_u16(sbix+2u,kind == TEST_SBIX_NO_OVERLAY ? 1u : kind == TEST_SBIX_BAD_FLAGS ? 7u : 3u);
    if (kind == TEST_SBIX_BAD_VERSION) test_bitmap_u16(sbix,2u);
    unsigned strike = test_sbix_u32(sbix+8u), a = strike+test_sbix_u32(sbix+strike+12u);
    if (kind != TEST_SBIX_EMPTY_OUTLINE) for (unsigned gid = 2u; gid < 5u; ++gid) {
        unsigned start = test_sbix_u32(sbix+strike+4u+gid*4u), end = test_sbix_u32(sbix+strike+8u+gid*4u);
        if (start == end) continue;
        /* Contoured glyphs add floor(lsb=2.5px) and yMin=9px to sbix offsets. */
        test_bitmap_u16(sbix+strike+start,0xffffu); test_bitmap_u16(sbix+strike+start+2u,1u);
    }
    if (kind == TEST_SBIX_BAD_PNG) sbix[a+8u] ^= 128u;
    if (kind == TEST_SBIX_UNSUPPORTED_IMAGE) memcpy(sbix+a+4u,"jpg ",4u);
    test_bitmap_u32(maxp,0x00010000u); test_bitmap_u16(maxp+4u,5u);
    test_bitmap_u16(maxp+6u,4u); test_bitmap_u16(maxp+8u,1u); test_bitmap_u16(maxp+14u,1u);
    for (unsigned i = 0u; i < 5u; ++i) test_bitmap_u16(hmtx+i*4u,512u);
    if (kind != TEST_SBIX_EMPTY_OUTLINE) {
        for (unsigned i = 0u; i < 3u; ++i) {
            uint8_t *g = glyf+i*34u;
            test_bitmap_u16(g,1u); test_bitmap_u16(g+2u,160u); test_bitmap_u16(g+4u,576u);
            test_bitmap_u16(g+6u,352u); test_bitmap_u16(g+8u,768u); test_bitmap_u16(g+10u,3u);
            memset(g+14u,1,4u); test_bitmap_u16(g+18u,160u); test_bitmap_u16(g+20u,192u);
            test_bitmap_u16(g+24u,0xff40u); test_bitmap_u16(g+26u,576u); test_bitmap_u16(g+30u,192u);
            test_bitmap_u16(hmtx+(i+2u)*4u+2u,160u);
        }
        test_bitmap_u16(loca+6u,17u); test_bitmap_u16(loca+8u,34u); test_bitmap_u16(loca+10u,51u);
    }
    if (kind == TEST_SBIX_BAD_OUTLINE) test_bitmap_u16(glyf+10u,0xffffu);
    if (hb_face_get_table_tags(source,0u,&count,tags) > 64u) goto cleanup;
    for (unsigned i = 0u; i < count; ++i) {
        if (tags[i] == HB_TAG('g','l','y','f') || tags[i] == HB_TAG('l','o','c','a') || tags[i] == HB_TAG('s','b','i','x') ||
            tags[i] == HB_TAG('m','a','x','p') || tags[i] == HB_TAG('h','m','t','x')) continue;
        hb_blob_t *table = hb_face_reference_table(source,tags[i]); bool added = hb_face_builder_add_table(builder,tags[i],table);
        hb_blob_destroy(table); if (!added) goto cleanup;
    }
    if (kind != TEST_SBIX_MISSING_OUTLINE && (!test_bitmap_table(builder,HB_TAG('g','l','y','f'),glyf,sizeof(glyf)) ||
        !test_bitmap_table(builder,HB_TAG('l','o','c','a'),loca,sizeof(loca)))) goto cleanup;
    if (!test_bitmap_table(builder,HB_TAG('m','a','x','p'),maxp,sizeof(maxp)) || !test_bitmap_table(builder,HB_TAG('h','m','t','x'),hmtx,sizeof(hmtx)) ||
        !test_bitmap_table(builder,HB_TAG('s','b','i','x'),sbix,length)) goto cleanup;
    result = hb_face_reference_blob(builder);
    if (hb_blob_get_length(result) == 0u) { hb_blob_destroy(result); result = NULL; }
cleanup:
    if (sbix_blob != NULL) hb_blob_destroy(sbix_blob);
    if (builder != NULL) hb_face_destroy(builder);
    if (source != NULL) hb_face_destroy(source);
    if (base != NULL) hb_blob_destroy(base);
    return result;
}
#endif
