#ifndef CLEARTTY_CFF_DICT_OWNER_FONT_FIXTURE_H
#define CLEARTTY_CFF_DICT_OWNER_FONT_FIXTURE_H
#include "lookup_owner_font_fixture.h"
#include <stdlib.h>

enum {TEST_CFF_NAME,TEST_CFF_CID,TEST_CFF2,TEST_CFF_PROFILES};
/* All bytes are authored here. No glyf/loca remain: A/gid2 has the distinctive
 * design-unit box64,512,256,-512; M/gid3 is512x768. Fixed-width DICT integers
 * make offsets independent of their value. Counts<=65 and ops<=40 bound every
 * write below; INDEX offsets use four bytes to cover the complete fixture. */
static inline unsigned test_cff_integer(uint8_t *data,unsigned at,unsigned value) {
    data[at++]=29u;test_bitmap_u32(data+at,value);return at+4u;
}
static inline unsigned test_cff_op(uint8_t *data,unsigned at,unsigned value,unsigned op) {
    at=test_cff_integer(data,at,value);if(op>255u)data[at++]=12u;data[at++]=(uint8_t)op;return at;
}
static inline unsigned test_cff_private(uint8_t *data,unsigned at,unsigned size,unsigned offset) {
    at=test_cff_integer(data,at,size);return test_cff_op(data,at,offset,18u);
}
static inline unsigned test_cff_index(uint8_t *data,unsigned at,bool cff2,unsigned count,unsigned item_size) {
    unsigned width=cff2?4u:2u;if(cff2)test_bitmap_u32(data+at,count);else test_bitmap_u16(data+at,count);at+=width;
    if(count==0u)return at;data[at++]=4u;
    for(unsigned i=0u;i<=count;++i)test_bitmap_u32(data+at+4u*i,1u+i*item_size);
    return at+4u*(count+1u);
}
static hb_blob_t *test_cff_dict_owner_font(unsigned profile,unsigned dictionaries,unsigned ops) {
    if(profile>=TEST_CFF_PROFILES || dictionaries==0u || dictionaries>65u || ops>40u || (profile==TEST_CFF_NAME && dictionaries!=1u))return NULL;
    hb_blob_t *base=test_lookup_owner_font(TEST_LOOKUP_EMPTY,false,false),*result=NULL;
    hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();unsigned count=64u;hb_tag_t tags[64];
    if(hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){hb_tag_t tag=tags[i];if(tag==HB_TAG('g','l','y','f') || tag==HB_TAG('l','o','c','a') || tag==HB_TAG('m','a','x','p') || tag==HB_TAG('c','m','a','p'))continue;
        hb_blob_t *table=hb_face_reference_table(source,tag);bool ok=hb_face_builder_add_table(builder,tag,table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t *data=calloc(1u,65536u);if(data==NULL)goto done;bool cff2=profile==TEST_CFF2,cid=profile==TEST_CFF_CID;
    unsigned dict_ops=ops!=0u?ops:1u,top=0u,top_size=22u+6u*dict_ops+(profile==TEST_CFF_NAME?11u:14u)+(cid?23u:0u),at=0u;
    data[0]=cff2?2u:1u;data[2]=cff2?5u:4u;
    if(cff2){test_bitmap_u16(data+3u,top_size);top=5u;at=top+top_size;at=test_cff_index(data,at,true,0u,0u);}
    else {data[3]=4u;at=test_cff_index(data,4u,false,1u,4u);memcpy(data+at,"Test",4u);at+=4u;top=test_cff_index(data,at,false,1u,top_size);at=top+top_size;
        at=test_cff_index(data,at,false,0u,0u);at=test_cff_index(data,at,false,0u,0u);}
    unsigned charset=at;if(cid){data[at++]=0u;for(unsigned i=1u;i<16u;++i){test_bitmap_u16(data+at,i);at+=2u;}}
    unsigned select=at;if(profile!=TEST_CFF_NAME){data[at++]=0u;for(unsigned i=0u;i<16u;++i)data[at++]=(uint8_t)(i%dictionaries);}
    unsigned private_size=7u*ops,privates=at;
    for(unsigned i=0u;i<dictionaries;++i)for(unsigned j=0u;j<ops;++j)at=test_cff_op(data,at,7u,0x10au);
    unsigned fdarray=at;if(profile!=TEST_CFF_NAME){unsigned body=test_cff_index(data,at,cff2,dictionaries,11u*dict_ops);at=body;
        for(unsigned i=0u;i<dictionaries;++i)for(unsigned j=0u;j<dict_ops;++j)at=test_cff_private(data,at,private_size,privates+i*private_size);}
    unsigned charstrings=at;at=test_cff_index(data,at,cff2,16u,cff2?18u:19u);
    for(unsigned glyph=0u;glyph<16u;++glyph){uint8_t *cs=data+at;unsigned x=glyph==2u?64u:0u,w=glyph<2u?0u:glyph==2u?256u:glyph==5u?128u:512u,h=glyph<2u?0u:glyph==2u?512u:glyph==5u?128u:768u;
        /* x,0 rmoveto; (w,0),(0,h),(-w,0) rlineto; close adds the final edge. */
        cs[0]=28u;test_bitmap_u16(cs+1u,x);cs[3]=139u;cs[4]=21u;
        cs[5]=28u;test_bitmap_u16(cs+6u,w);cs[8]=139u;cs[9]=139u;cs[10]=28u;test_bitmap_u16(cs+11u,h);
        cs[13]=28u;test_bitmap_u16(cs+14u,65536u-w);cs[16]=139u;cs[17]=5u;if(!cff2)cs[18]=14u;at+=cff2?18u:19u;}
    /* FontMatrix is exactly1/1024, matching head.unitsPerEm rather than the
     * implicit CFF1/1000 matrix. BCD nibbles encode0.0009765625. */
    const uint8_t scale[]={30u,0x0au,0x00u,0x09u,0x76u,0x56u,0x25u,0xffu};unsigned cursor=top;
    memcpy(data+cursor,scale,sizeof(scale));cursor+=(unsigned)sizeof(scale);data[cursor++]=139u;data[cursor++]=139u;
    memcpy(data+cursor,scale,sizeof(scale));cursor+=(unsigned)sizeof(scale);data[cursor++]=139u;data[cursor++]=139u;data[cursor++]=12u;data[cursor++]=7u;
    for(unsigned j=0u;j<dict_ops;++j)cursor=test_cff_op(data,cursor,charstrings,17u);
    if(profile==TEST_CFF_NAME)cursor=test_cff_private(data,cursor,private_size,privates);
    else {cursor=test_cff_op(data,cursor,fdarray,0x124u);cursor=test_cff_op(data,cursor,select,0x125u);}
    if(cid){cursor=test_cff_integer(data,cursor,0u);cursor=test_cff_integer(data,cursor,0u);cursor=test_cff_op(data,cursor,0u,0x11eu);cursor=test_cff_op(data,cursor,charset,15u);}
    uint8_t maxp[6]={0},cmap[88]={0};test_bitmap_u32(maxp,0x00005000u);test_bitmap_u16(maxp+4u,16u);
    test_bitmap_u16(cmap+2u,1u);test_bitmap_u16(cmap+4u,3u);test_bitmap_u16(cmap+6u,10u);test_bitmap_u32(cmap+8u,12u);
    test_bitmap_u16(cmap+12u,12u);test_bitmap_u32(cmap+16u,76u);test_bitmap_u32(cmap+24u,5u);
    const unsigned cp[]={32u,65u,77u,0x301u,0xf002u},gid[]={1u,2u,3u,5u,4u};
    for(unsigned i=0u;i<5u;++i){test_bitmap_u32(cmap+28u+12u*i,cp[i]);test_bitmap_u32(cmap+32u+12u*i,cp[i]);test_bitmap_u32(cmap+36u+12u*i,gid[i]);}
    bool added=cursor==top+top_size && test_bitmap_table(builder,cff2?HB_TAG('C','F','F','2'):HB_TAG('C','F','F',' '),data,at) &&
        test_bitmap_table(builder,HB_TAG('m','a','x','p'),maxp,sizeof(maxp)) && test_bitmap_table(builder,HB_TAG('c','m','a','p'),cmap,sizeof(cmap));free(data);
    if(added)result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
#endif
