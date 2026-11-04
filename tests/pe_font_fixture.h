#ifndef CLEARTTY_PE_FONT_FIXTURE_H
#define CLEARTTY_PE_FONT_FIXTURE_H
#include "winfont_fixture.h"
enum { TEST_PE_REGULAR,TEST_PE_SIZES,TEST_PE_MULTILINGUAL,TEST_PE_SHARED,TEST_PE_HOLE_DEFAULT,TEST_PE_HOLE_BREAK,TEST_PE_UNKNOWN_CHARSET,TEST_PE_PROBE_CORRUPT };
/* Independent PE layout, authored raw FNT pixels. Layout bits: shifted root,
 * payload in another section, reversed section-table order. Language leaves
 * remain in numeric order; their physical order defines collection indices. */
static inline hb_blob_t *test_pe_font_charset(bool pe64,bool v3,unsigned layout,unsigned kind,unsigned charset,unsigned probe) {
    uint8_t bytes[65536] = {0}; hb_blob_t *fonts[2][2] = {{NULL,NULL},{NULL,NULL}};
    unsigned langs = kind == TEST_PE_MULTILINGUAL || kind == TEST_PE_SHARED ? 2u : 1u;
    for (unsigned l = 0; l < langs; ++l) for (unsigned f = 0; f < 2u; ++f) {
        unsigned shape = !f ? TEST_FNT_REGULAR : kind == TEST_PE_SIZES || (kind == TEST_PE_MULTILINGUAL && l) ? TEST_FNT_HEIGHT20 : TEST_FNT_BOLD;
        if (f && kind >= TEST_PE_HOLE_DEFAULT) shape = kind == TEST_PE_HOLE_DEFAULT ? TEST_FNT_HOLE_DEFAULT : kind == TEST_PE_HOLE_BREAK ? TEST_FNT_HOLE_BREAK : kind == TEST_PE_UNKNOWN_CHARSET ? TEST_FNT_UNKNOWN_CHARSET : TEST_FNT_PROBE_CORRUPT;
        fonts[l][f] = test_fnt_font_charset(f ? !v3 : v3,shape,charset,probe); if (!fonts[l][f] || !hb_blob_get_length(fonts[l][f])) goto failure;
        if (f && kind >= TEST_PE_HOLE_DEFAULT) { uint8_t *font = (uint8_t *)hb_blob_get_data_writable(fonts[l][f],NULL); if (!font) goto failure; test_winfont_u16(font+83u,700u); }
    }
    uint32_t shift = layout&1u ? 128u : 0u,root = 0x400u+shift,root_rva = 0x2000u+shift;
    bool separate = (layout&2u) != 0u; uint32_t cursor = separate ? 0x1000u : root+0x200u,begin = cursor;
    uint8_t *tree = bytes+root;
    test_winfont_u16(tree+12u,1u); test_winfont_u16(tree+14u,2u);
    test_winfont_u32(tree+16u,UINT32_C(0x80000180)); test_winfont_u32(tree+20u,UINT32_C(0x80000028));
    test_winfont_u32(tree+24u,7u); test_winfont_u32(tree+28u,UINT32_C(0x80000040));
    test_winfont_u32(tree+32u,8u); test_winfont_u32(tree+36u,UINT32_C(0x80000088));
    test_winfont_u16(tree+0x28u+14u,1u); test_winfont_u32(tree+0x38u,1u); test_winfont_u32(tree+0x3cu,UINT32_C(0x80000058));
    test_winfont_u16(tree+0x40u+12u,1u); test_winfont_u32(tree+0x50u,UINT32_C(0x800001a0)); test_winfont_u32(tree+0x54u,UINT32_C(0x80000070));
    test_winfont_u16(tree+0x58u+14u,1u); test_winfont_u32(tree+0x68u,0u); test_winfont_u32(tree+0x6cu,0x108u);
    test_winfont_u16(tree+0x70u+14u,langs); test_winfont_u32(tree+0x80u,0x409u); test_winfont_u32(tree+0x84u,0x118u);
    if (langs == 2u) { test_winfont_u32(tree+0x88u,0x804u); test_winfont_u32(tree+0x8cu,0x128u); }
    /* The font-name directory follows the largest possible FONTDIR language
     * table, leaving no overlapping headers in either language-count case. */
    test_winfont_u32(tree+36u,UINT32_C(0x80000098)); test_winfont_u16(tree+0x98u+14u,2u);
    test_winfont_u32(tree+0xa8u,1u); test_winfont_u32(tree+0xacu,UINT32_C(0x800000b8));
    test_winfont_u32(tree+0xb0u,2u); test_winfont_u32(tree+0xb4u,UINT32_C(0x800000d8));
    for (unsigned f = 0; f < 2u; ++f) {
        uint32_t at = 0xb8u+f*0x20u; test_winfont_u16(tree+at+14u,langs);
        for (unsigned l = 0; l < langs; ++l) { test_winfont_u32(tree+at+16u+l*8u,l ? 0x804u : 0x409u); test_winfont_u32(tree+at+20u+l*8u,0x138u+(f*2u+l)*16u); }
    }
    const uint16_t custom[] = {'C','u','s','t','o','m',0xd83d,0xde00},fontdir[] = {'F','O','N','T','D','I','R'};
    test_winfont_u16(tree+0x180u,8u); for (unsigned i = 0; i < 8u; ++i) test_winfont_u16(tree+0x182u+i*2u,custom[i]);
    test_winfont_u16(tree+0x1a0u,7u); for (unsigned i = 0; i < 7u; ++i) test_winfont_u16(tree+0x1a2u+i*2u,fontdir[i]);
    for (unsigned l = 0; l < langs; ++l) {
        uint32_t start = cursor; test_winfont_u16(bytes+cursor,2u); cursor += 2u;
        for (unsigned f = 0; f < 2u; ++f) {
            const uint8_t *font = (const uint8_t *)hb_blob_get_data(fonts[l][f],NULL);
            test_winfont_u16(bytes+cursor,f+1u); memcpy(bytes+cursor+2u,font,109u); cursor += 115u;
            bytes[cursor++] = 0u; const char *name = (const char *)font+test_winfont_read32(font+105u); size_t n = strlen(name)+1u; memcpy(bytes+cursor,name,n); cursor += (uint32_t)n;
        }
        uint32_t rva = separate ? 0x4000u+(start-begin) : root_rva+(start-root);
        test_winfont_u32(tree+0x118u+l*16u,rva); test_winfont_u32(tree+0x11cu+l*16u,cursor-start); cursor = (cursor+3u)&~3u;
    }
    for (unsigned f = 0; f < 2u; ++f) for (unsigned l = 0; l < langs; ++l) {
        unsigned size; const char *font = hb_blob_get_data(fonts[l][f],&size); memcpy(bytes+cursor,font,size);
        uint32_t rva = separate ? 0x4000u+(cursor-begin) : root_rva+(cursor-root),at = 0x138u+(f*2u+l)*16u;
        test_winfont_u32(tree+at,rva); test_winfont_u32(tree+at+4u,size); cursor = (cursor+size+3u)&~3u;
    }
    if (kind == TEST_PE_SHARED) {
        memcpy(tree+0x128u,tree+0x118u,16u);
        for (unsigned f = 0; f < 2u; ++f) memcpy(tree+0x148u+f*32u,tree+0x138u+f*32u,16u);
    }
    /* Custom resource is empty: its data entry remains all zero. */
    uint32_t pe = 0x80u,optional = pe64 ? 240u : 224u,sections = separate ? 2u : 1u,end = (cursor+511u)&~511u;
    bytes[0] = 'M'; bytes[1] = 'Z'; test_winfont_u32(bytes+60u,pe); test_winfont_u32(bytes+pe,0x4550u);
    test_winfont_u16(bytes+pe+4u,pe64 ? 0x8664u : 0x14cu); test_winfont_u16(bytes+pe+6u,sections); test_winfont_u16(bytes+pe+20u,optional); test_winfont_u16(bytes+pe+22u,0x2002u);
    uint8_t *opt = bytes+pe+24u; test_winfont_u16(opt,pe64 ? 0x20bu : 0x10bu); test_winfont_u32(opt+32u,4096u); test_winfont_u32(opt+36u,512u); test_winfont_u32(opt+56u,separate ? 0x10000u : 0x8000u); test_winfont_u32(opt+60u,0x400u);
    uint32_t data = pe64 ? 112u : 96u; test_winfont_u32(opt+data-4u,16u); test_winfont_u32(opt+data+16u,root_rva); test_winfont_u32(opt+data+20u,separate ? 0x200u : cursor-root);
    uint8_t *section = opt+optional; unsigned rsrc_slot = separate && (layout&4u) ? 1u : 0u; uint8_t *rsrc = section+rsrc_slot*40u;
    memcpy(rsrc,".rsrc",5u); test_winfont_u32(rsrc+8u,separate ? shift+0x200u : cursor-0x400u); test_winfont_u32(rsrc+12u,0x2000u); test_winfont_u32(rsrc+16u,separate ? 0x400u : end-0x400u); test_winfont_u32(rsrc+20u,0x400u); test_winfont_u32(rsrc+36u,0x40000040u);
    if (separate) { uint8_t *payload = section+(1u-rsrc_slot)*40u; memcpy(payload,".fonts",6u); test_winfont_u32(payload+8u,cursor-begin); test_winfont_u32(payload+12u,0x4000u); test_winfont_u32(payload+16u,end-begin); test_winfont_u32(payload+20u,begin); test_winfont_u32(payload+36u,0x40000040u); }
    for (unsigned l = 0; l < langs; ++l) for (unsigned f = 0; f < 2u; ++f) hb_blob_destroy(fonts[l][f]);
    return hb_blob_create((const char *)bytes,end,HB_MEMORY_MODE_DUPLICATE,NULL,NULL);
failure:
    for (unsigned l = 0; l < 2u; ++l) for (unsigned f = 0; f < 2u; ++f) if (fonts[l][f]) hb_blob_destroy(fonts[l][f]); return NULL;
}
/*256 language leaves share one font and one single-entry FONTDIR. The excess
 * face profile keeps only one directory leaf so the face bound is reached
 * before the independent total-resource bound. All regions are file-backed. */
static inline hb_blob_t *test_pe_font(bool pe64,bool v3,unsigned layout,unsigned kind) { return test_pe_font_charset(pe64,v3,layout,kind,0u,128u); }
static inline hb_blob_t *test_pe_capacity(unsigned excess) {
    uint8_t bytes[65536] = {0}; unsigned faces = excess == 1u ? 257u : 256u,dirs = excess == 1u ? 1u : 256u;
    hb_blob_t *font_blob = test_fnt_font(true,TEST_FNT_REGULAR); if (!font_blob) return NULL;
    if (!hb_blob_get_length(font_blob)) { hb_blob_destroy(font_blob); return NULL; }
    unsigned font_size; const char *font = hb_blob_get_data(font_blob,&font_size);
    uint8_t *tree = bytes+0x400u; unsigned types = excess == 2u ? 3u : 2u; test_winfont_u16(tree+14u,types);
    test_winfont_u32(tree+16u,7u); test_winfont_u32(tree+20u,UINT32_C(0x80000030)); test_winfont_u32(tree+24u,8u); test_winfont_u32(tree+28u,UINT32_C(0x80000048));
    if (types == 3u) { test_winfont_u32(tree+32u,9u); test_winfont_u32(tree+36u,UINT32_C(0x80000060)); }
    for (unsigned t = 0; t < types; ++t) { unsigned at = 0x30u+t*24u; test_winfont_u16(tree+at+14u,1u); test_winfont_u32(tree+at+16u,1u); }
    unsigned dir_lang = 0x80u,font_lang = dir_lang+16u+dirs*8u,empty_lang = font_lang+16u+faces*8u,entries = empty_lang+24u;
    test_winfont_u32(tree+0x44u,UINT32_C(0x80000000)|dir_lang); test_winfont_u32(tree+0x5cu,UINT32_C(0x80000000)|font_lang);
    if (types == 3u) { test_winfont_u32(tree+0x74u,UINT32_C(0x80000000)|empty_lang); test_winfont_u16(tree+empty_lang+14u,1u); test_winfont_u32(tree+empty_lang+20u,entries+32u); }
    test_winfont_u16(tree+dir_lang+14u,dirs); test_winfont_u16(tree+font_lang+14u,faces);
    for (unsigned i = 0; i < dirs; ++i) { test_winfont_u32(tree+dir_lang+16u+i*8u,i); test_winfont_u32(tree+dir_lang+20u+i*8u,entries); }
    for (unsigned i = 0; i < faces; ++i) { test_winfont_u32(tree+font_lang+16u+i*8u,i); test_winfont_u32(tree+font_lang+20u+i*8u,entries+16u); }
    unsigned cursor = 0x400u+entries+48u,dir_start = cursor; test_winfont_u16(bytes+cursor,1u); cursor += 2u; test_winfont_u16(bytes+cursor,1u); memcpy(bytes+cursor+2u,font,109u); cursor += 115u; bytes[cursor++] = 0u;
    const char *family = font+test_winfont_read32((const uint8_t *)font+105u); size_t name_size = strlen(family)+1u; memcpy(bytes+cursor,family,name_size); cursor += (unsigned)name_size;
    test_winfont_u32(tree+entries,0x2000u+dir_start-0x400u); test_winfont_u32(tree+entries+4u,cursor-dir_start); cursor = (cursor+3u)&~3u;
    test_winfont_u32(tree+entries+16u,0x2000u+cursor-0x400u); test_winfont_u32(tree+entries+20u,font_size); memcpy(bytes+cursor,font,font_size); cursor += font_size;
    bytes[0] = 'M'; bytes[1] = 'Z'; test_winfont_u32(bytes+60u,0x80u); test_winfont_u32(bytes+0x80u,0x4550u); test_winfont_u16(bytes+0x84u,0x14cu); test_winfont_u16(bytes+0x86u,1u); test_winfont_u16(bytes+0x94u,224u);
    uint8_t *opt = bytes+0x98u; test_winfont_u16(opt,0x10bu); test_winfont_u32(opt+60u,0x400u); test_winfont_u32(opt+92u,16u); test_winfont_u32(opt+112u,0x2000u); test_winfont_u32(opt+116u,cursor-0x400u);
    uint8_t *section = opt+224u; test_winfont_u32(section+8u,cursor-0x400u); test_winfont_u32(section+12u,0x2000u); test_winfont_u32(section+16u,cursor-0x400u); test_winfont_u32(section+20u,0x400u);
    hb_blob_destroy(font_blob); return hb_blob_create((const char *)bytes,cursor,HB_MEMORY_MODE_DUPLICATE,NULL,NULL);
}
#endif
