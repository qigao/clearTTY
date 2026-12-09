#include "../src/font/source_internal.h"
#include "font_compression_fixture.h"
#include "allocation_fixture.h"
#include <tinytest.h>
#include <stdint.h>
#include <string.h>

static const char content[] = "opaque\0font\xff\x80\0transport";
static void size_field(tstr bytes,uint32_t size) { size_t n = tstr_len(bytes); for (unsigned i = 0; i < 4u; ++i) bytes[n-4u+i] = (char)(size>>(i*8u)); }
suite("bounded explicit Unix compress font transport") {
    static tstr encoded,payload; static font_decoded decoded;
    static test_lzw_writer writer;
    after_each() { tstr_free(encoded); encoded = NULL; font_source_close(&decoded); tstr_free(payload); payload = NULL; tstr_free(writer.bytes); writer = (test_lzw_writer){0}; }
    for (unsigned bits = 9u; bits <= 16u; ++bits) for (unsigned mode = 0; mode < 5u; ++mode) {
    it("decodes binary literals through every width full dictionary and CLEAR bits=%u mode=%u",bits,mode) {
        size_t n = 70003u; payload = tstr_new_len(NULL,n); check_not_null(payload); for (size_t i = 0; i < n; ++i) payload[i] = (char)(i*37u+11u);
        encoded = test_font_lzw(tstr_to_v(payload),bits,mode != 0u,mode == 2u ? 193u : mode == 3u ? 1201u : mode == 4u ? 40001u : 0u); check_not_null(encoded);
        check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),n,&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,n); check_equal(decoded.bytes.data,payload,n); check_equal(decoded.bytes.data[n],'\0');
    }
    }
    for (unsigned bits = 9u; bits <= 16u; ++bits) for (unsigned block = 0; block < 2u; ++block) {
    it("resolves the last assigned code after the maximum-width dictionary fills bits=%u block=%u",bits,block) {
        unsigned available = block ? 257u : 256u,capacity = 1u<<bits,n = capacity-available+1u,width = 9u; writer = test_lzw_begin(bits,block != 0u); check_not_null(writer.bytes); payload = tstr_new_len(NULL,n+4u); check_not_null(payload);
        for (unsigned i = 0; i < n; ++i) { if (available == (1u<<width) && width < bits) ++width; payload[i] = (char)(i*37u+11u); check_true(test_lzw_put(&writer,(unsigned char)payload[i],width)); if (i) ++available; }
        for (unsigned i = 0; i < 2u; ++i) { check_true(test_lzw_put(&writer,capacity-1u,bits)); payload[n+i*2u] = payload[n-2u]; payload[n+i*2u+1u] = payload[n-1u]; }
        encoded = test_lzw_end(&writer); writer.bytes = NULL; check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),n+4u,&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,(size_t)n+4u); check_equal(decoded.bytes.data,payload,n+4u);
    }
    }
    for (unsigned block = 0u; block < 2u; ++block) {
    it("decodes independently authored dictionary references and KwKwK block=%u",block) {
        writer = test_lzw_begin(16u,block != 0u); check_not_null(writer.bytes);
        check_true(test_lzw_put(&writer,'A',9u)); check_true(test_lzw_put(&writer,'B',9u)); check_true(test_lzw_put(&writer,block ? 257u : 256u,9u)); check_true(test_lzw_put(&writer,block ? 259u : 258u,9u));
        encoded = test_lzw_end(&writer); writer.bytes = NULL; check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),7u,&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,(size_t)7u); check_equal(decoded.bytes.data,"ABABABA",7u);
    }
    }
    for (unsigned repeats = 1u; repeats <= 3u; ++repeats) {
    it("aligns repeated CLEAR and resets dictionary references repeats=%u",repeats) {
        writer = test_lzw_begin(16u,true); check_not_null(writer.bytes); check_true(test_lzw_put(&writer,'A',9u)); check_true(test_lzw_put(&writer,257u,9u));
        for (unsigned i = 0; i < repeats; ++i) { check_true(test_lzw_put(&writer,256u,9u)); check_true(test_lzw_flush(&writer,true)); }
        check_true(test_lzw_put(&writer,'B',9u)); check_true(test_lzw_put(&writer,257u,9u)); encoded = test_lzw_end(&writer); writer.bytes = NULL; check_not_null(encoded);
        check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),6u,&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,(size_t)6u); check_equal(decoded.bytes.data,"AAABBB",6u);
    }
    }
    for (unsigned fault = 0; fault < 10u; ++fault) {
    it("rejects invalid headers incomplete codes and impossible dictionary references fault=%u",fault) {
        if (fault < 5u) { encoded = test_font_lzw(vstr_from_buf(content,sizeof(content)),16u,true,0u); check_not_null(encoded); encoded[2] = (char)(fault == 0u ? 8u : fault == 1u ? 17u : fault == 2u ? 0u : fault == 3u ? 48u : 80u); }
        else {
            writer = test_lzw_begin(16u,true); check_not_null(writer.bytes);
            if (fault == 5u) check_true(test_lzw_put(&writer,256u,9u));
            else if (fault == 6u) { check_true(test_lzw_put(&writer,'A',9u)); check_true(test_lzw_put(&writer,258u,9u)); }
            else if (fault == 7u) { check_true(test_lzw_put(&writer,'A',9u)); check_true(test_lzw_put(&writer,256u,9u)); check_true(test_lzw_flush(&writer,true)); check_true(test_lzw_put(&writer,257u,9u)); }
            else if (fault == 8u) check_true(test_lzw_put(&writer,'A',9u));
            encoded = test_lzw_end(&writer); writer.bytes = NULL; check_not_null(encoded); if (fault == 8u) check_true(tstr_set_len_checked(encoded,4u));
        }
        font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),1024u,&result),CLEARTTY_INVALID_DATA); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("checks the exact output limit before allocating expanded storage excess=%u",excess) {
        encoded = test_font_lzw(vstr_from_buf(content,sizeof(content)),16u,true,0u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)-excess,&decoded),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(decoded.bytes.data); else check_equal(decoded.bytes.data,content,sizeof(content));
    }
    }
    for (unsigned nested = 0; nested < 3u; ++nested) {
    it("rejects nested gzip bzip2 and LZW signatures nested=%u",nested) {
        static const char headers[3][4] = {"\x1f\x8b\x08","BZh","\x1f\x9d\x90"}; encoded = test_font_lzw(vstr_from_buf(headers[nested],3u),16u,true,0u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),3u,&decoded),CLEARTTY_INVALID_DATA); check_null(decoded.bytes.data);
    }
    }
    it("accepts physical EOF without inventing a checksum or end marker") {
        static const char bytes[] = "\x1f\x9d\x90\x41\xfe"; encoded = tstr_new_len(bytes,sizeof(bytes)-1u); check_not_null(encoded);
        check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),1u,&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,(size_t)1u); check_equal(decoded.bytes.data[0],'A');
    }
    it("fills a9-bit dictionary after CLEAR without growing beyond the declared width") {
        payload = tstr_new_len(NULL,3001u); check_not_null(payload); memset(payload,'A',3001u); encoded = test_font_lzw(tstr_to_v(payload),9u,true,701u); check_not_null(encoded);
        check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),3001u,&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,(size_t)3001u); check_equal(decoded.bytes.data,payload,3001u);
    }
    it("never publishes a complete valid byte prefix followed by an impossible code") {
        writer = test_lzw_begin(16u,true); check_not_null(writer.bytes); for (size_t i = 0; i < sizeof(content); ++i) check_true(test_lzw_put(&writer,(unsigned char)content[i],9u)); check_true(test_lzw_put(&writer,511u,9u));
        encoded = test_lzw_end(&writer); writer.bytes = NULL; check_not_null(encoded); font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),1024u,&result),CLEARTTY_INVALID_DATA); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u);
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds real64MiB dictionary-chain expansion before publication excess=%u",excess) {
        writer = test_lzw_begin(16u,true); check_not_null(writer.bytes); check_true(test_lzw_put(&writer,'A',9u)); unsigned width = 9u;
        for (unsigned code = 257u; code < 11840u; ++code) { if (code == (1u<<width)) ++width; check_true(test_lzw_put(&writer,code,width)); }
        for (unsigned i = 0; i < 8544u+excess; ++i) { unsigned available = 11840u+i; if (available == (1u<<width)) ++width; check_true(test_lzw_put(&writer,'A',width)); }
        encoded = test_lzw_end(&writer); writer.bytes = NULL; check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),FONT_SOURCE_BYTES,&decoded),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        if (excess) check_null(decoded.bytes.data); else { char page[4096]; memset(page,'A',sizeof(page)); check_equal(decoded.bytes.len,(size_t)FONT_SOURCE_BYTES); for (size_t i = 0; i < decoded.bytes.len; i += sizeof(page)) check_equal(decoded.bytes.data+i,page,sizeof(page)); }
    }
    }
}
suite("bounded explicit font bzip2 transport") {
    static tstr encoded,other,input; static font_decoded decoded;
    before_each() { encoded = test_font_bzip2(vstr_from_buf(content,sizeof(content)),9u); check_not_null(encoded); }
    after_each() { tstr_free(encoded); encoded = NULL; font_source_close(&decoded); tstr_free(other); other = NULL; tstr_free(input); input = NULL; }
    for (unsigned block = 1u; block <= 9u; ++block) for (unsigned parts = 0; parts < 2u; ++parts) {
    it("preserves binary content across all block sizes and concatenated empty members block=%u parts=%u",block,parts) {
        tstr_free(encoded); encoded = parts ? test_font_bzip2_parts(vstr_from_buf(content,sizeof(content)),3u,true,block) : test_font_bzip2(vstr_from_buf(content,sizeof(content)),block); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content),&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,sizeof(content)); check_equal(decoded.bytes.data,content,sizeof(content)); check_equal(decoded.bytes.data[sizeof(content)],'\0'); tstr_free(encoded); encoded = NULL; check_equal(decoded.bytes.data,content,sizeof(content));
    }
    }
    for (unsigned bad = 0; bad < 9u; ++bad) {
    it("rejects invalid block headers data block/combined CRC truncation trailing bytes and empty aggregate bad=%u",bad) {
        if (bad < 2u) encoded[3] = bad ? ':' : '0'; else if (bad == 2u) encoded[4] = 0; else if (bad == 3u) encoded[10] ^= 1; else if (bad == 4u) ((unsigned char *)encoded)[tstr_len(encoded)-1u] ^= 128u;
        else if (bad == 5u) check_true(tstr_set_len_checked(encoded,tstr_len(encoded)-1u)); else if (bad == 6u) { encoded = tstr_cat_v(encoded,vstr_from_buf("\0",1u)); check_not_null(encoded); }
        else if (bad == 7u) { encoded = tstr_cat(encoded,"unrelated trailing bytes"); check_not_null(encoded); }
        else { tstr_free(encoded); encoded = test_font_bzip2_parts(vstr_from_cstr(""),2u,true,1u); check_not_null(encoded); }
        font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)+1u,&result),CLEARTTY_INVALID_DATA); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u);
    }
    }
    for (unsigned at = 0; at < 3u; ++at) {
    it("never publishes a valid prefix after any member CRC failure member=%u",at) {
        tstr_free(encoded); encoded = tstr_new(); check_not_null(encoded);
        for (unsigned i = 0; i < 3u; ++i) { other = test_font_bzip2(vstr_from_buf(content,sizeof(content)),i+1u); check_not_null(other); if (i == at) other[10] ^= 1; encoded = tstr_cat_v(encoded,tstr_to_v(other)); check_not_null(encoded); tstr_free(other); other = NULL; }
        check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)*3u,&decoded),CLEARTTY_INVALID_DATA); check_null(decoded.bytes.data);
    }
    }
    it("rejects every truncated prefix and truncated final suffix") {
        other = tstr_from_v(tstr_to_v(encoded)); check_not_null(other); encoded = tstr_cat_v(encoded,tstr_to_v(other)); check_not_null(encoded);
        for (size_t n = 3u; n < tstr_len(other); ++n) for (unsigned member = 0; member < 2u; ++member) { font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; check_equal(font_source_decode(cleartty_heap_allocator(), vstr_from_buf(encoded,n+member*tstr_len(other)),sizeof(content)*2u,&result),CLEARTTY_INVALID_DATA); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u); }
    }
    for (unsigned order = 0; order < 2u; ++order) {
    it("rejects mixed gzip and bzip2 member sequences instead of dispatching again order=%u",order) {
        other = test_font_gzip(vstr_from_buf(content,sizeof(content)),0u); check_not_null(other); if (order) { tstr swap = encoded; encoded = other; other = swap; } encoded = tstr_cat_v(encoded,tstr_to_v(other)); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)*2u,&decoded),CLEARTTY_INVALID_DATA); check_null(decoded.bytes.data);
    }
    }
    for (unsigned kind = 0; kind < 4u; ++kind) {
    it("rejects nested transports including signatures split across members kind=%u",kind) {
        static const char lzw[] = "\x1f\x9d\0";
        other = kind == 0u ? test_font_gzip(vstr_from_buf(content,sizeof(content)),0u) : kind == 3u ? tstr_new_len(lzw,sizeof(lzw)) : test_font_bzip2(vstr_from_buf(content,sizeof(content)),1u); check_not_null(other); tstr_free(encoded);
        encoded = kind == 2u ? test_font_gzip_parts(tstr_to_v(other),(unsigned)tstr_len(other),true,0u) : test_font_bzip2_parts(tstr_to_v(other),(unsigned)tstr_len(other),true,1u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),1024u,&decoded),CLEARTTY_INVALID_DATA); check_null(decoded.bytes.data);
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("bounds aggregate output across bzip2 members at exact capacity excess=%u",excess) {
        tstr_free(encoded); encoded = test_font_bzip2_parts(vstr_from_buf(content,sizeof(content)),3u,true,9u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)-excess,&decoded),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(decoded.bytes.data); else check_equal(decoded.bytes.data,content,sizeof(content));
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("counts empty bzip2 members at the4096-member bound excess=%u",excess) {
        tstr_free(encoded); encoded = tstr_new(); check_not_null(encoded); other = test_font_bzip2(vstr_from_cstr(""),1u); check_not_null(other);
        for (unsigned i = 0; i < FONT_SOURCE_MEMBERS-1u+excess; ++i) { encoded = tstr_cat_v(encoded,tstr_to_v(other)); check_not_null(encoded); } tstr_free(other); other = test_font_bzip2(vstr_from_buf(content,sizeof(content)),1u); check_not_null(other); encoded = tstr_cat_v(encoded,tstr_to_v(other)); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content),&decoded),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(decoded.bytes.data); else check_equal(decoded.bytes.data,content,sizeof(content));
    }
    }
    for (unsigned block = 0; block < 2u; ++block) {
    it("crosses block and streaming window boundaries in normal decompression mode block=%u",block) {
        input = tstr_new_len(NULL,250000u); check_not_null(input); for (size_t i = 0; i < tstr_len(input); ++i) input[i] = (char)((i*31u+i/257u)%251u); tstr_free(encoded); encoded = test_font_bzip2(tstr_to_v(input),block ? 9u : 1u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),tstr_len(input),&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,tstr_len(input)); check_equal(decoded.bytes.data,input,tstr_len(input));
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("checks real64MiB expansion and one-byte excess for bzip2 excess=%u",excess) {
        input = tstr_new_len(NULL,(size_t)FONT_SOURCE_BYTES+excess); check_not_null(input); memset(input,'x',tstr_len(input)); tstr_free(encoded); encoded = test_font_bzip2(tstr_to_v(input),9u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),FONT_SOURCE_BYTES,&decoded),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(decoded.bytes.data); else { check_equal(decoded.bytes.len,tstr_len(input)); check_equal(decoded.bytes.data,input,tstr_len(input)); }
    }
    }
}
suite("bounded explicit font gzip transport") {
    static tstr encoded,inner; static font_decoded decoded;
    before_each() { encoded = test_font_gzip(vstr_from_buf(content,sizeof(content)),0u); check_not_null(encoded); }
    after_each() { tstr_free(encoded); encoded = NULL; font_source_close(&decoded); tstr_free(inner); inner = NULL; }
    it("leaves plain binary input borrowed and commits no transport owner") {
        check_equal(font_source_decode(cleartty_heap_allocator(), vstr_from_buf(content,sizeof(content)),sizeof(content),&decoded),CLEARTTY_OK); check_null(decoded.bytes.data);
    }
    for (unsigned metadata = 0; metadata < 3u; ++metadata) {
    it("preserves exact binary bytes with standard optional metadata and stored deflate metadata=%u",metadata) {
        tstr_free(encoded); encoded = test_font_gzip(vstr_from_buf(content,sizeof(content)),metadata); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content),&decoded),CLEARTTY_OK); check_not_null(decoded.bytes.data); check_equal(decoded.bytes.len,sizeof(content)); check_equal(decoded.bytes.data,content,sizeof(content)); check_equal(decoded.bytes.data[sizeof(content)],'\0'); tstr_free(encoded); encoded = NULL; check_equal(decoded.bytes.data,content,sizeof(content));
    }
    }
    for (unsigned bad = 0; bad < 9u; ++bad) {
    it("rejects corrupt method flags CRC ISIZE metadata trailing bytes and empty aggregate atomically bad=%u",bad) {
        if (bad == 0u) encoded[2] = 0; else if (bad == 1u) encoded[3] |= 32; else if (bad == 2u) encoded[tstr_len(encoded)-8u] ^= 1;
        else if (bad == 3u) size_field(encoded,(uint32_t)sizeof(content)-1u); else if (bad == 4u) size_field(encoded,(uint32_t)sizeof(content)+1u);
        else if (bad == 5u) { tstr_free(encoded); encoded = test_font_gzip(vstr_from_buf(content,sizeof(content)),1u); check_not_null(encoded); encoded[12] ^= 1; }
        else if (bad == 6u) { encoded = tstr_cat(encoded,"plain trailing data"); check_not_null(encoded); }
        else if (bad == 7u) { static const char zeros[8] = {0}; encoded = tstr_cat_v(encoded,vstr_from_buf(zeros,sizeof(zeros))); check_not_null(encoded); }
        else { tstr_free(encoded); encoded = test_font_gzip(vstr_from_cstr(""),0u); check_not_null(encoded); }
        font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)+1u,&result),CLEARTTY_INVALID_DATA); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u);
    }
    }
    for (unsigned pieces = 1u; pieces <= 5u; ++pieces) for (unsigned empty = 0; empty < 2u; ++empty) for (unsigned metadata = 0; metadata < 3u; ++metadata) {
    it("concatenates validated binary members including empty boundaries pieces=%u empty=%u metadata=%u",pieces,empty,metadata) {
        tstr_free(encoded); encoded = test_font_gzip_parts(vstr_from_buf(content,sizeof(content)),pieces,empty != 0u,metadata); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content),&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,sizeof(content)); check_equal(decoded.bytes.data,content,sizeof(content)); check_equal(decoded.bytes.data[sizeof(content)],'\0');
    }
    }
    it("treats separately compressed complete payloads as concatenation rather than selecting a member") {
        inner = tstr_from_v(tstr_to_v(encoded)); check_not_null(inner); encoded = tstr_cat_v(encoded,tstr_to_v(inner)); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)*2u,&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,sizeof(content)*2u); check_equal(decoded.bytes.data,content,sizeof(content)); check_equal(decoded.bytes.data+sizeof(content),content,sizeof(content));
    }
    for (unsigned at = 0; at < 3u; ++at) for (unsigned fault = 0; fault < 4u; ++fault) {
    it("rejects first middle or final member corruption without publishing a valid prefix member=%u fault=%u",at,fault) {
        tstr_free(encoded); encoded = tstr_new(); check_not_null(encoded); size_t start = 0u,bytes = 0u;
        for (unsigned i = 0; i < 3u; ++i) { inner = test_font_gzip(vstr_from_buf(content,sizeof(content)),i%3u); check_not_null(inner); if (i == at) { start = tstr_len(encoded); bytes = tstr_len(inner); } encoded = tstr_cat_v(encoded,tstr_to_v(inner)); check_not_null(encoded); tstr_free(inner); inner = NULL; }
        if (fault == 0u) encoded[start+bytes-8u] ^= 1; else if (fault == 1u) encoded[start+bytes-4u] ^= 1; else if (fault == 2u) encoded[start+2u] = 0; else encoded[start+3u] |= 32;
        font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)*3u,&result),CLEARTTY_INVALID_DATA); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u);
    }
    }
    it("rejects all truncation points of a final member after a complete valid prefix") {
        inner = tstr_from_v(tstr_to_v(encoded)); check_not_null(inner); size_t first = tstr_len(encoded); encoded = tstr_cat_v(encoded,tstr_to_v(inner)); check_not_null(encoded);
        for (size_t n = 1u; n < tstr_len(inner); ++n) { font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; check_equal(font_source_decode(cleartty_heap_allocator(), vstr_from_buf(encoded,first+n),sizeof(content)*2u,&result),CLEARTTY_INVALID_DATA); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u); }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("checks the aggregate decoded limit instead of each member independently excess=%u",excess) {
        tstr_free(encoded); encoded = test_font_gzip_parts(vstr_from_buf(content,sizeof(content)),3u,true,1u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)-excess,&decoded),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(decoded.bytes.data); else check_equal(decoded.bytes.data,content,sizeof(content));
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("counts empty members at the exact4096-member bound excess=%u",excess) {
        tstr_free(encoded); encoded = tstr_new(); check_not_null(encoded); inner = test_font_gzip(vstr_from_cstr(""),0u); check_not_null(inner);
        for (unsigned i = 0; i < FONT_SOURCE_MEMBERS-1u+excess; ++i) { encoded = tstr_cat_v(encoded,tstr_to_v(inner)); check_not_null(encoded); } tstr_free(inner); inner = test_font_gzip(vstr_from_buf(content,sizeof(content)),0u); check_not_null(inner); encoded = tstr_cat_v(encoded,tstr_to_v(inner)); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content),&decoded),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(decoded.bytes.data); else check_equal(decoded.bytes.data,content,sizeof(content));
    }
    }
    for (unsigned nested = 0; nested < 3u; ++nested) {
    it("detects nested transport prefixes even when gzip members split their signature nested=%u",nested) {
        static const char lzw[] = "\x1f\x9d\0",bz[] = "BZh9opaque"; vstr payload = nested == 0u ? tstr_to_v(encoded) : nested == 1u ? vstr_from_buf(lzw,sizeof(lzw)) : vstr_from_buf(bz,sizeof(bz)); inner = test_font_gzip_parts(payload,(unsigned)payload.len,true,1u); check_not_null(inner); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(inner),1024u,&decoded),CLEARTTY_INVALID_DATA); check_null(decoded.bytes.data);
    }
    }
    it("rejects every truncated gzip prefix without committing a partial allocation") {
        for (size_t n = 2u; n < tstr_len(encoded); ++n) { font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; cleartty_status status = font_source_decode(cleartty_heap_allocator(), vstr_from_buf(encoded,n),sizeof(content),&result); check_true(status == CLEARTTY_INVALID_DATA || status == CLEARTTY_CAPACITY_EXCEEDED); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u); }
    }
    it("preserves UTF-8 and binary bytes even when every byte belongs to a separate member") {
        static const char mixed[] = "\xe4\xb8\xad\xf0\x9f\x98\x80\0\xff\x01"; tstr_free(encoded); encoded = test_font_gzip_parts(vstr_from_buf(mixed,sizeof(mixed)),sizeof(mixed),true,1u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(mixed),&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,sizeof(mixed)); check_equal(decoded.bytes.data,mixed,sizeof(mixed));
    }
    it("rejects a sequence consisting only of valid empty members") {
        tstr_free(encoded); encoded = test_font_gzip_parts(vstr_from_cstr(""),3u,true,1u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),16u,&decoded),CLEARTTY_INVALID_DATA); check_null(decoded.bytes.data);
    }
    for (unsigned boundary = 0; boundary < 3u; ++boundary) {
    it("materializes cross-member payloads around the streaming window boundary boundary=%u",boundary) {
        size_t n = 32767u+boundary; inner = tstr_new_len(NULL,n); check_not_null(inner); for (size_t i = 0; i < n; ++i) inner[i] = (char)(i%127u); tstr_free(encoded); encoded = test_font_gzip_parts(tstr_to_v(inner),3u,true,1u); check_not_null(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),n,&decoded),CLEARTTY_OK); check_equal(decoded.bytes.len,n); check_equal(decoded.bytes.data,inner,n);
    }
    }
    for (unsigned nested = 0; nested < 3u; ++nested) {
    it("never tries another decompressor for nested or unsupported transport nested=%u",nested) {
        static const char lzw[] = "\x1f\x9d\0",bz[] = "BZh9opaque"; vstr payload = nested == 0u ? tstr_to_v(encoded) : nested == 1u ? vstr_from_buf(lzw,sizeof(lzw)) : vstr_from_buf(bz,sizeof(bz));
        inner = test_font_gzip(payload,0u); check_not_null(inner); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(inner),1024u,&decoded),CLEARTTY_INVALID_DATA); check_null(decoded.bytes.data); if (nested) { check_equal(font_source_decode(cleartty_heap_allocator(), payload,1024u,&decoded),CLEARTTY_INVALID_DATA); check_null(decoded.bytes.data); }
    }
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("admits exact decoded byte limit and fails one less before publishing output excess=%u",excess) {
        check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)-excess,&decoded),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK); if (excess) check_null(decoded.bytes.data); else { check_equal(decoded.bytes.len,sizeof(content)); check_equal(decoded.bytes.data,content,sizeof(content)); }
    }
    }
    it("caps actual expansion even when the trailer falsely declares an admitted smaller size") {
        size_field(encoded,(uint32_t)sizeof(content)-1u); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),sizeof(content)-1u,&decoded),CLEARTTY_CAPACITY_EXCEEDED); check_null(decoded.bytes.data);
    }
    it("rejects encoded overflow before reading any payload and preserves output") {
        font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; check_equal(font_source_decode(cleartty_heap_allocator(), vstr_from_buf("x",(size_t)FONT_SOURCE_BYTES+1u),FONT_SOURCE_BYTES,&result),CLEARTTY_CAPACITY_EXCEEDED); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u); check_equal(font_source_decode(cleartty_heap_allocator(), vstr_from_buf(content,sizeof(content)),sizeof(content)-1u,&result),CLEARTTY_CAPACITY_EXCEEDED); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u);
    }
    for (unsigned excess = 0; excess < 2u; ++excess) {
    it("checks the production64MiB decoded boundary using a real compressible payload excess=%u",excess) {
        inner = tstr_new_len(NULL,(size_t)FONT_SOURCE_BYTES+excess); check_not_null(inner); memset(inner,'x',tstr_len(inner)); tstr_free(encoded); encoded = test_font_gzip(tstr_to_v(inner),0u); check_not_null(encoded); check_less(tstr_len(encoded),(size_t)FONT_SOURCE_BYTES); check_equal(font_source_decode(cleartty_heap_allocator(), tstr_to_v(encoded),FONT_SOURCE_BYTES,&decoded),excess ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OK);
        if (excess) check_null(decoded.bytes.data); else { check_equal(decoded.bytes.len,(size_t)FONT_SOURCE_BYTES); check_equal(decoded.bytes.data,inner,tstr_len(inner)); }
    }
    }
    for (unsigned bad = 0; bad < 4u; ++bad) {
    it("rejects invalid arguments without mutating output bad=%u",bad) {
        font_decoded result = {.bytes = {(const char *)(uintptr_t)1u,91u}}; vstr input = bad == 0u ? vstr_from_cstr("") : tstr_to_v(encoded); check_equal(font_source_decode(cleartty_heap_allocator(), input,bad == 1u ? 0u : bad == 2u ? (size_t)FONT_SOURCE_BYTES+1u : FONT_SOURCE_BYTES,bad == 3u ? NULL : &result),CLEARTTY_INVALID_ARGUMENT); check_true(result.bytes.data == (const char *)(uintptr_t)1u && result.bytes.len == 91u);
    }
    }
}


suite("Selected font transport storage") {
    static tstr encoded; static font_decoded decoded, previous;
    static allocation_probe probe;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        tstr seed = test_font_gzip(vstr_from_cstr("existing output"),0u); check_not_null(seed);
        cleartty_status status = font_source_decode(cleartty_heap_allocator(),tstr_to_v(seed),32u,&previous);
        tstr_free(seed); check_equal(status,CLEARTTY_OK);
    }
    after_each() {
        tstr_free(encoded); encoded = NULL; font_source_close(&decoded);
        font_source_close(&previous);
        check_equal(probe.used, (size_t)0); check_equal(probe.live, (size_t)0);
    }
    for (unsigned codec = 0u; codec < 3u; ++codec) {
    for (unsigned failure = 0u; failure < 2u; ++failure) {
    it("rejects each selected codec allocation without publishing or retaining scratch codec=%u failure=%u",codec,failure) {
        const vstr input = vstr_from_buf(content,sizeof(content));
        encoded = codec == 0u ? test_font_gzip(input,0u) : codec == 1u ?
            test_font_bzip2(input,9u) : test_font_lzw(input,16u,true,0u);
        check_not_null(encoded);
        check_equal(font_source_decode(allocation_probe_allocator(&probe),tstr_to_v(encoded),sizeof(content),&decoded),CLEARTTY_OK);
        check_equal(decoded.bytes.data,content,sizeof(content)); check_equal(probe.used,sizeof(content)+1u);
        check_equal(probe.live,(size_t)1u);
        size_t calls = probe.calls; check_greater(calls,(size_t)1);
        font_source_close(&decoded);
        for (size_t point = 1u; point <= calls; ++point) {
            probe = (allocation_probe){.limit = SIZE_MAX, .fail_at = point,
                .failure = failure == 0u ? STL_OUT_OF_MEMORY : STL_CAPACITY_EXCEEDED};
            font_decoded result = previous;
            info("Codec %u rejects allocation %zu of %zu",codec,point,calls);
            check_equal(font_source_decode(allocation_probe_allocator(&probe),tstr_to_v(encoded),sizeof(content),&result),
                failure == 0u ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_CAPACITY_EXCEEDED);
            check_true(result.bytes.data == previous.bytes.data); check_equal(result.bytes.len,previous.bytes.len); check_true(result.allocator.context == previous.allocator.context); check_equal(probe.calls,point);
            check_equal(probe.used,(size_t)0); check_equal(probe.live,(size_t)0);
        }
    }
    }
    it("uses the exact selected peak and copies the returned owner descriptor codec=%u",codec) {
        const vstr input = vstr_from_buf(content,sizeof(content));
        encoded = codec == 0u ? test_font_gzip(input,0u) : codec == 1u ?
            test_font_bzip2(input,9u) : test_font_lzw(input,16u,true,0u);
        check_not_null(encoded);
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(font_source_decode(allocator,tstr_to_v(encoded),sizeof(content),&decoded),CLEARTTY_OK);
        allocator = (stl_allocator){0};
        size_t peak = probe.peak; check_greater(peak,sizeof(content)+1u); check_equal(probe.used,sizeof(content)+1u);
        check_equal(decoded.bytes.data,content,sizeof(content)); font_source_close(&decoded);
        probe = (allocation_probe){.limit = peak}; allocator = allocation_probe_allocator(&probe);
        check_equal(font_source_decode(allocator,tstr_to_v(encoded),sizeof(content),&decoded),CLEARTTY_OK);
        check_equal(probe.peak,peak); check_equal(probe.used,sizeof(content)+1u);
        font_source_close(&decoded);
        probe = (allocation_probe){.limit = peak-1u}; font_decoded result = previous;
        check_equal(font_source_decode(allocation_probe_allocator(&probe),tstr_to_v(encoded),sizeof(content),&result),CLEARTTY_CAPACITY_EXCEEDED);
        check_true(result.bytes.data == previous.bytes.data); check_equal(result.bytes.len,previous.bytes.len); check_true(result.allocator.context == previous.allocator.context); check_equal(probe.used,(size_t)0);
    }
    it("retains only exact independent expanded bytes until moved owner retirement codec=%u",codec) {
        const vstr input = vstr_from_buf(content,sizeof(content));
        encoded = codec == 0u ? test_font_gzip(input,0u) : codec == 1u ?
            test_font_bzip2(input,9u) : test_font_lzw(input,16u,true,0u);
        check_not_null(encoded);
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(font_source_decode(allocator,tstr_to_v(encoded),sizeof(content),&decoded),CLEARTTY_OK);
        allocator = (stl_allocator){0}; tstr_free(encoded); encoded = NULL;
        check_equal(probe.used,sizeof(content)+1u); check_equal(probe.live,(size_t)1u);
        check_true(decoded.allocator.context == &probe);
        check_true(decoded.allocator.allocate == allocation_probe_allocate);
        check_true(decoded.allocator.deallocate == allocation_probe_deallocate);
        check_equal(decoded.bytes.len,sizeof(content)); check_equal(decoded.bytes.data,content,sizeof(content));
        check_equal(decoded.bytes.data[decoded.bytes.len],'\0');
        font_decoded moved = decoded; decoded = (font_decoded){0};
        font_source_close(&decoded); check_equal(probe.used,sizeof(content)+1u);
        check_equal(moved.bytes.data,content,sizeof(content));
        font_source_close(&moved);
        check_null(moved.bytes.data); check_equal(moved.bytes.len,(size_t)0u);
        check_null(moved.allocator.context); check_null(moved.allocator.allocate); check_null(moved.allocator.deallocate);
        check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
        font_source_close(&moved); check_equal(probe.used,(size_t)0u);
    }
    }
    for (unsigned codec = 0u; codec < 4u; ++codec) for (unsigned missing = 0u; missing < 3u; ++missing) {
    it("rejects a missing storage allocator before touching output codec=%u missing=%u",codec,missing) {
        const vstr input = vstr_from_buf(content,sizeof(content));
        encoded = codec == 0u ? test_font_gzip(input,0u) : codec == 1u ? test_font_bzip2(input,1u) :
            codec == 2u ? test_font_lzw(input,16u,true,0u) : tstr_from_v(input);
        check_not_null(encoded); stl_allocator allocator = allocation_probe_allocator(&probe);
        if (missing != 1u) allocator.allocate = NULL;
        if (missing != 2u) allocator.deallocate = NULL;
        font_decoded result = previous;
        check_equal(font_source_decode(allocator,tstr_to_v(encoded),sizeof(content),&result),CLEARTTY_INVALID_ARGUMENT);
        check_true(result.bytes.data == previous.bytes.data); check_equal(result.bytes.len,previous.bytes.len); check_true(result.allocator.context == previous.allocator.context); check_equal(probe.calls,(size_t)0);
    }
    }
    it("admits plain bytes without allocating or retaining the allocator") {
        probe.limit = 0u;
        check_equal(font_source_decode(allocation_probe_allocator(&probe),vstr_from_buf(content,sizeof(content)),sizeof(content),&decoded),CLEARTTY_OK);
        check_null(decoded.bytes.data); check_equal(decoded.bytes.len,(size_t)0u);
        check_null(decoded.allocator.context); check_null(decoded.allocator.allocate); check_null(decoded.allocator.deallocate);
        check_equal(probe.calls,(size_t)0u);
    }
}
