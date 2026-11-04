#ifndef CLEARTTY_AAT_OWNER_FONT_FIXTURE_H
#define CLEARTTY_AAT_OWNER_FONT_FIXTURE_H
#include "lookup_owner_font_fixture.h"
#include <hb-aat.h>
enum {TEST_AAT_MORX,TEST_AAT_MORT,TEST_AAT_KERN,TEST_AAT_KINDS};
/* Authored morx/mort noncontextual lookup: A/gid2 -> M/gid3, controlled by
 * common-ligatures selectors2/3. All chains/subtables have the same idempotent
 * lookup. No GSUB/GPOS or host font is involved. Legacy kern instead defines
 * pair(gid2,gid2)=-64 font units and exercises the shared AAT scratch class. */
static hb_blob_t *test_aat_owner_font(unsigned kind,unsigned chains,unsigned subtables) {
    if(kind>=TEST_AAT_KINDS || chains>9u || subtables>9u)return NULL;
    hb_blob_t *base=test_lookup_owner_font(TEST_LOOKUP_EMPTY,false,false),*result=NULL;
    hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();hb_tag_t tags[64];unsigned count=64u;
    if(hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){hb_blob_t *table=hb_face_reference_table(source,tags[i]);bool ok=hb_face_builder_add_table(builder,tags[i],table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    if(kind==TEST_AAT_KERN){uint8_t kern[24]={0};test_bitmap_u16(kern+2u,1u);test_bitmap_u16(kern+6u,20u);test_bitmap_u16(kern+8u,1u);
        test_bitmap_u16(kern+10u,1u);test_bitmap_u16(kern+12u,6u);test_bitmap_u16(kern+18u,2u);test_bitmap_u16(kern+20u,2u);test_bitmap_u16(kern+22u,0xffc0u);
        if(test_bitmap_table(builder,HB_TAG('k','e','r','n'),kern,sizeof(kern)))result=hb_face_reference_blob(builder);goto done;}
    uint8_t feat[32]={0};test_bitmap_u32(feat,0x00010000u);test_bitmap_u16(feat+4u,1u);test_bitmap_u16(feat+12u,1u);test_bitmap_u16(feat+14u,2u);
    test_bitmap_u32(feat+16u,24u);test_bitmap_u16(feat+22u,256u);test_bitmap_u16(feat+24u,2u);test_bitmap_u16(feat+26u,257u);test_bitmap_u16(feat+28u,3u);test_bitmap_u16(feat+30u,258u);
    uint8_t morph[4096]={0};test_bitmap_u16(morph,kind==TEST_AAT_MORX?2u:1u);test_bitmap_u32(morph+4u,chains);unsigned used=8u;
    for(unsigned c=0u;c<chains;++c){unsigned first=used,header=kind==TEST_AAT_MORX?16u:12u;test_bitmap_u32(morph+first,1u);
        if(kind==TEST_AAT_MORX){test_bitmap_u32(morph+first+8u,2u);test_bitmap_u32(morph+first+12u,subtables);}
        else {test_bitmap_u16(morph+first+8u,2u);test_bitmap_u16(morph+first+10u,subtables);}used+=header;
        test_bitmap_u16(morph+used,1u);test_bitmap_u16(morph+used+2u,2u);test_bitmap_u32(morph+used+4u,1u);test_bitmap_u32(morph+used+8u,UINT32_MAX);used+=12u;
        test_bitmap_u16(morph+used,1u);test_bitmap_u16(morph+used+2u,3u);test_bitmap_u32(morph+used+8u,UINT32_MAX-1u);used+=12u;
        for(unsigned s=0u;s<subtables;++s){unsigned subheader=kind==TEST_AAT_MORX?12u:8u;
            if(kind==TEST_AAT_MORX){test_bitmap_u32(morph+used,20u);test_bitmap_u32(morph+used+4u,0x20000004u);test_bitmap_u32(morph+used+8u,1u);}
            else {test_bitmap_u16(morph+used,16u);test_bitmap_u16(morph+used+2u,0x2004u);test_bitmap_u32(morph+used+4u,1u);}
            test_bitmap_u16(morph+used+subheader,8u);test_bitmap_u16(morph+used+subheader+2u,2u);test_bitmap_u16(morph+used+subheader+4u,1u);test_bitmap_u16(morph+used+subheader+6u,3u);used+=subheader+8u;}
        test_bitmap_u32(morph+first+4u,used-first);
    }
    if(!test_bitmap_table(builder,HB_TAG('f','e','a','t'),feat,sizeof(feat)) || !test_bitmap_table(builder,kind==TEST_AAT_MORX?HB_TAG('m','o','r','x'):HB_TAG('m','o','r','t'),morph,used))goto done;
    result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
#endif
