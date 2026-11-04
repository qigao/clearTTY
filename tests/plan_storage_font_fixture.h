#ifndef CLEARTTY_PLAN_STORAGE_FONT_FIXTURE_H
#define CLEARTTY_PLAN_STORAGE_FONT_FIXTURE_H
#include "lookup_owner_font_fixture.h"
#include <stdlib.h>
static unsigned test_plan_read_u16(const uint8_t *bytes) {return ((unsigned)bytes[0]<<8u)|bytes[1];}
static int test_plan_compare_tag(const void *left,const void *right) {hb_tag_t a=*(const hb_tag_t *)left,b=*(const hb_tag_t *)right;return (a>b)-(a<b);}
/* Pinned HB integer-hash inverse, used only to author colliding INPUT tags.
 * Sixty-four extras collide modulo251 in its initial256-slot index table.
 * Expected feature membership, lookup indices and glyph/advance results below
 * are independent of that hash. These are binary OpenType tags, not INI text. */
static hb_tag_t test_plan_tag(unsigned index) {return ((uint32_t)(index+1u)*251u*244002641u)&0x3fffffffu;}
static hb_tag_t test_plan_original(unsigned profile) {return profile==TEST_LOOKUP_LIGATURE?HB_TAG('l','i','g','a'):HB_TAG('m','a','r','k');}
static hb_blob_t *test_plan_storage_font_script(unsigned profile,unsigned extras,bool required,bool duplicate,hb_feature_t *features,hb_tag_t script) {
    if(extras>129u)return NULL;
    hb_tag_t extra_tags[129];for(unsigned i=0u;i<extras;++i)extra_tags[i]=test_plan_tag(i);qsort(extra_tags,extras,sizeof(hb_tag_t),test_plan_compare_tag);
    if(features!=NULL)for(unsigned i=0u;i<extras;++i)features[i]=(hb_feature_t){extra_tags[i],1u,HB_FEATURE_GLOBAL_START,HB_FEATURE_GLOBAL_END};
    hb_blob_t *base=test_lookup_owner_font(profile,true,true),*result=NULL;hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;if(hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    hb_tag_t layout_tag=profile==TEST_LOOKUP_LIGATURE?HB_OT_TAG_GSUB:HB_OT_TAG_GPOS;
    for(unsigned i=0u;i<count;++i){if(tags[i]==layout_tag)continue;hb_blob_t *table=hb_face_reference_table(source,tags[i]);bool ok=hb_face_builder_add_table(builder,tags[i],table)!=0;
        hb_blob_destroy(table);if(!ok)goto done;}
    hb_blob_t *table=hb_face_reference_table(source,layout_tag);unsigned size=0u;const uint8_t *data=(const uint8_t *)hb_blob_get_data(table,&size);
    if(size<10u){hb_blob_destroy(table);goto done;}unsigned old_lookup=test_plan_read_u16(data+8u);if(old_lookup>size){hb_blob_destroy(table);goto done;}
    uint8_t layout[8192]={0};unsigned n=extras+1u+(duplicate && extras!=0u?1u:0u),feature_list=28u+2u*n,lookup_list=feature_list+2u+12u*n;
    if(size-old_lookup>sizeof(layout)-lookup_list){hb_blob_destroy(table);goto done;}
    test_bitmap_u32(layout,0x00010000u);test_bitmap_u16(layout+4u,10u);test_bitmap_u16(layout+6u,feature_list);test_bitmap_u16(layout+8u,lookup_list);
    test_bitmap_u16(layout+10u,1u);test_bitmap_u32(layout+12u,script);test_bitmap_u16(layout+16u,8u);test_bitmap_u16(layout+18u,4u);
    test_bitmap_u16(layout+24u,required?n-1u:0xffffu);test_bitmap_u16(layout+26u,n);test_bitmap_u16(layout+feature_list,n);
    for(unsigned i=0u;i<n;++i){test_bitmap_u16(layout+28u+2u*i,i);unsigned extra_index=i;
        bool repeated=duplicate && extras!=0u && i==1u;if(duplicate && extras!=0u && i>0u)--extra_index;
        hb_tag_t tag=i==n-1u?test_plan_original(profile):extra_tags[extra_index];unsigned record=feature_list+2u+i*6u,body=feature_list+2u+n*6u+i*6u;
        test_bitmap_u32(layout+record,tag);test_bitmap_u16(layout+record+4u,body-feature_list);test_bitmap_u16(layout+body+2u,1u);test_bitmap_u16(layout+body+4u,repeated?1u:0u);}
    memcpy(layout+lookup_list,data+old_lookup,size-old_lookup);unsigned length=lookup_list+size-old_lookup;hb_blob_destroy(table);
    if(test_bitmap_table(builder,layout_tag,layout,length))result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
static hb_blob_t *test_plan_storage_font(unsigned profile,unsigned extras,bool required,bool duplicate,hb_feature_t *features) {
    return test_plan_storage_font_script(profile,extras,required,duplicate,features,HB_TAG('D','F','L','T'));
}
#endif
