#ifndef CLEARTTY_CONTEXT_OWNER_FONT_FIXTURE_H
#define CLEARTTY_CONTEXT_OWNER_FONT_FIXTURE_H
#include "lookup_owner_font_fixture.h"

/* Authored format3 contextual rules match n As, expand their first A, then
 * substitute its first result with B. Chain rules require B on either side.
 * Separate lookup records force native match-position growth after recursion. */
static hb_blob_t *test_context_owner_font_impl(bool chain,unsigned n,unsigned expansion,unsigned rounds,bool position) {
    if(n==0u || n>65u || expansion==0u || expansion>5u || rounds==0u || rounds>3u)return NULL;
    hb_blob_t *base=test_lookup_owner_font(TEST_LOOKUP_EMPTY,false,false),*result=NULL;
    hb_face_t *source=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;if(hb_face_get_table_tags(source,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i){hb_tag_t tag=tags[i];if(tag==HB_TAG('G','S','U','B') || tag==HB_TAG('c','m','a','p'))continue;
        hb_blob_t *table=hb_face_reference_table(source,tag);bool ok=hb_face_builder_add_table(builder,tag,table)!=0;hb_blob_destroy(table);if(!ok)goto done;}
    uint8_t cmap[76]={0},layout[2048]={0};
    test_bitmap_u16(cmap+2u,1u);test_bitmap_u16(cmap+4u,3u);test_bitmap_u16(cmap+6u,10u);test_bitmap_u32(cmap+8u,12u);
    test_bitmap_u16(cmap+12u,12u);test_bitmap_u32(cmap+16u,64u);test_bitmap_u32(cmap+24u,4u);
    const unsigned chars[]={32u,65u,66u,77u},glyphs[]={1u,2u,4u,3u};
    for(unsigned i=0u;i<4u;++i){test_bitmap_u32(cmap+28u+i*12u,chars[i]);test_bitmap_u32(cmap+32u+i*12u,chars[i]);test_bitmap_u32(cmap+36u+i*12u,glyphs[i]);}
    test_bitmap_u32(layout,0x10000u);test_bitmap_u16(layout+4u,10u);test_bitmap_u16(layout+6u,30u);test_bitmap_u16(layout+8u,46u);
    test_bitmap_u16(layout+10u,1u);test_bitmap_u32(layout+12u,HB_TAG('D','F','L','T'));test_bitmap_u16(layout+16u,8u);test_bitmap_u16(layout+18u,4u);
    test_bitmap_u16(layout+24u,0xffffu);test_bitmap_u16(layout+26u,1u);test_bitmap_u16(layout+30u,1u);test_bitmap_u32(layout+32u,position?HB_TAG('m','a','r','k'):HB_TAG('c','a','l','t'));
    test_bitmap_u16(layout+36u,8u);test_bitmap_u16(layout+40u,2u);test_bitmap_u16(layout+44u,3u);test_bitmap_u16(layout+46u,4u);
    unsigned used=56u;
    /* Enabled lookup3 is an identity substitution. A cold row must not lazily
     * allocate its accelerator after lookup0 has already failed. */
    for(unsigned lookup=0u;lookup<4u;++lookup){test_bitmap_u16(layout+48u+2u*lookup,used-46u);unsigned outer=used;used+=8u;
        test_bitmap_u16(layout+outer,lookup==0u?(position?(chain?8u:7u):(chain?6u:5u)):(position?1u:(lookup==1u?2u:1u)));test_bitmap_u16(layout+outer+4u,1u);test_bitmap_u16(layout+outer+6u,8u);
        unsigned sub=used;
        if(lookup==0u){test_bitmap_u16(layout+used,3u);used+=2u;unsigned back=0u,look=0u;
            if(chain){test_bitmap_u16(layout+used,1u);back=used+2u;used+=4u;}
            test_bitmap_u16(layout+used,n);used+=2u;unsigned inputs=used;if(!chain){test_bitmap_u16(layout+used,rounds+1u);used+=2u;inputs=used;}used+=2u*n;
            if(chain){test_bitmap_u16(layout+used,1u);look=used+2u;used+=4u;test_bitmap_u16(layout+used,rounds+1u);used+=2u;}
            for(unsigned r=0u;r<=rounds;++r){test_bitmap_u16(layout+used+2u,r==rounds?2u:1u);used+=4u;}
            for(unsigned i=0u;i<n+(chain?2u:0u);++i){unsigned slot=i<n?inputs+2u*i:(i==n?back:look);test_bitmap_u16(layout+slot,used-sub);
                test_bitmap_u16(layout+used,1u);test_bitmap_u16(layout+used+2u,1u);test_bitmap_u16(layout+used+4u,i<n?2u:4u);used+=6u;}}
        else if(position){test_bitmap_u16(layout+sub,1u);test_bitmap_u16(layout+sub+2u,8u);test_bitmap_u16(layout+sub+4u,4u);test_bitmap_u16(layout+sub+6u,lookup==3u?0u:0xffc0u);
            test_bitmap_u16(layout+sub+8u,1u);test_bitmap_u16(layout+sub+10u,1u);test_bitmap_u16(layout+sub+12u,2u);used=sub+14u;}
        else if(lookup==1u){test_bitmap_u16(layout+sub,1u);test_bitmap_u16(layout+sub+4u,1u);test_bitmap_u16(layout+sub+6u,8u);
            test_bitmap_u16(layout+sub+8u,expansion);for(unsigned i=0u;i<expansion;++i)test_bitmap_u16(layout+sub+10u+2u*i,2u);used=sub+10u+2u*expansion;
            test_bitmap_u16(layout+sub+2u,used-sub);test_bitmap_u16(layout+used,1u);test_bitmap_u16(layout+used+2u,1u);test_bitmap_u16(layout+used+4u,2u);used+=6u;}
        else{test_bitmap_u16(layout+sub,2u);test_bitmap_u16(layout+sub+2u,8u);test_bitmap_u16(layout+sub+4u,1u);test_bitmap_u16(layout+sub+6u,lookup==2u?4u:2u);
            test_bitmap_u16(layout+sub+8u,1u);test_bitmap_u16(layout+sub+10u,1u);test_bitmap_u16(layout+sub+12u,2u);used=sub+14u;}}
    if(!test_bitmap_table(builder,HB_TAG('c','m','a','p'),cmap,sizeof(cmap)) || !test_bitmap_table(builder,position?HB_TAG('G','P','O','S'):HB_TAG('G','S','U','B'),layout,used))goto done;
    result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(source);hb_blob_destroy(base);return result;
}
static inline hb_blob_t *test_context_owner_font_rounds(bool chain,unsigned n,unsigned expansion,unsigned rounds) {
    return test_context_owner_font_impl(chain,n,expansion,rounds,false);
}
static inline hb_blob_t *test_context_position_font(bool chain,unsigned n) {
    return test_context_owner_font_impl(chain,n,1u,1u,true);
}
static inline hb_blob_t *test_context_owner_font(bool chain,unsigned n,unsigned expansion) {
    return test_context_owner_font_rounds(chain,n,expansion,1u);
}
#endif
