#ifndef CLEARTTY_GLYF_STORAGE_FONT_FIXTURE_H
#define CLEARTTY_GLYF_STORAGE_FONT_FIXTURE_H
#include "ot_cache_font_fixture.h"

enum { TEST_GLYF_PRIVATE,TEST_GLYF_SHARED,TEST_GLYF_COMPOUND,TEST_GLYF_BAD_SIZE,TEST_GLYF_BAD_SHARED };
/* M/glyph3 uses two sparse deltas: contour point0 and right phantom point5,
 * both +128x at the shared peak1. At weight650 scalar1/2, IUP shifts the whole
 * rectangle +64 and advance512->576. Glyph4 has two M components, the second
 * translated1024x, with its own2048 advance. No metric/drawing oracle is decoded. */
static hb_blob_t *test_glyf_storage_font(unsigned kind) {
    hb_blob_t *base=test_ot_cache_font(TEST_OT_GVAR_ONE),*result=NULL;
    hb_face_t *input=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;
    if(hb_face_get_table_tags(input,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){
        if(tags[i]==HB_TAG('g','v','a','r') || tags[i]==HB_TAG('g','l','y','f') || tags[i]==HB_TAG('l','o','c','a') ||
           tags[i]==HB_TAG('h','m','t','x') || tags[i]==HB_TAG('h','e','a','d') || tags[i]==HB_TAG('h','h','e','a') || tags[i]==HB_TAG('m','a','x','p'))continue;
        hb_blob_t *table=hb_face_reference_table(input,tags[i]);bool ok=hb_face_builder_add_table(builder,tags[i],table);
        hb_blob_destroy(table);if(!ok)goto done;
    }
    hb_blob_t *outlines=hb_face_reference_table(input,HB_TAG('g','l','y','f'));unsigned length=0u;
    const char *bytes=hb_blob_get_data(outlines,&length);uint8_t glyf[94]={0};
    if(length<68u){hb_blob_destroy(outlines);goto done;}memcpy(glyf,bytes,68u);hb_blob_destroy(outlines);
    uint8_t *compound=glyf+68u;test_bitmap_u16(compound,0xffffu);test_bitmap_u16(compound+6u,1536u);test_bitmap_u16(compound+8u,768u);
    test_bitmap_u16(compound+10u,35u);test_bitmap_u16(compound+12u,3u);
    test_bitmap_u16(compound+18u,3u);test_bitmap_u16(compound+20u,3u);test_bitmap_u16(compound+22u,1024u);
    uint8_t loca[12]={0},hmtx[20]={0};test_bitmap_u16(loca+6u,17u);test_bitmap_u16(loca+8u,34u);test_bitmap_u16(loca+10u,47u);
    for(unsigned i=0u;i<5u;++i)test_bitmap_u16(hmtx+i*4u,i==4u?2048u:512u);
    uint8_t head[54]={0},hhea[36]={0};
    const hb_tag_t copied[]={HB_TAG('h','e','a','d'),HB_TAG('h','h','e','a')};
    for(unsigned i=0u;i<2u;++i){hb_blob_t *table=hb_face_reference_table(input,copied[i]);unsigned size=0u;
        const char *data=hb_blob_get_data(table,&size);unsigned expected=i==0u?sizeof(head):sizeof(hhea);
        if(size<expected){hb_blob_destroy(table);goto done;}memcpy(i==0u?head:hhea,data,expected);hb_blob_destroy(table);}
    test_bitmap_u16(head+40u,1536u);test_bitmap_u16(hhea+10u,2048u);
    uint8_t maxp[32]={0};test_bitmap_u32(maxp,0x00010000u);test_bitmap_u16(maxp+4u,5u);test_bitmap_u16(maxp+6u,4u);
    test_bitmap_u16(maxp+8u,1u);test_bitmap_u16(maxp+10u,8u);test_bitmap_u16(maxp+12u,2u);test_bitmap_u16(maxp+14u,2u);
    test_bitmap_u16(maxp+28u,2u);test_bitmap_u16(maxp+30u,1u);
    uint8_t gvar[52]={0};test_bitmap_u32(gvar,0x00010000u);test_bitmap_u16(gvar+4u,1u);test_bitmap_u16(gvar+6u,1u);
    test_bitmap_u32(gvar+8u,32u);test_bitmap_u16(gvar+12u,5u);test_bitmap_u32(gvar+16u,34u);
    test_bitmap_u16(gvar+28u,9u);test_bitmap_u16(gvar+30u,9u);test_bitmap_u16(gvar+32u,0x4000u);
    uint8_t *variation=gvar+34u;bool shared=kind==TEST_GLYF_SHARED || kind==TEST_GLYF_BAD_SHARED;
    test_bitmap_u16(variation,shared?0x8001u:1u);test_bitmap_u16(variation+2u,8u);
    test_bitmap_u16(variation+4u,kind==TEST_GLYF_BAD_SIZE?0xffffu:shared?6u:10u);test_bitmap_u16(variation+6u,shared?0u:0x2000u);
    const uint8_t data[]={2u,1u,0u,5u,0x41u,0u,128u,0u,128u,0x81u};memcpy(variation+8u,data,sizeof(data));
    if(kind==TEST_GLYF_BAD_SHARED){variation[8]=0x80u;variation[9]=0xffu;variation[10]=0x7fu;}
    if(!test_bitmap_table(builder,HB_TAG('g','l','y','f'),glyf,sizeof(glyf)) || !test_bitmap_table(builder,HB_TAG('l','o','c','a'),loca,sizeof(loca)) ||
       !test_bitmap_table(builder,HB_TAG('h','m','t','x'),hmtx,sizeof(hmtx)) || !test_bitmap_table(builder,HB_TAG('h','e','a','d'),head,sizeof(head)) ||
       !test_bitmap_table(builder,HB_TAG('h','h','e','a'),hhea,sizeof(hhea)) || !test_bitmap_table(builder,HB_TAG('m','a','x','p'),maxp,sizeof(maxp)) ||
       !test_bitmap_table(builder,HB_TAG('g','v','a','r'),gvar,sizeof(gvar)))goto done;
    result=hb_face_reference_blob(builder);if(hb_blob_get_length(result)==0u){hb_blob_destroy(result);result=NULL;}
done:
    hb_face_destroy(builder);hb_face_destroy(input);hb_blob_destroy(base);return result;
}
#endif
