#ifndef CLEARTTY_SET_FONT_FIXTURE_H
#define CLEARTTY_SET_FONT_FIXTURE_H
#include "colr_font_fixture.h"
/* A GSUB-only use of glyph4 (otherwise a contextual Nerd icon) requires its raw
 * raster to be collected. The authored single substitution is M/gid3 ->gid4. */
static hb_blob_t *test_set_font(void) {
    hb_blob_t *base=test_colr_font(TEST_COLR_SOLID),*result=NULL;hb_face_t *input=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;if(hb_face_get_table_tags(input,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){if(tags[i]==HB_TAG('c','m','a','p'))continue;hb_blob_t *table=hb_face_reference_table(input,tags[i]);
        bool ok=hb_face_builder_add_table(builder,tags[i],table);hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t cmap[76]={0};test_bitmap_u16(cmap+2u,1u);test_bitmap_u16(cmap+4u,3u);test_bitmap_u16(cmap+6u,10u);test_bitmap_u32(cmap+8u,12u);
    test_bitmap_u16(cmap+12u,12u);test_bitmap_u32(cmap+16u,64u);test_bitmap_u32(cmap+24u,4u);
    const uint32_t codes[]={' ','A','M',0xf002u};const unsigned glyphs[]={1u,2u,3u,4u};
    for(unsigned i=0u;i<4u;++i){test_bitmap_u32(cmap+28u+i*12u,codes[i]);test_bitmap_u32(cmap+32u+i*12u,codes[i]);test_bitmap_u32(cmap+36u+i*12u,glyphs[i]);}
    uint8_t gsub[70]={0};test_bitmap_u32(gsub,0x00010000u);test_bitmap_u16(gsub+4u,10u);test_bitmap_u16(gsub+6u,30u);test_bitmap_u16(gsub+8u,44u);
    test_bitmap_u16(gsub+10u,1u);test_bitmap_u32(gsub+12u,HB_TAG('D','F','L','T'));test_bitmap_u16(gsub+16u,8u);test_bitmap_u16(gsub+18u,4u);
    test_bitmap_u16(gsub+24u,0xffffu);test_bitmap_u16(gsub+26u,1u);test_bitmap_u16(gsub+30u,1u);test_bitmap_u32(gsub+32u,HB_TAG('l','i','g','a'));
    test_bitmap_u16(gsub+36u,8u);test_bitmap_u16(gsub+40u,1u);test_bitmap_u16(gsub+44u,1u);test_bitmap_u16(gsub+46u,4u);
    test_bitmap_u16(gsub+48u,1u);test_bitmap_u16(gsub+52u,1u);test_bitmap_u16(gsub+54u,8u);test_bitmap_u16(gsub+56u,2u);
    test_bitmap_u16(gsub+58u,8u);test_bitmap_u16(gsub+60u,1u);test_bitmap_u16(gsub+62u,4u);test_bitmap_u16(gsub+64u,1u);
    test_bitmap_u16(gsub+66u,1u);test_bitmap_u16(gsub+68u,3u);
    if(test_bitmap_table(builder,HB_TAG('c','m','a','p'),cmap,sizeof(cmap)) && test_bitmap_table(builder,HB_TAG('G','S','U','B'),gsub,sizeof(gsub)))result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(input);hb_blob_destroy(base);return result;
}
#endif
