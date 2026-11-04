#ifndef CLEARTTY_UNICODE_FONT_FIXTURE_H
#define CLEARTTY_UNICODE_FONT_FIXTURE_H
#include "colr_font_fixture.h"
/* Authored cmap over the existing outlines: space/glyph1 and M/glyph3 fix the terminal grid,
 * e/glyph2 and acute/glyph4 are separate; optional U+00E9 uses glyph3. */
static hb_blob_t *test_unicode_font(bool composite) {
    hb_blob_t *base=test_colr_font(TEST_COLR_SOLID),*result=NULL;hb_face_t *input=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;if(hb_face_get_table_tags(input,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){if(tags[i]==HB_TAG('c','m','a','p'))continue;hb_blob_t *table=hb_face_reference_table(input,tags[i]);
        bool ok=hb_face_builder_add_table(builder,tags[i],table);hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t cmap[92]={0};test_bitmap_u16(cmap+2u,1u);test_bitmap_u16(cmap+4u,3u);test_bitmap_u16(cmap+6u,10u);test_bitmap_u32(cmap+8u,12u);
    test_bitmap_u16(cmap+12u,12u);unsigned groups=composite?5u:4u;test_bitmap_u32(cmap+16u,16u+groups*12u);test_bitmap_u32(cmap+24u,groups);
    const uint32_t codes[]={' ','M','e',composite?0xe9u:0x301u,0x301u};const unsigned glyphs[]={1u,3u,2u,composite?3u:4u,4u};
    for(unsigned i=0u;i<groups;++i){test_bitmap_u32(cmap+28u+i*12u,codes[i]);test_bitmap_u32(cmap+32u+i*12u,codes[i]);test_bitmap_u32(cmap+36u+i*12u,glyphs[i]);}
    if(test_bitmap_table(builder,HB_TAG('c','m','a','p'),cmap,28u+groups*12u))result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(input);hb_blob_destroy(base);return result;
}
#endif
