#ifndef CLEARTTY_OT_CACHE_FONT_FIXTURE_H
#define CLEARTTY_OT_CACHE_FONT_FIXTURE_H
#include "colr_font_fixture.h"

enum { TEST_OT_STORE_ONE,TEST_OT_GVAR_ONE,TEST_OT_STORE_ZERO,TEST_OT_STORE_WIDE,TEST_OT_GVAR_ZERO,TEST_OT_CACHE_PROFILES };
/* One wght axis,400 default/900 maximum. At650 the sole used region has scalar
 * 1/2. HVAR deltas128 and VVAR deltas256 therefore yield advances576/-1152
 * and VORG900+128=1028 at1024 scale. Extra regions test flexible cache storage. */
static unsigned test_ot_store(uint8_t *out,unsigned regions,unsigned delta) {
    unsigned data=12u+4u+regions*6u;test_bitmap_u16(out,1u);test_bitmap_u32(out+2u,12u);
    test_bitmap_u16(out+6u,1u);test_bitmap_u32(out+8u,data);
    test_bitmap_u16(out+12u,1u);test_bitmap_u16(out+14u,regions);
    for(unsigned i=0u;i<regions;++i){test_bitmap_u16(out+18u+i*6u,0x4000u);test_bitmap_u16(out+20u+i*6u,0x4000u);}
    test_bitmap_u16(out+data,5u);
    if(regions!=0u){test_bitmap_u16(out+data+2u,1u);test_bitmap_u16(out+data+4u,1u);
        for(unsigned i=0u;i<5u;++i)test_bitmap_u16(out+data+8u+i*2u,delta);
        return data+18u;}
    return data+6u;
}
static hb_blob_t *test_ot_cache_font(unsigned profile) {
    hb_blob_t *base=test_colr_font(TEST_COLR_SOLID),*result=NULL;
    hb_face_t *input=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;
    if(profile>=TEST_OT_CACHE_PROFILES || hb_face_get_table_tags(input,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){hb_blob_t *table=hb_face_reference_table(input,tags[i]);
        bool added=hb_face_builder_add_table(builder,tags[i],table);hb_blob_destroy(table);if(!added)goto done;}
    uint8_t fvar[36]={0};test_bitmap_u32(fvar,0x00010000u);test_bitmap_u16(fvar+4u,16u);
    test_bitmap_u16(fvar+6u,2u);test_bitmap_u16(fvar+8u,1u);test_bitmap_u16(fvar+10u,20u);test_bitmap_u16(fvar+14u,8u);
    test_bitmap_u32(fvar+16u,HB_TAG('w','g','h','t'));test_bitmap_u32(fvar+20u,100u<<16u);
    test_bitmap_u32(fvar+24u,400u<<16u);test_bitmap_u32(fvar+28u,900u<<16u);test_bitmap_u16(fvar+34u,256u);
    uint8_t vhea[36]={0},vmtx[20]={0};test_bitmap_u32(vhea,0x00010000u);test_bitmap_u16(vhea+34u,5u);
    for(unsigned i=0u;i<5u;++i){test_bitmap_u16(vmtx+i*4u,1024u);test_bitmap_u16(vmtx+i*4u+2u,128u);}
    bool empty=profile==TEST_OT_STORE_ZERO || profile==TEST_OT_GVAR_ZERO;
    uint8_t gvar[34]={0};test_bitmap_u32(gvar,0x00010000u);test_bitmap_u16(gvar+4u,1u);
    test_bitmap_u16(gvar+6u,empty?0u:1u);test_bitmap_u32(gvar+8u,32u);test_bitmap_u16(gvar+12u,5u);
    test_bitmap_u32(gvar+16u,empty?32u:34u);if(!empty)test_bitmap_u16(gvar+32u,0x4000u);
    if(!test_bitmap_table(builder,HB_TAG('f','v','a','r'),fvar,sizeof(fvar)) ||
       !test_bitmap_table(builder,HB_TAG('v','h','e','a'),vhea,sizeof(vhea)) ||
       !test_bitmap_table(builder,HB_TAG('v','m','t','x'),vmtx,sizeof(vmtx)) ||
       !test_bitmap_table(builder,HB_TAG('g','v','a','r'),gvar,empty?32u:34u))goto done;
    if(profile!=TEST_OT_GVAR_ONE && profile!=TEST_OT_GVAR_ZERO) {
        unsigned regions=empty?0u:profile==TEST_OT_STORE_WIDE?17u:1u;
        uint8_t hvar[160]={0},vvar[180]={0},vorg[8]={0};
        test_bitmap_u32(hvar,0x00010000u);test_bitmap_u32(hvar+4u,20u);
        unsigned hsize=20u+test_ot_store(hvar+20u,regions,128u);
        test_bitmap_u32(vvar,0x00010000u);test_bitmap_u32(vvar+4u,24u);
        unsigned map=24u+test_ot_store(vvar+24u,regions,256u);test_bitmap_u32(vvar+20u,map);
        vvar[map+1u]=2u;test_bitmap_u16(vvar+map+2u,5u);
        for(unsigned i=0u;i<5u;++i)vvar[map+4u+i]=(uint8_t)i;
        test_bitmap_u16(vorg,1u);test_bitmap_u16(vorg+4u,900u);
        if(!test_bitmap_table(builder,HB_TAG('H','V','A','R'),hvar,hsize) ||
           !test_bitmap_table(builder,HB_TAG('V','V','A','R'),vvar,map+9u) ||
           !test_bitmap_table(builder,HB_TAG('V','O','R','G'),vorg,sizeof(vorg)))goto done;
    }
    result=hb_face_reference_blob(builder);if(hb_blob_get_length(result)==0u){hb_blob_destroy(result);result=NULL;}
done:
    hb_face_destroy(builder);hb_face_destroy(input);hb_blob_destroy(base);return result;
}
#endif
