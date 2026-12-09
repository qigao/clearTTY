#ifndef CLEARTTY_FONT_COMPRESSION_FIXTURE_H
#define CLEARTTY_FONT_COMPRESSION_FIXTURE_H
#include <core/tstr.h>
#include <zlib.h>
#include <bzlib.h>
#include <limits.h>
#include <stdbool.h>
#include <string.h>

/* Test-only encoder, no disk or host font. Header metadata is deliberately
 * unrelated to a path; production must neither use nor retain these fields. */
static inline tstr test_font_gzip(vstr source,unsigned metadata) {
    z_stream z = {0};
    if (deflateInit2(&z,metadata == 2u ? 0 : 9,Z_DEFLATED,15+16,8,Z_DEFAULT_STRATEGY) != Z_OK) return NULL;
    Bytef extra[] = {0,255,1,0,2},name[] = "ignored-font.bin",comment[] = "authored transport fixture";
    gz_header header = {0}; header.extra = extra; header.extra_len = sizeof(extra); header.name = name; header.comment = comment; header.hcrc = 1;
    if (metadata == 1u && deflateSetHeader(&z,&header) != Z_OK) { (void)deflateEnd(&z); return NULL; }
    tstr result = tstr_new_len(NULL,deflateBound(&z,(uLong)source.len)); if (!result) { (void)deflateEnd(&z); return NULL; }
    z.next_in = (Bytef *)source.data; z.avail_in = (uInt)source.len; z.next_out = (Bytef *)result; z.avail_out = (uInt)tstr_len(result);
    int code = deflate(&z,Z_FINISH); size_t bytes = z.total_out; int ended = deflateEnd(&z);
    if (code != Z_STREAM_END || ended != Z_OK || !tstr_set_len_checked(result,bytes)) { tstr_free(result); return NULL; } return result;
}
/* Partition the authored byte stream independently of any font syntax; optional
 * empty members exercise boundaries without contributing payload bytes. */
static inline tstr test_font_gzip_parts(vstr source,unsigned pieces,bool empty,unsigned metadata) {
    if (!pieces) return NULL;
    tstr result = tstr_new(); if (!result) return NULL; size_t offset = 0u;
    for (unsigned i = 0; i <= pieces; ++i) {
        if (empty) {
            tstr member = test_font_gzip(vstr_from_cstr(""),(metadata+i)%3u); if (!member) { tstr_free(result); return NULL; }
            tstr next = tstr_cat_v(result,tstr_to_v(member)); tstr_free(member); if (!next) { tstr_free(result); return NULL; } result = next;
        }
        if (i == pieces) break;
        size_t bytes = source.len/pieces+(i < source.len%pieces ? 1u : 0u); const char *start = source.data; if (offset) start += offset;
        tstr member = test_font_gzip(vstr_from_buf(start,bytes),(metadata+i)%3u); if (!member) { tstr_free(result); return NULL; }
        tstr next = tstr_cat_v(result,tstr_to_v(member)); tstr_free(member); if (!next) { tstr_free(result); return NULL; } result = next; offset += bytes;
    }
    return result;
}
static inline tstr test_font_bzip2(vstr source,unsigned block) {
    size_t overhead = source.len/100u+601u; if (overhead > UINT_MAX || source.len > UINT_MAX-overhead) return NULL;
    unsigned capacity = (unsigned)(source.len+overhead); tstr result = tstr_new_len(NULL,capacity); if (!result) return NULL;
    int code = BZ2_bzBuffToBuffCompress(result,&capacity,(char *)source.data,(unsigned)source.len,(int)block,0,30);
    if (code != BZ_OK || !tstr_set_len_checked(result,capacity)) { tstr_free(result); return NULL; } return result;
}
static inline tstr test_font_bzip2_parts(vstr source,unsigned pieces,bool empty,unsigned block) {
    if (!pieces) return NULL;
    tstr result = tstr_new(); if (!result) return NULL; size_t offset = 0u;
    for (unsigned i = 0; i <= pieces; ++i) {
        if (empty) {
            tstr member = test_font_bzip2(vstr_from_cstr(""),block); if (!member) { tstr_free(result); return NULL; }
            tstr next = tstr_cat_v(result,tstr_to_v(member)); tstr_free(member); if (!next) { tstr_free(result); return NULL; } result = next;
        }
        if (i == pieces) break;
        size_t bytes = source.len/pieces+(i < source.len%pieces ? 1u : 0u); const char *start = source.data; if (offset) start += offset;
        tstr member = test_font_bzip2(vstr_from_buf(start,bytes),block); if (!member) { tstr_free(result); return NULL; }
        tstr next = tstr_cat_v(result,tstr_to_v(member)); tstr_free(member); if (!next) { tstr_free(result); return NULL; } result = next; offset += bytes;
    }
    return result;
}
/* Test-only .Z packer: caller supplies code widths; it has no dictionary or
 * decoder. Trace tests explicitly author references/KwKwK and expected bytes. */
typedef struct test_lzw_writer { tstr bytes; unsigned char group[16]; unsigned bits,width; } test_lzw_writer;
static inline bool test_lzw_flush(test_lzw_writer *writer,bool padded) {
    if (!writer->bits) return true;
    unsigned count = padded ? writer->width : (writer->bits+7u)/8u;
    tstr next = tstr_cat_v(writer->bytes,vstr_from_buf((const char *)writer->group,count)); if (!next) return false;
    writer->bytes = next; writer->bits = 0u; memset(writer->group,0,sizeof(writer->group)); return true;
}
static inline bool test_lzw_put(test_lzw_writer *writer,unsigned code,unsigned width) {
    if (writer->width != width || writer->bits == width*8u) { if (!test_lzw_flush(writer,true)) return false; writer->width = width; }
    for (unsigned i = 0; i < width; ++i) if (code&(1u<<i)) writer->group[(writer->bits+i)/8u] |= (unsigned char)(1u<<((writer->bits+i)%8u));
    writer->bits += width; return true;
}
static inline test_lzw_writer test_lzw_begin(unsigned maxbits,bool block) {
    unsigned char header[3] = {31,157,(unsigned char)(maxbits|(block ? 128u : 0u))}; test_lzw_writer result = {0}; result.bytes = tstr_new_len(header,3u); result.width = 9u; return result;
}
static inline tstr test_lzw_end(test_lzw_writer *writer) {
    if (!test_lzw_flush(writer,false)) { tstr_free(writer->bytes); return NULL; } return writer->bytes;
}
/* Literal-only encoder deliberately does no LZW string matching. It exercises
 * width growth/full dictionaries and CLEAR at an independent byte interval. */
static inline tstr test_font_lzw(vstr source,unsigned maxbits,bool block,unsigned interval) {
    test_lzw_writer writer = test_lzw_begin(maxbits,block); if (!writer.bytes) return NULL;
    unsigned width = 9u,available = block ? 257u : 256u,since = 0u; bool previous = false;
    for (size_t i = 0; i < source.len; ++i) {
        if (available == (1u<<width) && width < maxbits) ++width;
        if (block && interval && since == interval) {
            if (!test_lzw_put(&writer,256u,width) || !test_lzw_flush(&writer,true)) { tstr_free(writer.bytes); return NULL; }
            available = 257u; width = 9u; previous = false; since = 0u;
        }
        if (!test_lzw_put(&writer,(unsigned char)source.data[i],width)) { tstr_free(writer.bytes); return NULL; }
        if (previous && available < (1u<<maxbits)) ++available; previous = true; ++since;
    }
    return test_lzw_end(&writer);
}
/* Layout0..2 gzip single/split/split-with-empties;3..5 bzip2 equivalents;
 *6..8 LZW nonblock/block/block-CLEAR, flavors select maxbits9/12/16. */
static inline tstr test_font_transport(vstr source,unsigned layout,unsigned flavor) {
    if (layout >= 9u || flavor >= 3u) return NULL;
    if (layout >= 6u) return test_font_lzw(source,flavor == 0u ? 9u : flavor == 1u ? 12u : 16u,layout != 6u,layout == 8u ? 193u : 0u);
    if (layout < 3u) return !layout ? test_font_gzip(source,flavor) : test_font_gzip_parts(source,3u,layout == 2u,flavor);
    unsigned block = 1u+flavor*4u; return layout == 3u ? test_font_bzip2(source,block) : test_font_bzip2_parts(source,3u,layout == 5u,block);
}
#endif
