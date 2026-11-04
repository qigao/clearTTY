#ifndef CLEARTTY_KERN_OWNER_FONT_FIXTURE_H
#define CLEARTTY_KERN_OWNER_FONT_FIXTURE_H
#include "lookup_owner_font_fixture.h"
#include <hb-aat.h>
#include <stdlib.h>

enum {TEST_KERN_OT0,TEST_KERN_AAT0,TEST_KERN_AAT3,TEST_KERN_KERX0,TEST_KERN_KERX1,TEST_KERN_AAT1,TEST_KERN_PROFILES};
static inline bool test_kern_extended(unsigned profile) {return profile==TEST_KERN_KERX0 || profile==TEST_KERN_KERX1;}
static inline bool test_kern_state(unsigned profile) {return profile==TEST_KERN_KERX1 || profile==TEST_KERN_AAT1;}
/* Authored pair subtables contribute -64 per A+A pair. State machines push
 * and immediately adjust each A by -64 (advance and offset), ending the action
 * with its low bit. AAT format3 collects the complete actual glyph range.
 * Large profiles add gid600/1024 to pair/class collections and have real1025
 * glyph metrics/loca. Only gid2/3/4 have outlines; no host font or GPOS. */
static hb_blob_t *test_kern_owner_font(unsigned profile,unsigned records,bool large) {
    if(profile>=TEST_KERN_PROFILES || records>65u)return NULL;
    hb_blob_t *base=test_lookup_owner_font(TEST_LOOKUP_EMPTY,false,false),*result=NULL;
    hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();hb_tag_t tags[64];unsigned count=64u;
    if(hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){hb_blob_t *table=hb_face_reference_table(source,tags[i]);bool ok=hb_face_builder_add_table(builder,tags[i],table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    unsigned glyph_count=large?1025u:16u;
    if(large){uint8_t maxp[32]={0},hhea[36]={0},hmtx[4100]={0},loca[2052]={0};unsigned size=0u;
        hb_blob_t *table=hb_face_reference_table(source,HB_TAG('m','a','x','p'));const char *data=hb_blob_get_data(table,&size);
        if(size!=sizeof(maxp)){hb_blob_destroy(table);goto done;}memcpy(maxp,data,size);hb_blob_destroy(table);test_bitmap_u16(maxp+4u,glyph_count);
        table=hb_face_reference_table(source,HB_TAG('h','h','e','a'));data=hb_blob_get_data(table,&size);
        if(size!=sizeof(hhea)){hb_blob_destroy(table);goto done;}memcpy(hhea,data,size);hb_blob_destroy(table);test_bitmap_u16(hhea+34u,glyph_count);
        for(unsigned i=0u;i<glyph_count;++i)test_bitmap_u16(hmtx+4u*i,512u);test_bitmap_u16(loca+6u,17u);test_bitmap_u16(loca+8u,34u);
        for(unsigned i=5u;i<=glyph_count;++i)test_bitmap_u16(loca+2u*i,51u);
        if(!test_bitmap_table(builder,HB_TAG('m','a','x','p'),maxp,sizeof(maxp)) || !test_bitmap_table(builder,HB_TAG('h','h','e','a'),hhea,sizeof(hhea)) ||
           !test_bitmap_table(builder,HB_TAG('h','m','t','x'),hmtx,sizeof(hmtx)) || !test_bitmap_table(builder,HB_TAG('l','o','c','a'),loca,sizeof(loca)))goto done;}
    bool extended=test_kern_extended(profile),state=test_kern_state(profile),ot=profile==TEST_KERN_OT0;
    uint8_t subtable[4096]={0};unsigned header=extended?12u:ot?6u:8u,used=header,format=state?1u:profile==TEST_KERN_AAT3?3u:0u;
    if(state){unsigned machine=header,classes=large?1023u:1u,lookup=extended?6u+2u*classes:4u+classes,prefix=extended?20u:10u;
        unsigned class_offset=prefix,state_offset=class_offset+lookup,entry_offset=state_offset+(extended?20u:10u),action_offset=entry_offset+(extended?12u:8u);
        if(extended){test_bitmap_u32(subtable+machine,5u);test_bitmap_u32(subtable+machine+4u,class_offset);test_bitmap_u32(subtable+machine+8u,state_offset);test_bitmap_u32(subtable+machine+12u,entry_offset);test_bitmap_u32(subtable+machine+16u,action_offset);}
        else {test_bitmap_u16(subtable+machine,5u);test_bitmap_u16(subtable+machine+2u,class_offset);test_bitmap_u16(subtable+machine+4u,state_offset);test_bitmap_u16(subtable+machine+6u,entry_offset);test_bitmap_u16(subtable+machine+8u,action_offset);}
        unsigned cls=machine+class_offset;if(extended){test_bitmap_u16(subtable+cls,8u);cls+=2u;}test_bitmap_u16(subtable+cls,2u);test_bitmap_u16(subtable+cls+2u,classes);cls+=4u;
        for(unsigned i=0u;i<classes;++i){unsigned value=i==0u || i+2u==600u || i+2u==1024u?4u:1u;if(extended)test_bitmap_u16(subtable+cls+2u*i,value);else subtable[cls+i]=(uint8_t)value;}
        for(unsigned row=0u;row<2u;++row){if(extended)test_bitmap_u16(subtable+machine+state_offset+2u*(row*5u+4u),1u);else subtable[machine+state_offset+row*5u+4u]=1u;}
        unsigned entries=machine+entry_offset;if(extended){test_bitmap_u16(subtable+entries+4u,0xffffu);test_bitmap_u16(subtable+entries+8u,0x8000u);}
        else {test_bitmap_u16(subtable+entries,state_offset);test_bitmap_u16(subtable+entries+4u,state_offset);test_bitmap_u16(subtable+entries+6u,0x8000u|action_offset);}
        test_bitmap_u16(subtable+machine+action_offset,0xffc1u);used=machine+action_offset+2u;
    } else if(profile==TEST_KERN_AAT3){test_bitmap_u16(subtable+used,glyph_count);subtable[used+2u]=2u;subtable[used+3u]=2u;subtable[used+4u]=2u;used+=6u;
        test_bitmap_u16(subtable+used+2u,0xffc0u);used+=4u;subtable[used+2u]=1u;subtable[used+glyph_count+2u]=1u;used+=2u*glyph_count;subtable[used+3u]=1u;used+=4u;
    } else {unsigned pairs=large?3u:1u,stride=extended?4u:2u,search=large?12u:6u;
        for(unsigned i=0u;i<4u;++i){unsigned value=i==0u?pairs:i==1u?search:i==2u?(large?1u:0u):pairs*6u-search;
            if(extended)test_bitmap_u32(subtable+used+i*stride,value);else test_bitmap_u16(subtable+used+i*stride,value);}used+=4u*stride;
        const unsigned ids[]={2u,600u,1024u};for(unsigned i=0u;i<pairs;++i){test_bitmap_u16(subtable+used,ids[i]);test_bitmap_u16(subtable+used+2u,ids[i]);test_bitmap_u16(subtable+used+4u,0xffc0u);used+=6u;}}
    if(extended){test_bitmap_u32(subtable,used);test_bitmap_u32(subtable+4u,format);}
    else if(ot){test_bitmap_u16(subtable+2u,used);subtable[4u]=(uint8_t)format;subtable[5u]=1u;}
    else {test_bitmap_u32(subtable,used);subtable[5u]=(uint8_t)format;}
    /* records<=65 and the authored subtable is bounded by its4096-byte array. */
    unsigned root_header=ot?4u:8u,size=root_header+records*used;uint8_t *table_bytes=calloc(1u,size);if(table_bytes==NULL)goto done;
    if(ot)test_bitmap_u16(table_bytes+2u,records);else {test_bitmap_u32(table_bytes,extended?0x00020000u:0x00010000u);test_bitmap_u32(table_bytes+4u,records);}
    for(unsigned i=0u;i<records;++i)memcpy(table_bytes+root_header+(size_t)i*used,subtable,used);
    bool added=test_bitmap_table(builder,extended?HB_TAG('k','e','r','x'):HB_TAG('k','e','r','n'),table_bytes,size);free(table_bytes);
    if(added)result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
#endif
