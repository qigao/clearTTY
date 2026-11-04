#ifndef CLEARTTY_GDEF_OWNER_FONT_FIXTURE_H
#define CLEARTTY_GDEF_OWNER_FONT_FIXTURE_H
#include "lookup_owner_font_fixture.h"

enum {TEST_GDEF_EXCLUDED,TEST_GDEF_INCLUDED,TEST_GDEF_RANGE,TEST_GDEF_PROFILES};
/* Authored GDEF classes and filtering sets: A+A->gid4 spans U+0301/gid5 only
 * when that mark is excluded from the selected (last) set. Included/range sets
 * retain the mark as a barrier. Zero sets selects the valid IgnoreMarks flag.
 * Every queried glyph has real metrics/outlines; no installed font is used. */
static hb_blob_t *test_gdef_owner_font(unsigned profile,unsigned sets) {
    if(profile>=TEST_GDEF_PROFILES || sets>65u)return NULL;
    hb_blob_t *base=test_lookup_owner_font(TEST_LOOKUP_LIGATURE,false,false),*result=NULL;hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();hb_tag_t tags[64];unsigned count=64u;
    if(base==NULL || hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){hb_tag_t tag=tags[i];if(tag==HB_TAG('G','S','U','B') || tag==HB_TAG('G','D','E','F') || tag==HB_TAG('c','m','a','p') || tag==HB_TAG('g','l','y','f') || tag==HB_TAG('l','o','c','a'))continue;
        hb_blob_t *table=hb_face_reference_table(source,tag);bool ok=hb_face_builder_add_table(builder,tag,table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t gsub[82]={0},glyf[170]={0},loca[34]={0};unsigned size=0u;hb_blob_t *table=hb_face_reference_table(source,HB_TAG('G','S','U','B'));const char *bytes=hb_blob_get_data(table,&size);
    if(size!=80u){hb_blob_destroy(table);goto done;}memcpy(gsub,bytes,56u);memcpy(gsub+58u,bytes+56u,24u);hb_blob_destroy(table);test_bitmap_u16(gsub+50u,sets!=0u?0x10u:8u);test_bitmap_u16(gsub+54u,10u);test_bitmap_u16(gsub+56u,sets!=0u?sets-1u:0u);
    table=hb_face_reference_table(source,HB_TAG('g','l','y','f'));bytes=hb_blob_get_data(table,&size);if(size<102u){hb_blob_destroy(table);goto done;}memcpy(glyf,bytes,102u);memcpy(glyf+102u,bytes,34u);memcpy(glyf+136u,bytes,34u);hb_blob_destroy(table);
    for(unsigned i=0u;i<=16u;++i){unsigned offset=i<=2u?0u:i==3u?17u:i==4u?34u:i==5u?51u:i==6u?68u:85u;test_bitmap_u16(loca+2u*i,offset);}
    uint8_t gdef[1024]={0};test_bitmap_u32(gdef,0x00010002u);test_bitmap_u16(gdef+4u,14u);test_bitmap_u16(gdef+14u,1u);test_bitmap_u16(gdef+16u,2u);test_bitmap_u16(gdef+18u,5u);
    const unsigned classes[]={1u,1u,2u,3u,3u};for(unsigned i=0u;i<5u;++i)test_bitmap_u16(gdef+20u+2u*i,classes[i]);unsigned used=30u;
    if(sets!=0u){test_bitmap_u16(gdef+12u,30u);test_bitmap_u16(gdef+30u,1u);test_bitmap_u16(gdef+32u,sets);used=34u+4u*sets;
        for(unsigned i=0u;i<sets;++i){test_bitmap_u32(gdef+34u+4u*i,used-30u);bool selected=i+1u==sets;bool range=profile==TEST_GDEF_RANGE && selected;
            test_bitmap_u16(gdef+used,range?2u:1u);test_bitmap_u16(gdef+used+2u,1u);test_bitmap_u16(gdef+used+4u,selected && profile!=TEST_GDEF_EXCLUDED?5u:6u);
            if(range){test_bitmap_u16(gdef+used+6u,6u);test_bitmap_u16(gdef+used+8u,0u);}used+=range?10u:6u;}}
    uint8_t cmap[100]={0};test_bitmap_u16(cmap+2u,1u);test_bitmap_u16(cmap+4u,3u);test_bitmap_u16(cmap+6u,10u);test_bitmap_u32(cmap+8u,12u);test_bitmap_u16(cmap+12u,12u);test_bitmap_u32(cmap+16u,88u);test_bitmap_u32(cmap+24u,6u);
    const unsigned cps[]={32u,65u,66u,77u,0x301u,0x302u},gids[]={1u,2u,4u,3u,5u,6u};for(unsigned i=0u;i<6u;++i){test_bitmap_u32(cmap+28u+12u*i,cps[i]);test_bitmap_u32(cmap+32u+12u*i,cps[i]);test_bitmap_u32(cmap+36u+12u*i,gids[i]);}
    if(test_bitmap_table(builder,HB_TAG('G','S','U','B'),gsub,sizeof(gsub)) && test_bitmap_table(builder,HB_TAG('G','D','E','F'),gdef,used) &&
       test_bitmap_table(builder,HB_TAG('g','l','y','f'),glyf,sizeof(glyf)) && test_bitmap_table(builder,HB_TAG('l','o','c','a'),loca,sizeof(loca)) && test_bitmap_table(builder,HB_TAG('c','m','a','p'),cmap,sizeof(cmap)))result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
#endif
