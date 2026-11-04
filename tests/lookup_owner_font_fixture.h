#ifndef CLEARTTY_LOOKUP_OWNER_FONT_FIXTURE_H
#define CLEARTTY_LOOKUP_OWNER_FONT_FIXTURE_H
#include "colr_font_fixture.h"
enum {TEST_LOOKUP_LIGATURE,TEST_LOOKUP_PAIR1,TEST_LOOKUP_PAIR2,TEST_LOOKUP_PROFILES,TEST_LOOKUP_EMPTY=TEST_LOOKUP_PROFILES};
/* Authored lookups: AA -> gid4, or pair advance512 ->448 font units. Eight
 * coverage entries select cost>=4 caches; a one-entry table does not select one.
 * All covered glyphs are inside the expanded16-glyph SFNT, independent of fonts
 * installed on the machine. Only glyph2/3/4 have outlines, as in the base fixture. */
static hb_blob_t *test_lookup_owner_font(unsigned profile,bool expensive,bool duplicate) {
    hb_blob_t *base=test_colr_font(TEST_COLR_SOLID),*result=NULL;hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;if(hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){hb_tag_t tag=tags[i];if(tag==HB_TAG('C','O','L','R') || tag==HB_TAG('C','P','A','L'))continue;
        hb_blob_t *table=hb_face_reference_table(source,tag);bool ok=hb_face_builder_add_table(builder,tag,table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t maxp[32]={0},hhea[36]={0},hmtx[64]={0},loca[34]={0},cmap[76]={0};
    hb_blob_t *table=hb_face_reference_table(source,HB_TAG('m','a','x','p'));unsigned length=0u;const char *data=hb_blob_get_data(table,&length);
    if(length!=sizeof(maxp)){hb_blob_destroy(table);goto done;}memcpy(maxp,data,sizeof(maxp));hb_blob_destroy(table);test_bitmap_u16(maxp+4u,16u);
    table=hb_face_reference_table(source,HB_TAG('h','h','e','a'));data=hb_blob_get_data(table,&length);
    if(length!=sizeof(hhea)){hb_blob_destroy(table);goto done;}memcpy(hhea,data,sizeof(hhea));hb_blob_destroy(table);test_bitmap_u16(hhea+34u,16u);
    for(unsigned i=0u;i<16u;++i)test_bitmap_u16(hmtx+i*4u,512u);
    test_bitmap_u16(loca+6u,17u);test_bitmap_u16(loca+8u,34u);for(unsigned i=5u;i<=16u;++i)test_bitmap_u16(loca+i*2u,51u);
    test_bitmap_u16(cmap+2u,1u);test_bitmap_u16(cmap+4u,3u);test_bitmap_u16(cmap+6u,10u);test_bitmap_u32(cmap+8u,12u);
    test_bitmap_u16(cmap+12u,12u);test_bitmap_u32(cmap+16u,64u);test_bitmap_u32(cmap+24u,4u);
    const uint32_t first[]={32u,65u,77u,0xf002u},last[]={32u,72u,77u,0xf002u},glyphs[]={1u,2u,3u,4u};
    for(unsigned i=0u;i<4u;++i){test_bitmap_u32(cmap+28u+12u*i,first[i]);test_bitmap_u32(cmap+32u+12u*i,last[i]);test_bitmap_u32(cmap+36u+12u*i,glyphs[i]);}
    uint8_t layout[512]={0};unsigned lookup_count=duplicate?2u:1u,lookup=46u+2u*lookup_count,subtable=lookup+8u,n=expensive?8u:1u;
    test_bitmap_u32(layout,0x00010000u);test_bitmap_u16(layout+4u,10u);test_bitmap_u16(layout+6u,30u);test_bitmap_u16(layout+8u,44u);
    test_bitmap_u16(layout+10u,1u);test_bitmap_u32(layout+12u,HB_TAG('D','F','L','T'));test_bitmap_u16(layout+16u,8u);test_bitmap_u16(layout+18u,4u);
    test_bitmap_u16(layout+24u,0xffffu);test_bitmap_u16(layout+26u,1u);test_bitmap_u16(layout+30u,1u);
    test_bitmap_u32(layout+32u,profile==TEST_LOOKUP_LIGATURE?HB_TAG('l','i','g','a'):HB_TAG('m','a','r','k'));
    test_bitmap_u16(layout+36u,8u);test_bitmap_u16(layout+40u,1u);test_bitmap_u16(layout+44u,lookup_count);
    for(unsigned i=0u;i<lookup_count;++i)test_bitmap_u16(layout+46u+i*2u,lookup-44u);
    /* Only lookup0 is enabled; lookup1 tests unused array slots and teardown. */
    test_bitmap_u16(layout+lookup,profile==TEST_LOOKUP_LIGATURE?4u:2u);test_bitmap_u16(layout+lookup+4u,1u);test_bitmap_u16(layout+lookup+6u,8u);
    unsigned used=subtable;
    if(profile==TEST_LOOKUP_LIGATURE){test_bitmap_u16(layout+subtable,1u);test_bitmap_u16(layout+subtable+4u,n);used=subtable+6u+2u*n;
        for(unsigned i=0u;i<n;++i){test_bitmap_u16(layout+subtable+6u+i*2u,used-subtable);test_bitmap_u16(layout+used,1u);test_bitmap_u16(layout+used+2u,4u);
            test_bitmap_u16(layout+used+4u,4u);test_bitmap_u16(layout+used+6u,2u);test_bitmap_u16(layout+used+8u,2u);used+=10u;}}
    else if(profile==TEST_LOOKUP_PAIR1){test_bitmap_u16(layout+subtable,1u);test_bitmap_u16(layout+subtable+4u,4u);test_bitmap_u16(layout+subtable+8u,n);used=subtable+10u+2u*n;
        for(unsigned i=0u;i<n;++i){test_bitmap_u16(layout+subtable+10u+i*2u,used-subtable);test_bitmap_u16(layout+used,1u);test_bitmap_u16(layout+used+2u,2u);test_bitmap_u16(layout+used+4u,0xffc0u);used+=6u;}}
    else {test_bitmap_u16(layout+subtable,2u);test_bitmap_u16(layout+subtable+4u,4u);test_bitmap_u16(layout+subtable+12u,2u);test_bitmap_u16(layout+subtable+14u,2u);
        test_bitmap_u16(layout+subtable+22u,0xffc0u);used=subtable+24u;
        for(unsigned i=0u;i<2u;++i){test_bitmap_u16(layout+subtable+8u+i*2u,used-subtable);test_bitmap_u16(layout+used,2u);test_bitmap_u16(layout+used+2u,1u);
            test_bitmap_u16(layout+used+4u,expensive?1u:2u);test_bitmap_u16(layout+used+6u,expensive?8u:2u);test_bitmap_u16(layout+used+8u,1u);used+=10u;}}
    test_bitmap_u16(layout+subtable+2u,used-subtable);test_bitmap_u16(layout+used,1u);test_bitmap_u16(layout+used+2u,n);
    for(unsigned i=0u;i<n;++i)test_bitmap_u16(layout+used+4u+2u*i,expensive?i+1u:2u);used+=4u+2u*n;
    if(!test_bitmap_table(builder,HB_TAG('m','a','x','p'),maxp,sizeof(maxp)) || !test_bitmap_table(builder,HB_TAG('h','h','e','a'),hhea,sizeof(hhea)) ||
       !test_bitmap_table(builder,HB_TAG('h','m','t','x'),hmtx,sizeof(hmtx)) || !test_bitmap_table(builder,HB_TAG('l','o','c','a'),loca,sizeof(loca)) ||
       !test_bitmap_table(builder,HB_TAG('c','m','a','p'),cmap,sizeof(cmap)) ||
       (profile!=TEST_LOOKUP_EMPTY && !test_bitmap_table(builder,profile==TEST_LOOKUP_LIGATURE?HB_TAG('G','S','U','B'):HB_TAG('G','P','O','S'),layout,used)))goto done;
    result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
#endif
