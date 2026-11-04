#ifndef CLEARTTY_ARABIC_OWNER_FONT_FIXTURE_H
#define CLEARTTY_ARABIC_OWNER_FONT_FIXTURE_H
#include "lookup_owner_font_fixture.h"

enum {TEST_ARABIC_SINGLE,TEST_ARABIC_LIGATURE,TEST_ARABIC_EMPTY,TEST_ARABIC_WIN1256,TEST_ARABIC_MANY,TEST_ARABIC_PROFILES};
static inline bool test_arabic_is_ligature(unsigned profile) {return profile==TEST_ARABIC_LIGATURE || profile==TEST_ARABIC_MANY;}
/* Authored cmap-only Arabic fonts deliberately have no GSUB/GPOS. BEH forms
 * map to outlined gid3/4; LAM+ALEF presentation forms ligate to outlined gid4.
 * The Windows-1256 profile supplies the five exact native classifier mappings.
 * Expanded metrics/loca keep every static-lookup output inside the actual font. */
static hb_blob_t *test_arabic_owner_font(unsigned profile) {
    if(profile>=TEST_ARABIC_PROFILES)return NULL;
    hb_blob_t *base=test_lookup_owner_font(TEST_LOOKUP_EMPTY,false,false),*result=NULL;
    hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();hb_tag_t tags[64];unsigned count=64u;
    if(hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){hb_blob_t *table=hb_face_reference_table(source,tags[i]);bool ok=hb_face_builder_add_table(builder,tags[i],table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    uint32_t points[20]={32u,65u,66u,77u};unsigned glyphs[20]={1u,2u,4u,3u},groups=4u;
    if(profile==TEST_ARABIC_LIGATURE){const uint32_t cp[]={0x627u,0x644u,0xfe8du,0xfe8eu,0xfeddu,0xfedeu,0xfedfu,0xfee0u,0xfefbu,0xfefcu};
        const unsigned gid[]={3u,2u,3u,9u,8u,7u,5u,6u,4u,4u};
        for(unsigned i=0u;i<10u;++i){points[groups]=cp[i];glyphs[groups++]=gid[i];}}
    else if(profile==TEST_ARABIC_WIN1256){const uint32_t cp[]={0x627u,0x628u,0x644u,0x649u,0x64au,0x652u};const unsigned gid[]={199u,200u,225u,236u,237u,250u};
        for(unsigned i=0u;i<6u;++i){points[groups]=cp[i];glyphs[groups++]=gid[i];}}
    else if(profile!=TEST_ARABIC_MANY){points[groups]=0x628u;glyphs[groups++]=2u;
        if(profile==TEST_ARABIC_SINGLE){const uint32_t cp[]={0xfe8fu,0xfe90u,0xfe91u,0xfe92u};const unsigned gid[]={3u,4u,3u,4u};
            for(unsigned i=0u;i<4u;++i){points[groups]=cp[i];glyphs[groups++]=gid[i];}}}
    for(unsigned i=1u;i<groups;++i)for(unsigned j=i;j>0u && points[j]<points[j-1u];--j){uint32_t cp=points[j];points[j]=points[j-1u];points[j-1u]=cp;
        unsigned gid=glyphs[j];glyphs[j]=glyphs[j-1u];glyphs[j-1u]=gid;}
    uint8_t cmap[268]={0};test_bitmap_u16(cmap+2u,1u);test_bitmap_u16(cmap+4u,3u);test_bitmap_u16(cmap+6u,10u);test_bitmap_u32(cmap+8u,12u);
    test_bitmap_u16(cmap+12u,12u);test_bitmap_u32(cmap+16u,16u+12u*groups);test_bitmap_u32(cmap+24u,groups);
    for(unsigned i=0u;i<groups;++i){test_bitmap_u32(cmap+28u+12u*i,points[i]);test_bitmap_u32(cmap+32u+12u*i,points[i]);test_bitmap_u32(cmap+36u+12u*i,glyphs[i]);}
    if(profile==TEST_ARABIC_MANY){const uint32_t first[]={32u,65u,66u,77u,0x600u,0xfb50u,0xfe70u},last[]={32u,65u,66u,77u,0x6ffu,0xfdffu,0xfeffu};
        const unsigned gid[]={1u,2u,4u,3u,16u,272u,960u};groups=7u;test_bitmap_u32(cmap+16u,16u+12u*groups);test_bitmap_u32(cmap+24u,groups);
        for(unsigned i=0u;i<groups;++i){test_bitmap_u32(cmap+28u+12u*i,first[i]);test_bitmap_u32(cmap+32u+12u*i,last[i]);test_bitmap_u32(cmap+36u+12u*i,gid[i]);}}
    if(!test_bitmap_table(builder,HB_TAG('c','m','a','p'),cmap,28u+12u*groups))goto done;
    if(profile==TEST_ARABIC_WIN1256 || profile==TEST_ARABIC_MANY){uint8_t maxp[32]={0},hhea[36]={0},hmtx[4608]={0},loca[2306]={0};unsigned size=0u,glyph_count=profile==TEST_ARABIC_WIN1256?256u:1152u;
        hb_blob_t *table=hb_face_reference_table(source,HB_TAG('m','a','x','p'));const char *data=hb_blob_get_data(table,&size);
        if(size!=sizeof(maxp)){hb_blob_destroy(table);goto done;}memcpy(maxp,data,size);hb_blob_destroy(table);test_bitmap_u16(maxp+4u,glyph_count);
        table=hb_face_reference_table(source,HB_TAG('h','h','e','a'));data=hb_blob_get_data(table,&size);
        if(size!=sizeof(hhea)){hb_blob_destroy(table);goto done;}memcpy(hhea,data,size);hb_blob_destroy(table);test_bitmap_u16(hhea+34u,glyph_count);
        for(unsigned i=0u;i<glyph_count;++i)test_bitmap_u16(hmtx+4u*i,512u);test_bitmap_u16(loca+6u,17u);test_bitmap_u16(loca+8u,34u);
        for(unsigned i=5u;i<=glyph_count;++i)test_bitmap_u16(loca+2u*i,51u);
        if(!test_bitmap_table(builder,HB_TAG('m','a','x','p'),maxp,sizeof(maxp)) || !test_bitmap_table(builder,HB_TAG('h','h','e','a'),hhea,sizeof(hhea)) ||
           !test_bitmap_table(builder,HB_TAG('h','m','t','x'),hmtx,4u*glyph_count) || !test_bitmap_table(builder,HB_TAG('l','o','c','a'),loca,2u*(glyph_count+1u)))goto done;}
    result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
#endif
