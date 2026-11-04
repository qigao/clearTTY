#ifndef CLEARTTY_CFF_BLEND_OWNER_FONT_FIXTURE_H
#define CLEARTTY_CFF_BLEND_OWNER_FONT_FIXTURE_H
#include "cff_dict_owner_font_fixture.h"

/* Authored CFF2 only: A's width/height change by128 times the first region's
 * scalar. Other regions have zero deltas. M and the mark stay static, and
 * .notdef/space have no ink. No glyf/gvar/HVAR or installed fonts participate. */
static inline unsigned test_cff_blend_operand(uint8_t *data,unsigned at,int base,int delta,unsigned regions) {
    data[at++]=28u;test_bitmap_u16(data+at,(unsigned)base&0xffffu);at+=2u;
    for(unsigned i=0u;i<regions;++i){data[at++]=28u;test_bitmap_u16(data+at,i==0u?((unsigned)delta&0xffffu):0u);at+=2u;}
    data[at++]=140u;data[at++]=16u;return at;
}
static hb_blob_t *test_cff_blend_owner_font_kind(unsigned regions,unsigned malformed) {
    if((regions!=0u && regions!=1u && regions!=17u) || malformed>3u)return NULL;
    hb_blob_t *base=test_cff_dict_owner_font(TEST_CFF2,1u,1u),*result=NULL;hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;if(base==NULL || hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){if(tags[i]==HB_TAG('C','F','F','2'))continue;hb_blob_t *table=hb_face_reference_table(source,tags[i]);bool ok=hb_face_builder_add_table(builder,tags[i],table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t data[8192]={0};data[0]=2u;data[2]=5u;test_bitmap_u16(data+3u,48u);unsigned at=test_cff_index(data,53u,true,0u,0u),select=at;at+=17u;
    unsigned fdarray=at;at=test_cff_index(data,at,true,1u,11u);unsigned private_offset=at+11u;at=test_cff_private(data,at,0u,private_offset);
    unsigned vstore=at,store=at+2u;at=store+12u+4u+regions*6u;unsigned variation_data=at;
    test_bitmap_u16(data+store,1u);test_bitmap_u32(data+store+2u,12u);test_bitmap_u16(data+store+6u,1u);test_bitmap_u32(data+store+8u,variation_data-store);
    test_bitmap_u16(data+store+12u,1u);test_bitmap_u16(data+store+14u,regions);
    for(unsigned i=0u;i<regions;++i){test_bitmap_u16(data+store+18u+6u*i,0x4000u);test_bitmap_u16(data+store+20u+6u*i,0x4000u);}
    test_bitmap_u16(data+variation_data+4u,regions);at+=6u;for(unsigned i=0u;i<regions;++i){test_bitmap_u16(data+at,i);at+=2u;}test_bitmap_u16(data+vstore,at-store);
    unsigned strings=at,header=4u+1u+17u*4u;test_bitmap_u32(data+strings,16u);data[strings+4u]=4u;at+=header;
    for(unsigned glyph=0u;glyph<16u;++glyph){test_bitmap_u32(data+strings+5u+glyph*4u,at-strings-header+1u);
        if(glyph==2u){
            /* A permitted zero-value blend precedes the first move, then three
             * blends construct the rectangle (w,0),(0,h),(-w,0). */
            if(malformed==1u){data[at++]=28u;test_bitmap_u16(data+at,32767u);at+=2u;}else if(malformed!=3u)data[at++]=malformed==2u?138u:139u;
            data[at++]=16u;data[at++]=28u;test_bitmap_u16(data+at,64u);at+=2u;data[at++]=139u;data[at++]=21u;
            at=test_cff_blend_operand(data,at,256,128,regions);data[at++]=139u;data[at++]=139u;
            at=test_cff_blend_operand(data,at,512,128,regions);at=test_cff_blend_operand(data,at,-256,-128,regions);data[at++]=139u;data[at++]=5u;
        }else {unsigned w=glyph<2u?0u:glyph==5u?128u:512u,h=glyph<2u?0u:glyph==5u?128u:768u;
            data[at++]=139u;data[at++]=139u;data[at++]=21u;data[at++]=28u;test_bitmap_u16(data+at,w);at+=2u;data[at++]=139u;data[at++]=139u;data[at++]=28u;test_bitmap_u16(data+at,h);at+=2u;data[at++]=28u;test_bitmap_u16(data+at,(65536u-w)&0xffffu);at+=2u;data[at++]=139u;data[at++]=5u;}}
    test_bitmap_u32(data+strings+5u+16u*4u,at-strings-header+1u);
    hb_blob_t *old=hb_face_reference_table(source,HB_TAG('C','F','F','2'));unsigned old_size=0u;const char *old_data=hb_blob_get_data(old,&old_size);
    if(old_size<27u){hb_blob_destroy(old);goto done;}memcpy(data+5u,old_data+5u,22u);hb_blob_destroy(old);
    unsigned cursor=27u;cursor=test_cff_op(data,cursor,strings,17u);cursor=test_cff_op(data,cursor,fdarray,0x124u);cursor=test_cff_op(data,cursor,select,0x125u);cursor=test_cff_op(data,cursor,vstore,24u);
    uint8_t fvar[36]={0};test_bitmap_u32(fvar,0x00010000u);test_bitmap_u16(fvar+4u,16u);test_bitmap_u16(fvar+6u,2u);test_bitmap_u16(fvar+8u,1u);test_bitmap_u16(fvar+10u,20u);test_bitmap_u16(fvar+14u,8u);
    test_bitmap_u32(fvar+16u,HB_TAG('w','g','h','t'));test_bitmap_u32(fvar+20u,100u<<16u);test_bitmap_u32(fvar+24u,400u<<16u);test_bitmap_u32(fvar+28u,900u<<16u);test_bitmap_u16(fvar+34u,256u);
    if(cursor==53u && test_bitmap_table(builder,HB_TAG('C','F','F','2'),data,at) && test_bitmap_table(builder,HB_TAG('f','v','a','r'),fvar,sizeof(fvar)))result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
static inline hb_blob_t *test_cff_blend_owner_font(unsigned regions) {return test_cff_blend_owner_font_kind(regions,0u);}
#endif
