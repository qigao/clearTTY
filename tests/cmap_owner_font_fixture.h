#ifndef CLEARTTY_CMAP_OWNER_FONT_FIXTURE_H
#define CLEARTTY_CMAP_OWNER_FONT_FIXTURE_H
#include "lookup_owner_font_fixture.h"

enum {TEST_CMAP_4,TEST_CMAP_12,TEST_CMAP_6,TEST_CMAP_SYMBOL,TEST_CMAP_MACROMAN,TEST_CMAP_MACASCII,TEST_CMAP_PROFILES};
/* Authored mapping and UVS data. A/M map to gid2/3, explicit M+FE0F to4.
 * A and U+0141 exercise the fixed cache's low-eight-bit collision. Format12
 * also maps a supplementary scalar; .notdef/missing remain distinct from refusal.
 * The base supplies actual16-glyph metrics/outlines, independent of host fonts. */
static hb_blob_t *test_cmap_owner_font(unsigned profile) {
    if(profile>=TEST_CMAP_PROFILES)return NULL;
    hb_blob_t *base=test_lookup_owner_font(TEST_LOOKUP_EMPTY,false,false),*result=NULL;hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();hb_tag_t tags[64];unsigned count=64u;
    if(base==NULL || hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){if(tags[i]==HB_TAG('c','m','a','p'))continue;hb_blob_t *table=hb_face_reference_table(source,tags[i]);bool ok=hb_face_builder_add_table(builder,tags[i],table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t data[512]={0};test_bitmap_u16(data+2u,2u);unsigned platform=profile==TEST_CMAP_MACROMAN || profile==TEST_CMAP_MACASCII?1u:3u,encoding=profile==TEST_CMAP_12?10u:profile==TEST_CMAP_SYMBOL || profile==TEST_CMAP_MACROMAN?0u:profile==TEST_CMAP_MACASCII?7u:1u;
    /* Encoding records sort by platform/encoding: Unicode UVS comes first. */
    test_bitmap_u16(data+6u,5u);test_bitmap_u16(data+12u,platform);test_bitmap_u16(data+14u,encoding);test_bitmap_u32(data+16u,20u);uint8_t *table=data+20u;unsigned size=0u;
    if(profile==TEST_CMAP_12){const unsigned cps[]={32u,65u,77u,0x141u,0x4e2du,0xf002u,0x1f600u},gids[]={1u,2u,3u,4u,2u,4u,2u};
        size=16u+7u*12u;test_bitmap_u16(table,12u);test_bitmap_u32(table+4u,size);test_bitmap_u32(table+12u,7u);for(unsigned i=0u;i<7u;++i){test_bitmap_u32(table+16u+i*12u,cps[i]);test_bitmap_u32(table+20u+i*12u,cps[i]);test_bitmap_u32(table+24u+i*12u,gids[i]);}
    }else if(profile==TEST_CMAP_4 || profile==TEST_CMAP_SYMBOL){unsigned cps[]={32u,65u,77u,0x141u,0x4e2du,0xf002u,0xffffu};const unsigned gids[]={1u,2u,3u,4u,2u,4u,0u};
        if(profile==TEST_CMAP_SYMBOL){cps[0]=0xf002u;cps[1]=0xf020u;cps[2]=0xf041u;cps[3]=0xf04du;cps[4]=0xf141u;cps[5]=0xf14du;}
        const unsigned symbol_gids[]={4u,1u,2u,3u,4u,3u,0u};size=72u;test_bitmap_u16(table,4u);test_bitmap_u16(table+2u,size);test_bitmap_u16(table+6u,14u);test_bitmap_u16(table+8u,8u);test_bitmap_u16(table+10u,2u);test_bitmap_u16(table+12u,6u);
        for(unsigned i=0u;i<7u;++i){test_bitmap_u16(table+14u+2u*i,cps[i]);test_bitmap_u16(table+30u+2u*i,cps[i]);test_bitmap_u16(table+44u+2u*i,((profile==TEST_CMAP_SYMBOL?symbol_gids[i]:gids[i])+65536u-cps[i])&0xffffu);}
    }else {unsigned entries=profile==TEST_CMAP_MACROMAN?111u:46u;size=10u+entries*2u;test_bitmap_u16(table,6u);test_bitmap_u16(table+2u,size);test_bitmap_u16(table+6u,32u);test_bitmap_u16(table+8u,entries);
        test_bitmap_u16(table+10u,1u);test_bitmap_u16(table+10u+(65u-32u)*2u,2u);test_bitmap_u16(table+10u+(77u-32u)*2u,3u);if(profile==TEST_CMAP_MACROMAN)test_bitmap_u16(table+10u+(142u-32u)*2u,2u);}
    unsigned uvs=20u+size;test_bitmap_u32(data+8u,uvs);uint8_t *v=data+uvs;test_bitmap_u16(v,14u);test_bitmap_u32(v+2u,38u);test_bitmap_u32(v+6u,1u);v[11u]=0xfeu;v[12u]=0x0fu;test_bitmap_u32(v+13u,21u);test_bitmap_u32(v+17u,29u);
    test_bitmap_u32(v+21u,1u);v[27u]=65u;test_bitmap_u32(v+29u,1u);v[35u]=77u;test_bitmap_u16(v+36u,4u);
    if(test_bitmap_table(builder,HB_TAG('c','m','a','p'),data,uvs+38u))result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
#endif
