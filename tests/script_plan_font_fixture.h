#ifndef CLEARTTY_SCRIPT_PLAN_FONT_FIXTURE_H
#define CLEARTTY_SCRIPT_PLAN_FONT_FIXTURE_H
#include "plan_storage_font_fixture.h"
enum {TEST_SCRIPT_ARABIC,TEST_SCRIPT_HANGUL,TEST_SCRIPT_INDIC,TEST_SCRIPT_KHMER,TEST_SCRIPT_USE,TEST_SCRIPT_USE_ARABIC,TEST_SCRIPT_PROFILES};
typedef struct test_script_profile {hb_script_t script;hb_tag_t tag;uint32_t text[2];const char *utf8;} test_script_profile;
static const test_script_profile test_script_profiles[]={
    {HB_SCRIPT_ARABIC,HB_TAG('a','r','a','b'),{0x628u,0x628u},"\xd8\xa8\xd8\xa8"},
    {HB_SCRIPT_HANGUL,HB_TAG('h','a','n','g'),{0x1100u,0x1161u},"\xe1\x84\x80\xe1\x85\xa1"},
    {HB_SCRIPT_DEVANAGARI,HB_TAG('d','e','v','2'),{0x915u,0x94du},"\xe0\xa4\x95\xe0\xa5\x8d"},
    {HB_SCRIPT_KHMER,HB_TAG('k','h','m','r'),{0x1780u,0x17b6u},"\xe1\x9e\x80\xe1\x9e\xb6"},
    {HB_SCRIPT_BALINESE,HB_TAG('b','a','l','i'),{0x1b13u,0x1b44u},"\xe1\xac\x93\xe1\xad\x84"},
    {HB_SCRIPT_MONGOLIAN,HB_TAG('m','o','n','g'),{0x1820u,0x1821u},"\xe1\xa0\xa0\xe1\xa0\xa1"}};
/* Authored required ligature maps the actual script's two gid2 inputs to gid4.
 * Hangul instead admits composed AC00/gid4 from L/gid2+V/gid3. Arabic has an
 * explicit init lookup so it does not synthesize presentation-form lookups.
 * Coverage2..9 excludes SPACE, preventing a fake SPACE+BEH ligature when the
 * Arabic shaper processes a fixed-LTR terminal run in its native direction.
 * Other script data/reordering remains the native shaper's actual implementation. */
static hb_blob_t *test_script_plan_font(unsigned profile) {
    if(profile>=TEST_SCRIPT_PROFILES)return NULL;
    const test_script_profile *info=&test_script_profiles[profile];
    hb_blob_t *base=test_plan_storage_font(TEST_LOOKUP_LIGATURE,1u,true,false,NULL),*result=NULL;
    hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();hb_tag_t tags[64];unsigned count=64u;
    if(hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){if(tags[i]==HB_TAG('c','m','a','p'))continue;hb_blob_t *table=hb_face_reference_table(source,tags[i]);bool ok=false;
        if(tags[i]==HB_OT_TAG_GSUB){unsigned size=0u;const uint8_t *data=(const uint8_t *)hb_blob_get_data(table,&size);uint8_t layout[1024];
            if(size>=10u && size<=sizeof(layout)){unsigned list=test_plan_read_u16(data+6u),script=test_plan_read_u16(data+4u);
                if(list+8u<=size && script+8u<=size){memcpy(layout,data,size);test_bitmap_u32(layout+script+2u,info->tag);
                    if(profile==TEST_SCRIPT_ARABIC)test_bitmap_u32(layout+list+2u,HB_TAG('i','n','i','t'));
                    unsigned lookups=test_plan_read_u16(layout+8u),lookup=lookups+test_plan_read_u16(layout+lookups+2u),subtable=lookup+test_plan_read_u16(layout+lookup+6u);
                    unsigned coverage=subtable+test_plan_read_u16(layout+subtable+2u);
                    if(coverage+20u<=size){for(unsigned g=0u;g<8u;++g)test_bitmap_u16(layout+coverage+4u+g*2u,g+2u);ok=test_bitmap_table(builder,tags[i],layout,size);}}}}
        else ok=hb_face_builder_add_table(builder,tags[i],table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t cmap[112]={0};uint32_t points[6]={32u,65u,77u};unsigned glyphs[6]={1u,2u,3u},groups=3u;
    points[groups]=info->text[0];glyphs[groups++]=2u;
    if(info->text[1]!=info->text[0]){points[groups]=info->text[1];glyphs[groups++]=profile==TEST_SCRIPT_HANGUL?3u:2u;}
    if(profile==TEST_SCRIPT_HANGUL){points[groups]=0xac00u;glyphs[groups++]=4u;}
    test_bitmap_u16(cmap+2u,1u);test_bitmap_u16(cmap+4u,3u);test_bitmap_u16(cmap+6u,10u);test_bitmap_u32(cmap+8u,12u);
    test_bitmap_u16(cmap+12u,12u);test_bitmap_u32(cmap+16u,16u+12u*groups);test_bitmap_u32(cmap+24u,groups);
    for(unsigned i=0u;i<groups;++i){test_bitmap_u32(cmap+28u+i*12u,points[i]);test_bitmap_u32(cmap+32u+i*12u,points[i]);test_bitmap_u32(cmap+36u+i*12u,glyphs[i]);}
    if(test_bitmap_table(builder,HB_TAG('c','m','a','p'),cmap,28u+12u*groups))result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
#endif
