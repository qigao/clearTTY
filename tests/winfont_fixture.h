#ifndef CLEARTTY_WINFONT_FIXTURE_H
#define CLEARTTY_WINFONT_FIXTURE_H
#include <hb.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
enum { TEST_FNT_REGULAR,TEST_FNT_BOLD,TEST_FNT_LEADING,TEST_FNT_HEIGHT20,
    TEST_FNT_DEFAULT_CHARSET,TEST_FNT_SYMBOL,TEST_FNT_OEM,TEST_FNT_UNKNOWN_CHARSET,
    TEST_FNT_BAD_VERSION,TEST_FNT_BAD_FILE_SIZE,TEST_FNT_TRUNCATED,TEST_FNT_BAD_OFFSET,
    TEST_FNT_BAD_LENGTH,TEST_FNT_BAD_FACE_NUL,TEST_FNT_BAD_NOMINAL,TEST_FNT_ZERO_RESOLUTION,
    TEST_FNT_BAD_WEIGHT,TEST_FNT_BAD_DEFAULT,TEST_FNT_BAD_BREAK,TEST_FNT_BAD_FIXED,
    TEST_FNT_BAD_FLAGS,TEST_FNT_BITS_POINTER,TEST_FNT_BAD_SENTINEL,TEST_FNT_RESERVED,
    TEST_FNT_UNASSIGNED_CORRUPT,TEST_FNT_MISSING_SPACE,TEST_FNT_HOLE_DEFAULT,TEST_FNT_HOLE_BREAK,TEST_FNT_PROBE_CORRUPT };
enum { TEST_FON_REGULAR,TEST_FON_SAME_WEIGHT_SIZES,TEST_FON_NO_FONTDIR,TEST_FON_BAD_SHIFT,
    TEST_FON_BAD_NE_OFFSET,TEST_FON_BAD_TABLE_END,TEST_FON_BAD_COUNT,TEST_FON_OVERLAP,
    TEST_FON_SHORT_RESOURCE,TEST_FON_UNSELECTED_CORRUPT,TEST_FON_DUPLICATE_ID,
    TEST_FON_BAD_DIR_COUNT,TEST_FON_BAD_ORDINAL,TEST_FON_BAD_DIR_HEADER,TEST_FON_BAD_DIR_NAME,
    TEST_FON_TRUNCATED,TEST_FON_PE,TEST_FON_NO_TERMINATOR,TEST_FON_REVERSED_SIZES,
    TEST_FON_DUPLICATE_SIZE,TEST_FON_OTHER_FAMILY,TEST_FON_OTHER_STYLE,TEST_FON_WEIGHTED_SIZES,
    TEST_FON_HOLE_DEFAULT,TEST_FON_HOLE_BREAK,TEST_FON_UNKNOWN_CHARSET,TEST_FON_PROBE_CORRUPT };
static void test_winfont_u16(uint8_t *p, uint32_t value) { p[0] = (uint8_t)value; p[1] = (uint8_t)(value>>8u); }
static void test_winfont_u32(uint8_t *p, uint32_t value) { test_winfont_u16(p,value); test_winfont_u16(p+2u,value>>16u); }
static uint32_t test_winfont_read32(const uint8_t *p) { return (uint32_t)p[0]|((uint32_t)p[1]<<8u)|((uint32_t)p[2]<<16u)|((uint32_t)p[3]<<24u); }
static uint32_t test_winfont_offset(const uint8_t *p, bool v3) { return v3 ? test_winfont_read32(p+2u) : (uint32_t)p[2]|((uint32_t)p[3]<<8u); }

/* Authored CP1252 bitmaps. A is inset one pixel horizontally and three rows
 * vertically, matching physical BDF/PCF A pixels; Euro uses two byte columns in
 * proportional v3. Byte81 intentionally has ink but no Unicode assignment. */
static hb_blob_t *test_fnt_font_charset(bool v3,unsigned kind,unsigned charset,unsigned probe) {
    uint8_t bytes[8192] = {0};
    uint32_t header = v3 ? 148u : 118u,stride = v3 ? 6u : 4u,count = 224u;
    uint32_t height = kind == TEST_FNT_LEADING ? 18u : kind == TEST_FNT_HEIGHT20 ? 20u : 16u;
    uint32_t ascent = kind == TEST_FNT_LEADING ? 14u : kind == TEST_FNT_HEIGHT20 ? 15u : 12u;
    uint32_t bits = (header+(count+1u)*stride+1u)&~1u,cursor = bits,total_pitch = 0u;
    test_winfont_u16(bytes,v3 ? 0x300u : 0x200u);
    memcpy(bytes+6u,"ClearTTY authored test font",26u);
    test_winfont_u16(bytes+68u,kind == TEST_FNT_HEIGHT20 ? 20u : 16u);
    test_winfont_u16(bytes+70u,72u); test_winfont_u16(bytes+72u,72u); test_winfont_u16(bytes+74u,ascent);
    test_winfont_u16(bytes+76u,kind == TEST_FNT_LEADING ? 2u : 0u); test_winfont_u16(bytes+78u,kind == TEST_FNT_LEADING ? 2u : 0u);
    test_winfont_u16(bytes+83u,kind == TEST_FNT_BOLD ? 700u : 400u);
    bytes[85] = (uint8_t)charset;
    test_winfont_u16(bytes+86u,v3 ? 0u : 8u); test_winfont_u16(bytes+88u,height);
    bytes[90] = v3 ? 1u : 0u; test_winfont_u16(bytes+91u,8u); test_winfont_u16(bytes+93u,v3 ? 9u : 8u);
    bytes[95] = 32u; bytes[96] = 255u; bytes[97] = 63u-32u; bytes[98] = 0u;
    test_winfont_u32(bytes+113u,bits); if (v3) test_winfont_u32(bytes+118u,2u);
    for (uint32_t i = 0u; i < count; ++i) {
        uint32_t code = i+32u,width = v3 && code == probe ? 9u : 8u,pitch = (width+7u)/8u;
        uint8_t *entry = bytes+header+i*stride; test_winfont_u16(entry,width);
        if (v3) test_winfont_u32(entry+2u,cursor); else test_winfont_u16(entry+2u,cursor);
        uint8_t rows[40] = {0};
        if (code == 65u) { const uint8_t a[] = {0x38,0x44,0x44,0x7c,0x44}; memcpy(rows+3u*pitch,a,sizeof(a)); }
        if (code == 77u) { const uint8_t m[] = {0x44,0x6c,0x54,0x44,0x44}; memcpy(rows+3u*pitch,m,sizeof(m)); }
        if (code == probe) for (uint32_t y = 3u; y < 8u; ++y) {
            rows[y*pitch] = y == 3u || y == 7u ? 0x7eu : y == 5u ? 0x7cu : 0x40u;
            if (pitch == 2u) rows[y*pitch+1u] = y == 3u || y == 7u ? 0x80u : 0u;
        }
        if (code == 140u) for (uint32_t y = 3u; y < 8u; ++y) rows[y] = y == 3u || y == 7u ? 0xfeu : 0x92u;
        if (code == 233u) { rows[1] = 0x10u; rows[2] = 0x20u; rows[4] = 0x38u; rows[5] = 0x44u; rows[6] = 0x7cu; rows[7] = 0x40u; rows[8] = 0x3cu; }
        if (code == 129u || code == 63u) rows[3] = 0xa5u;
        for (uint32_t column = 0u; column < pitch; ++column) for (uint32_t y = 0u; y < height; ++y)
            bytes[cursor+column*height+y] = rows[y*pitch+column];
        cursor += pitch*height; total_pitch += pitch;
    }
    uint8_t *sentinel = bytes+header+count*stride;
    test_winfont_u16(sentinel,v3 ? 8u : 0u);
    if (v3) test_winfont_u32(sentinel+2u,cursor); else test_winfont_u16(sentinel+2u,cursor);
    if (v3) { cursor += height; ++total_pitch; }
    const char family[] = "ClearTTY authored FNT";
    test_winfont_u32(bytes+105u,cursor); memcpy(bytes+cursor,family,sizeof(family)); cursor += sizeof(family);
    test_winfont_u16(bytes+99u,(total_pitch+1u)&~1u); test_winfont_u32(bytes+2u,cursor);
    uint8_t *a = bytes+header+(65u-32u)*stride;
    if (kind >= TEST_FNT_DEFAULT_CHARSET && kind <= TEST_FNT_UNKNOWN_CHARSET) {
        const uint8_t charsets[] = {1u,2u,255u,3u}; bytes[85] = charsets[kind-TEST_FNT_DEFAULT_CHARSET];
    }
    if (kind == TEST_FNT_BAD_VERSION) test_winfont_u16(bytes,0x100u);
    if (kind == TEST_FNT_BAD_FILE_SIZE) test_winfont_u32(bytes+2u,cursor+1u);
    if (kind == TEST_FNT_BAD_OFFSET || kind == TEST_FNT_UNASSIGNED_CORRUPT) {
        uint8_t *entry = kind == TEST_FNT_BAD_OFFSET ? a : bytes+header+(129u-32u)*stride;
        if (v3) test_winfont_u32(entry+2u,0xfffffff0u); else test_winfont_u16(entry+2u,65530u);
    }
    if (kind == TEST_FNT_BAD_LENGTH) test_winfont_u16(a,4096u);
    if (kind == TEST_FNT_BAD_FACE_NUL) bytes[cursor-1u] = 'X';
    if (kind == TEST_FNT_BAD_NOMINAL) test_winfont_u16(bytes+68u,32u);
    if (kind == TEST_FNT_ZERO_RESOLUTION) test_winfont_u16(bytes+70u,0u);
    if (kind == TEST_FNT_BAD_WEIGHT) test_winfont_u16(bytes+83u,0u);
    if (kind == TEST_FNT_BAD_DEFAULT) bytes[97] = 255u;
    if (kind == TEST_FNT_BAD_BREAK) bytes[98] = 255u;
    if (kind == TEST_FNT_BAD_FIXED) test_winfont_u16(a,v3 ? 10u : 9u);
    if (kind == TEST_FNT_BAD_FLAGS) { if (v3) test_winfont_u32(bytes+118u,4u); else test_winfont_u16(bytes+66u,1u); }
    if (kind == TEST_FNT_BITS_POINTER) test_winfont_u32(bytes+109u,2u);
    if (kind == TEST_FNT_BAD_SENTINEL) {
        test_winfont_u16(sentinel,8u); uint32_t offset = test_winfont_offset(a,v3);
        if (v3) test_winfont_u32(sentinel+2u,offset); else test_winfont_u16(sentinel+2u,offset);
    }
    if (kind == TEST_FNT_RESERVED) { if (v3) test_winfont_u32(bytes+128u,1u); else bytes[117] = 1u; }
    if (kind == TEST_FNT_MISSING_SPACE) bytes[95] = 33u;
    if (kind == TEST_FNT_HOLE_DEFAULT) bytes[97] = (uint8_t)(probe-32u);
    if (kind == TEST_FNT_HOLE_BREAK) bytes[98] = (uint8_t)(probe-32u);
    if (kind == TEST_FNT_PROBE_CORRUPT) { uint8_t *entry = bytes+header+(probe-32u)*stride; if (v3) test_winfont_u32(entry+2u,UINT32_MAX); else test_winfont_u16(entry+2u,65535u); }
    return hb_blob_create((const char *)bytes,kind == TEST_FNT_TRUNCATED ? cursor-1u : cursor,HB_MEMORY_MODE_DUPLICATE,NULL,NULL);
}
static inline hb_blob_t *test_fnt_font(bool v3,unsigned kind) { return test_fnt_font_charset(v3,kind,0u,128u); }

/* Two numeric RT_FONT resources, one named FONTDIR resource,16-byte alignment.
 * Font resource order is the public collection index; no executable is loaded. */
static hb_blob_t *test_fon_font_charset(bool v3,unsigned kind,unsigned charset,unsigned probe) {
    uint8_t bytes[32768] = {0}; uint32_t start[2],sizes[2],cursor = 0x200u;
    bool sized = kind == TEST_FON_SAME_WEIGHT_SIZES || kind == TEST_FON_REVERSED_SIZES ||
        kind == TEST_FON_OTHER_FAMILY || kind == TEST_FON_OTHER_STYLE || kind == TEST_FON_WEIGHTED_SIZES;
    unsigned second = kind == TEST_FON_HOLE_DEFAULT ? TEST_FNT_HOLE_DEFAULT : kind == TEST_FON_HOLE_BREAK ? TEST_FNT_HOLE_BREAK : kind == TEST_FON_UNKNOWN_CHARSET ? TEST_FNT_UNKNOWN_CHARSET : kind == TEST_FON_PROBE_CORRUPT ? TEST_FNT_PROBE_CORRUPT : sized ? TEST_FNT_HEIGHT20 : kind == TEST_FON_DUPLICATE_SIZE ? TEST_FNT_REGULAR : TEST_FNT_BOLD;
    hb_blob_t *fonts[2] = {test_fnt_font_charset(v3,TEST_FNT_REGULAR,charset,probe),test_fnt_font_charset(!v3,second,charset,probe)};
    if (hb_blob_get_length(fonts[0]) == 0u || hb_blob_get_length(fonts[1]) == 0u) goto failure;
    if (kind >= TEST_FON_HOLE_DEFAULT) { uint8_t *font = (uint8_t *)hb_blob_get_data_writable(fonts[1],NULL); if (!font) goto failure; test_winfont_u16(font+83u,700u); }
    if (kind == TEST_FON_OTHER_FAMILY || kind == TEST_FON_OTHER_STYLE || kind == TEST_FON_WEIGHTED_SIZES) {
        uint8_t *font = (uint8_t *)hb_blob_get_data_writable(fonts[1],NULL); if (font == NULL) goto failure;
        if (kind == TEST_FON_OTHER_FAMILY) font[test_winfont_read32(font+105u)] = 'X';
        if (kind == TEST_FON_OTHER_STYLE) font[80] = 1u;
        if (kind == TEST_FON_WEIGHTED_SIZES) test_winfont_u16(font+83u,700u);
    }
    bytes[0] = 'M'; bytes[1] = 'Z'; test_winfont_u32(bytes+60u,0x80u); bytes[0x80] = 'N'; bytes[0x81] = 'E';
    test_winfont_u16(bytes+0xa4u,0x40u); test_winfont_u16(bytes+0xa6u,0x80u);
    test_winfont_u16(bytes+0xc0u,4u);
    test_winfont_u16(bytes+0xc2u,0x8007u); test_winfont_u16(bytes+0xc4u,1u);
    test_winfont_u16(bytes+0xcau,0x20u); test_winfont_u16(bytes+0xccu,16u); test_winfont_u16(bytes+0xceu,0x30u); test_winfont_u16(bytes+0xd0u,56u);
    test_winfont_u16(bytes+0xd6u,0x8008u); test_winfont_u16(bytes+0xd8u,2u);
    bytes[0xf8] = 7u; memcpy(bytes+0xf9u,"FONTDIR",7u);
    test_winfont_u16(bytes+cursor,2u); cursor += 2u;
    for (unsigned i = 0u; i < 2u; ++i) {
        const uint8_t *font = (const uint8_t *)hb_blob_get_data(fonts[i],NULL);
        test_winfont_u16(bytes+cursor,i+1u); memcpy(bytes+cursor+2u,font,109u); cursor += 115u;
        bytes[cursor++] = 0u; const char *name = (const char *)font+test_winfont_read32(font+105u);
        size_t n = strlen(name)+1u; memcpy(bytes+cursor,name,n); cursor += (uint32_t)n;
    }
    uint32_t dir_size = (cursor-0x200u+15u)&~15u;
    test_winfont_u16(bytes+0xccu,dir_size/16u); cursor = 0x200u+dir_size;
    for (unsigned i = 0u; i < 2u; ++i) {
        start[i] = cursor; const char *font = hb_blob_get_data(fonts[i],&sizes[i]); memcpy(bytes+cursor,font,sizes[i]);
        uint32_t length = (sizes[i]+15u)&~15u; uint8_t *entry = bytes+0xdeu+i*12u;
        test_winfont_u16(entry,cursor/16u); test_winfont_u16(entry+2u,length/16u); test_winfont_u16(entry+4u,0x30u); test_winfont_u16(entry+6u,0x8001u+i);
        cursor += length;
    }
    if (kind == TEST_FON_NO_FONTDIR) test_winfont_u16(bytes+0xc2u,0x8010u);
    if (kind == TEST_FON_BAD_SHIFT) test_winfont_u16(bytes+0xc0u,17u);
    if (kind == TEST_FON_BAD_NE_OFFSET) test_winfont_u32(bytes+60u,cursor);
    if (kind == TEST_FON_BAD_TABLE_END) test_winfont_u16(bytes+0xa6u,0x40u);
    if (kind == TEST_FON_BAD_COUNT) test_winfont_u16(bytes+0xd8u,65535u);
    if (kind == TEST_FON_OVERLAP) test_winfont_u16(bytes+0xeau,start[0]/16u);
    if (kind == TEST_FON_SHORT_RESOURCE) test_winfont_u16(bytes+0xecu,(sizes[1]+15u)/16u-1u);
    if (kind == TEST_FON_UNSELECTED_CORRUPT) bytes[start[1]+sizes[1]-1u] = 'X';
    if (kind == TEST_FON_DUPLICATE_ID) test_winfont_u16(bytes+0xf0u,0x8001u);
    if (kind == TEST_FON_BAD_DIR_COUNT) test_winfont_u16(bytes+0x200u,1u);
    if (kind == TEST_FON_BAD_ORDINAL) test_winfont_u16(bytes+0x202u,3u);
    if (kind == TEST_FON_BAD_DIR_HEADER) test_winfont_u16(bytes+0x204u+83u,800u);
    if (kind == TEST_FON_BAD_DIR_NAME) bytes[0x202u+115u+1u] = 'X';
    if (kind == TEST_FON_PE) bytes[0x80] = 'P';
    if (kind == TEST_FON_NO_TERMINATOR) { test_winfont_u16(bytes+0xf6u,0x8010u); test_winfont_u16(bytes+0xf8u,65535u); }
    if (kind == TEST_FON_REVERSED_SIZES) {
        uint8_t entry[12]; memcpy(entry,bytes+0xdeu,sizeof(entry));
        memcpy(bytes+0xdeu,bytes+0xeau,sizeof(entry)); memcpy(bytes+0xeau,entry,sizeof(entry));
    }
    hb_blob_destroy(fonts[0]); hb_blob_destroy(fonts[1]);
    return hb_blob_create((const char *)bytes,kind == TEST_FON_TRUNCATED ? cursor-1u : cursor,HB_MEMORY_MODE_DUPLICATE,NULL,NULL);
failure:
    hb_blob_destroy(fonts[0]); hb_blob_destroy(fonts[1]); return NULL;
}
static inline hb_blob_t *test_fon_font(bool v3,unsigned kind) { return test_fon_font_charset(v3,kind,0u,128u); }
#endif
