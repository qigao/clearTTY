#ifndef CLEARTTY_PCF_FONT_FIXTURE_H
#define CLEARTTY_PCF_FONT_FIXTURE_H
#include <hb.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
enum { TEST_PCF_REGULAR,TEST_PCF_BOLD,TEST_PCF_BAD_DIRECTORY,TEST_PCF_OVERLAP,
    TEST_PCF_BAD_FORMAT,TEST_PCF_BAD_BITMAP_OFFSET,TEST_PCF_SHORT_BITMAP,TEST_PCF_BAD_METRIC,
    TEST_PCF_BAD_COUNT,TEST_PCF_BAD_DEFAULT,TEST_PCF_BAD_ENCODING,TEST_PCF_BAD_PROPERTY_STRING,
    TEST_PCF_DUPLICATE_PROPERTY,TEST_PCF_UNKNOWN_WEIGHT,TEST_PCF_UNKNOWN_CHARSET,
    TEST_PCF_BAD_NAMES,TEST_PCF_BAD_INK,TEST_PCF_BAD_SWIDTH,TEST_PCF_SURROGATE,
    TEST_PCF_MISSING_M,TEST_PCF_BAD_ACCEL,TEST_PCF_BAD_NAMES_STRING,TEST_PCF_UNKNOWN_BODY_FORMAT,
    TEST_PCF_BAD_BITMAP_SIZE,TEST_PCF_TRUNCATED,TEST_PCF_UNENCODED_CORRUPT,TEST_PCF_CROSS_ROW,TEST_PCF_CHARSET_ALIAS };
static void test_pcf_u16(uint8_t *p, unsigned value, bool big) {
    p[big ? 0 : 1] = (uint8_t)(value>>8u); p[big ? 1 : 0] = (uint8_t)value;
}
static void test_pcf_u32(uint8_t *p, uint32_t value, bool big) {
    test_pcf_u16(p,big ? value>>16u : value,big); test_pcf_u16(p+2u,big ? value : value>>16u,big);
}
static uint8_t test_pcf_reverse(uint8_t value) {
    uint8_t result = 0u; for (unsigned i = 0u; i < 8u; ++i) result = (uint8_t)(((unsigned)result<<1u)|((value>>i)&1u)); return result;
}
static void test_pcf_metric(uint8_t *p, const int *m, bool big, bool compressed) {
    for (unsigned i = 0u; i < 5u; ++i) {
        if (compressed) p[i] = (uint8_t)(m[i]+128);
        else test_pcf_u16(p+i*2u,(unsigned)m[i],big);
    }
}
/* Independent authored bit patterns. No generated/host font input. Raw A and
 * CJK bounds match the BDF fixture; B/C alias A and glyph5 is deliberately unencoded. */
static hb_blob_t *test_pcf_font_charset(unsigned bitmap_format,bool compressed,bool full,unsigned kind,const char *registry,const char *encoding,unsigned wide,unsigned accent) {
    uint8_t bytes[160u*1024u] = {0}; uint32_t positions[9] = {0},directories[9] = {0};
    int metrics[6][5] = {{0,0,8,0,0},{1,6,8,9,-4},{0,5,8,9,-4},{1,10,16,6,-4},{-1,1,0,12,-10},{0,3,8,3,0}};
    if (kind == TEST_PCF_CROSS_ROW) { metrics[1][4] = metrics[2][4] = -5; metrics[4][4] = -8; metrics[5][4] = 1; }
    const uint8_t rows[6][10] = {{0},{0x70,0x88,0x88,0xf8,0x88},{0x88,0xd8,0xa8,0x88,0x88},{0xff,0x80,0xff,0x80},{0x40,0x80},{0xe0,0xa0,0xe0}};
    unsigned count = full ? 9u : 5u,order = bitmap_format&4u;
    bool big = order != 0u; uint32_t cursor = 8u+count*16u,table = 0u;
    memcpy(bytes,"\1fcp",4u); test_pcf_u32(bytes+4u,count,false);
    for (unsigned slot = 0u; slot < 9u; ++slot) {
        if (!full && (slot == 4u || slot == 6u || slot == 7u || slot == 8u)) continue;
        cursor = (cursor+3u)&~3u; uint32_t start = cursor,format = order;
        if (slot == 2u || slot == 4u) format |= compressed ? 256u : 0u;
        if (slot == 1u || slot == 8u) format |= full ? 256u : 0u;
        if (slot == 3u) format = bitmap_format;
        positions[slot] = start; directories[slot] = 8u+table*16u;
        uint8_t *p = bytes+start; test_pcf_u32(p,format,false); cursor += 4u;
        if (slot == 0u) {
            const char *names[] = {"FONT_ASCENT","FONT_DESCENT","PIXEL_SIZE","POINT_SIZE","RESOLUTION_X","RESOLUTION_Y",
                "FAMILY_NAME","WEIGHT_NAME","CHARSET_REGISTRY","CHARSET_ENCODING"};
            const char *values[] = {NULL,NULL,NULL,NULL,NULL,NULL,"ClearTTY authored PCF",
                kind == TEST_PCF_BOLD ? "Bold" : kind == TEST_PCF_UNKNOWN_WEIGHT ? "Unknown" : "Medium",
                kind == TEST_PCF_UNKNOWN_CHARSET ? "Unknown" : registry,encoding};
            const unsigned numbers[] = {12,4,16,160,72,72};
            test_pcf_u32(p+4u,10u,big); uint32_t string_pos = 8u+90u+2u+4u,used = 0u;
            for (unsigned i = 0u; i < 10u; ++i) {
                uint8_t *property = p+8u+i*9u; test_pcf_u32(property,used,big);
                size_t n = strlen(names[i])+1u; memcpy(p+string_pos+used,names[i],n); used += (uint32_t)n;
                property[4] = i >= 6u ? 1u : 0u;
                if (i < 6u) test_pcf_u32(property+5u,numbers[i],big);
                else { test_pcf_u32(property+5u,used,big); n = strlen(values[i])+1u; memcpy(p+string_pos+used,values[i],n); used += (uint32_t)n; }
            }
            test_pcf_u32(p+string_pos-4u,used,big); cursor = start+string_pos+used;
        } else if (slot == 1u || slot == 8u) {
            const int low[] = {-1,0,0,0,kind == TEST_PCF_CROSS_ROW ? -8 : -10},high[] = {1,10,16,12,kind == TEST_PCF_CROSS_ROW ? 1 : 0};
            test_pcf_u32(p+12u,12u,big); test_pcf_u32(p+16u,4u,big); test_pcf_u32(p+20u,1u,big);
            test_pcf_metric(p+24u,low,big,false); test_pcf_metric(p+36u,high,big,false);
            if (full) { test_pcf_metric(p+48u,low,big,false); test_pcf_metric(p+60u,high,big,false); }
            cursor = start+(full ? 72u : 48u);
        } else if (slot == 2u || slot == 4u) {
            if (compressed) test_pcf_u16(p+4u,6u,big); else test_pcf_u32(p+4u,6u,big);
            unsigned header = compressed ? 6u : 8u,stride = compressed ? 5u : 12u;
            for (unsigned i = 0u; i < 6u; ++i) test_pcf_metric(p+header+i*stride,metrics[i],big,compressed);
            cursor = start+header+6u*stride;
        } else if (slot == 3u) {
            unsigned pad = 1u<<(bitmap_format&3u),unit = 1u<<((bitmap_format>>4u)&3u); bool bit_big = (bitmap_format&8u) != 0u;
            uint32_t totals[4] = {0},used = 0u; test_pcf_u32(p+4u,6u,big);
            for (unsigned i = 0u; i < 6u; ++i) {
                unsigned width = (unsigned)(metrics[i][1]-metrics[i][0]),height = (unsigned)(metrics[i][3]+metrics[i][4]);
                unsigned row_bytes = (width+7u)/8u,pitch = (row_bytes+pad-1u)/pad*pad;
                test_pcf_u32(p+8u+i*4u,used,big);
                for (unsigned y = 0u; y < height; ++y) memcpy(p+48u+used+y*pitch,rows[i]+y*row_bytes,row_bytes);
                unsigned length = pitch*height; uint8_t *glyph = p+48u+used;
                if (!bit_big) for (unsigned byte = 0u; byte < length; ++byte) glyph[byte] = test_pcf_reverse(glyph[byte]);
                if (big != bit_big && length%unit == 0u) for (unsigned byte = 0u; byte < length; byte += unit)
                    for (unsigned j = 0u; j < unit/2u; ++j) { uint8_t swap = glyph[byte+j]; glyph[byte+j] = glyph[byte+unit-1u-j]; glyph[byte+unit-1u-j] = swap; }
                used += length;
                for (unsigned j = 0u; j < 4u; ++j) { unsigned align = 1u<<j; totals[j] += (row_bytes+align-1u)/align*align*height; }
            }
            for (unsigned i = 0u; i < 4u; ++i) test_pcf_u32(p+32u+i*4u,totals[i],big);
            cursor = start+48u+used;
        } else if (slot == 5u) {
            if (kind == TEST_PCF_SURROGATE) wide = 0xd800u;
            unsigned last_row = wide/256u > accent/256u ? wide/256u : accent/256u,last_col = wide%256u > accent%256u ? wide%256u : accent%256u;
            if (last_col < 77u) last_col = 77u;
            test_pcf_u16(p+4u,0u,big); test_pcf_u16(p+6u,last_col,big); test_pcf_u16(p+8u,0u,big);
            test_pcf_u16(p+10u,last_row,big); test_pcf_u16(p+12u,65u,big);
            for (unsigned i = 0u; i < (last_row+1u)*(last_col+1u); ++i) test_pcf_u16(p+14u+i*2u,65535u,big);
            const unsigned codes[] = {32u,65u,77u,wide,accent};
            for (unsigned i = 0u; i < 5u; ++i) {
                if (i == 2u && kind == TEST_PCF_MISSING_M) continue;
                unsigned index = (codes[i]/256u)*(last_col+1u)+codes[i]%256u; test_pcf_u16(p+14u+index*2u,kind == TEST_PCF_CHARSET_ALIAS && i == 4u ? 3u : i,big);
            }
            test_pcf_u16(p+14u+66u*2u,1u,big); test_pcf_u16(p+14u+67u*2u,1u,big);
            cursor = start+14u+(last_row+1u)*(last_col+1u)*2u;
        } else if (slot == 6u) {
            const unsigned widths[] = {500u,500u,500u,1000u,0u,500u}; test_pcf_u32(p+4u,6u,big);
            for (unsigned i = 0u; i < 6u; ++i) test_pcf_u32(p+8u+i*4u,widths[i],big); cursor = start+32u;
        } else {
            const char *names[] = {"space","A","M","wide","acute","unencoded"}; uint32_t used = 0u;
            test_pcf_u32(p+4u,6u,big);
            for (unsigned i = 0u; i < 6u; ++i) { test_pcf_u32(p+8u+i*4u,used,big); size_t n = strlen(names[i])+1u;
                memcpy(p+36u+used,names[i],n); used += (uint32_t)n; }
            test_pcf_u32(p+32u,used,big); cursor = start+36u+used;
        }
        uint8_t *directory = bytes+directories[slot]; test_pcf_u32(directory,1u<<slot,false);
        test_pcf_u32(directory+4u,format,false); test_pcf_u32(directory+8u,cursor-start,false); test_pcf_u32(directory+12u,start,false); ++table;
    }
    if (kind == TEST_PCF_BAD_DIRECTORY) test_pcf_u32(bytes+directories[3]+12u,cursor+4u,false);
    if (kind == TEST_PCF_OVERLAP) test_pcf_u32(bytes+directories[3]+8u,(full ? positions[4] : positions[5])-positions[3]+4u,false);
    if (kind == TEST_PCF_BAD_FORMAT) test_pcf_u32(bytes+directories[3]+4u,bitmap_format^8u,false);
    if (kind == TEST_PCF_BAD_BITMAP_OFFSET || kind == TEST_PCF_UNENCODED_CORRUPT)
        test_pcf_u32(bytes+positions[3]+8u+(kind == TEST_PCF_UNENCODED_CORRUPT ? 5u : 1u)*4u,0xfffffff0u,big);
    if (kind == TEST_PCF_SHORT_BITMAP) {
        uint8_t *size = bytes+positions[3]+32u+(bitmap_format&3u)*4u; unsigned value = big ? (unsigned)size[3] : (unsigned)size[0]; test_pcf_u32(size,value-1u,big);
    }
    if (kind == TEST_PCF_BAD_METRIC) {
        uint8_t *a = bytes+positions[2]+(compressed ? 11u : 20u);
        if (compressed) a[1] = 128u; else test_pcf_u16(a+2u,0u,big);
    }
    if (kind == TEST_PCF_BAD_COUNT) { if (compressed) test_pcf_u16(bytes+positions[2]+4u,7u,big); else test_pcf_u32(bytes+positions[2]+4u,7u,big); }
    if (kind == TEST_PCF_BAD_DEFAULT) test_pcf_u16(bytes+positions[5]+12u,64u,big);
    if (kind == TEST_PCF_BAD_ENCODING) test_pcf_u16(bytes+positions[5]+14u+65u*2u,7u,big);
    if (kind == TEST_PCF_BAD_PROPERTY_STRING) test_pcf_u32(bytes+positions[0]+8u,0xffffffffu,big);
    if (kind == TEST_PCF_DUPLICATE_PROPERTY) test_pcf_u32(bytes+positions[0]+17u,0u,big);
    if (kind == TEST_PCF_BAD_NAMES && full) test_pcf_u32(bytes+positions[7]+4u,7u,big);
    if (kind == TEST_PCF_BAD_INK && full) { uint8_t *a = bytes+positions[4]+(compressed ? 11u : 20u);
        if (compressed) a[1] = 228u; else test_pcf_u16(a+2u,100u,big); }
    if (kind == TEST_PCF_BAD_SWIDTH && full) test_pcf_u32(bytes+positions[6]+8u,0xffffffffu,big);
    if (kind == TEST_PCF_BAD_ACCEL) test_pcf_u32(bytes+positions[1]+12u,11u,big);
    if (kind == TEST_PCF_BAD_NAMES_STRING && full)
        bytes[positions[7]+36u+sizeof("space\0A\0M\0wide\0acute\0unencoded")-1u] = 'X';
    if (kind == TEST_PCF_UNKNOWN_BODY_FORMAT) {
        test_pcf_u32(bytes+positions[3],bitmap_format|512u,false); test_pcf_u32(bytes+directories[3]+4u,bitmap_format|512u,false);
    }
    if (kind == TEST_PCF_BAD_BITMAP_SIZE) {
        uint8_t *size = bytes+positions[3]+44u; unsigned value = big ? size[3] : size[0]; test_pcf_u32(size,value+1u,big);
    }
    return hb_blob_create((const char *)bytes,kind == TEST_PCF_TRUNCATED ? cursor-1u : cursor,HB_MEMORY_MODE_DUPLICATE,NULL,NULL);
}
static inline hb_blob_t *test_pcf_font(unsigned bitmap_format,bool compressed,bool full,unsigned kind) { return test_pcf_font_charset(bitmap_format,compressed,full,kind,"ISO10646","1",0x4e00u,0x301u); }
#endif
