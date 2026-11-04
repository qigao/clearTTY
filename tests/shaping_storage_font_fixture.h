#ifndef CLEARTTY_SHAPING_STORAGE_FONT_FIXTURE_H
#define CLEARTTY_SHAPING_STORAGE_FONT_FIXTURE_H
#include "colr_font_fixture.h"

/* Authored two-axis store. Region0 is active for wght in[0,1], peak1;
 * wdth has neutral support. Other regions are unused but need scalar slots. */
static unsigned test_shaping_store(uint8_t *out,unsigned regions,unsigned delta) {
    unsigned data=16u+regions*12u;test_bitmap_u16(out,1u);test_bitmap_u32(out+2u,12u);
    test_bitmap_u16(out+6u,1u);test_bitmap_u32(out+8u,data);
    test_bitmap_u16(out+12u,2u);test_bitmap_u16(out+14u,regions);
    for(unsigned i=0u;i<regions;++i){test_bitmap_u16(out+18u+i*12u,0x4000u);test_bitmap_u16(out+20u+i*12u,0x4000u);}
    test_bitmap_u16(out+data,5u);
    if(regions!=0u){bool wide=delta>0x7fffu;unsigned width=wide?4u:2u;
        test_bitmap_u16(out+data+2u,wide?0x8001u:1u);test_bitmap_u16(out+data+4u,1u);
        for(unsigned i=0u;i<5u;++i){if(wide)test_bitmap_u32(out+data+8u+i*width,delta);
            else test_bitmap_u16(out+data+8u+i*width,delta);}return data+8u+5u*width;}
    return data+6u;
}
/* No downloaded/system asset. wght100/400/900,wdth50/100/200; named instance
 * (650,150). GDEF gives M xPlacement+128*scalar via GPOS VariationIndex(0,3).
 * avar2 optionally adds8192*scalar F2DOT14 units to both normalized axes. */
static hb_blob_t *test_shaping_storage_font_with_delta(unsigned regions,bool avar,unsigned avar_delta) {
    hb_blob_t *base=test_colr_font(TEST_COLR_SOLID),*result=NULL;
    hb_face_t *input=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;
    if(hb_face_get_table_tags(input,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){hb_blob_t *table=hb_face_reference_table(input,tags[i]);
        bool ok=hb_face_builder_add_table(builder,tags[i],table);hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t fvar[68]={0};test_bitmap_u32(fvar,0x00010000u);test_bitmap_u16(fvar+4u,16u);
    test_bitmap_u16(fvar+6u,2u);test_bitmap_u16(fvar+8u,2u);test_bitmap_u16(fvar+10u,20u);
    test_bitmap_u16(fvar+12u,1u);test_bitmap_u16(fvar+14u,12u);
    const unsigned minimum[]={100u,50u},defaults[]={400u,100u},maximum[]={900u,200u};
    const hb_tag_t axes[]={HB_TAG('w','g','h','t'),HB_TAG('w','d','t','h')};
    for(unsigned i=0u;i<2u;++i){uint8_t *axis=fvar+16u+i*20u;test_bitmap_u32(axis,axes[i]);
        test_bitmap_u32(axis+4u,minimum[i]<<16u);test_bitmap_u32(axis+8u,defaults[i]<<16u);
        test_bitmap_u32(axis+12u,maximum[i]<<16u);test_bitmap_u16(axis+18u,256u+i);}
    test_bitmap_u16(fvar+56u,258u);test_bitmap_u32(fvar+60u,650u<<16u);test_bitmap_u32(fvar+64u,150u<<16u);
    if(!test_bitmap_table(builder,HB_TAG('f','v','a','r'),fvar,sizeof(fvar)))goto done;
    uint8_t gdef[280]={0};test_bitmap_u32(gdef,0x00010003u);test_bitmap_u32(gdef+14u,18u);
    unsigned size=18u+test_shaping_store(gdef+18u,regions,128u);
    if(!test_bitmap_table(builder,HB_TAG('G','D','E','F'),gdef,size))goto done;
    uint8_t gpos[76]={0};test_bitmap_u32(gpos,0x00010000u);test_bitmap_u16(gpos+4u,10u);
    test_bitmap_u16(gpos+6u,30u);test_bitmap_u16(gpos+8u,44u);test_bitmap_u16(gpos+10u,1u);
    test_bitmap_u32(gpos+12u,HB_TAG('D','F','L','T'));test_bitmap_u16(gpos+16u,8u);test_bitmap_u16(gpos+18u,4u);
    test_bitmap_u16(gpos+24u,0xffffu);test_bitmap_u16(gpos+26u,1u);test_bitmap_u16(gpos+30u,1u);
    test_bitmap_u32(gpos+32u,HB_TAG('m','a','r','k'));test_bitmap_u16(gpos+36u,8u);test_bitmap_u16(gpos+40u,1u);
    test_bitmap_u16(gpos+44u,1u);test_bitmap_u16(gpos+46u,4u);test_bitmap_u16(gpos+48u,1u);
    test_bitmap_u16(gpos+52u,1u);test_bitmap_u16(gpos+54u,8u);test_bitmap_u16(gpos+56u,1u);
    test_bitmap_u16(gpos+58u,8u);test_bitmap_u16(gpos+60u,0x10u);test_bitmap_u16(gpos+62u,14u);
    test_bitmap_u16(gpos+64u,1u);test_bitmap_u16(gpos+66u,1u);test_bitmap_u16(gpos+68u,3u);
    test_bitmap_u16(gpos+72u,3u);test_bitmap_u16(gpos+74u,0x8000u);
    if(!test_bitmap_table(builder,HB_TAG('G','P','O','S'),gpos,sizeof(gpos)))goto done;
    if(avar){uint8_t mapping[300]={0};test_bitmap_u32(mapping,0x00020000u);test_bitmap_u16(mapping+6u,2u);
        for(unsigned i=0u;i<2u;++i){uint8_t *map=mapping+8u+i*14u;test_bitmap_u16(map,3u);
            test_bitmap_u16(map+2u,0xc000u);test_bitmap_u16(map+4u,0xc000u);
            test_bitmap_u16(map+10u,0x4000u);test_bitmap_u16(map+12u,0x4000u);}
        /* NULL axis-index map uses identity indices0,1. Both store rows match. */
        test_bitmap_u32(mapping+40u,44u);size=44u+test_shaping_store(mapping+44u,regions,avar_delta);
        if(!test_bitmap_table(builder,HB_TAG('a','v','a','r'),mapping,size))goto done;}
    result=hb_face_reference_blob(builder);if(hb_blob_get_length(result)==0u){hb_blob_destroy(result);result=NULL;}
done:
    hb_face_destroy(builder);hb_face_destroy(input);hb_blob_destroy(base);return result;
}
static hb_blob_t *test_shaping_storage_font(unsigned regions,bool avar) {
    return test_shaping_storage_font_with_delta(regions,avar,8192u);
}
#endif
