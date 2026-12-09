#include "source_internal.h"
#include "../common/allocation_internal.h"
#include <zlib.h>
#include <bzlib.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { SOURCE_GZIP = 1,SOURCE_LZW,SOURCE_BZIP2,SOURCE_ZLIB_BYTES = 1024*1024,
       SOURCE_BZIP2_BYTES = 8*1024*1024,SOURCE_WINDOW_BYTES = 32*1024 };
typedef struct source_memory { stl_allocator allocator; size_t bytes,limit; cleartty_status failure; } source_memory;
/* Both libraries allocate scalar/pointer structures, not over-aligned objects. */
typedef union source_block { long double alignment; void *pointer; size_t bytes; } source_block;
static void *source_allocate(void *opaque,size_t count,size_t size) {
    source_memory *owner = opaque;
    if (owner->failure != CLEARTTY_OK) return NULL;
    if (count == 0u || size == 0u) { owner->failure = CLEARTTY_INVALID_DATA; return NULL; }
    if (size && count > (owner->limit-sizeof(source_block))/size) { owner->failure = CLEARTTY_CAPACITY_EXCEEDED; return NULL; }
    size_t charged = sizeof(source_block)+count*size;
    if (charged > owner->limit-owner->bytes) { owner->failure = CLEARTTY_CAPACITY_EXCEEDED; return NULL; }
    void *storage = NULL;
    stl_status status = owner->allocator.allocate(owner->allocator.context, charged, &storage);
    if (status != STL_OK) { owner->failure = status_from_allocation(status); return NULL; }
    if (storage == NULL) { owner->failure = CLEARTTY_INVALID_DATA; return NULL; }
    source_block *block = storage;
    block->bytes = charged; owner->bytes += charged; return block+1;
}
static voidpf source_alloc(voidpf opaque,uInt count,uInt size) { return source_allocate(opaque,count,size); }
static void *source_bzip_alloc(void *opaque,int count,int size) { return source_allocate(opaque,(size_t)count,(size_t)size); }
static void source_free(voidpf opaque,voidpf pointer) {
    if (pointer) {
        source_memory *owner = opaque; source_block *block = (source_block *)pointer-1;
        size_t bytes = block->bytes;
        if (bytes > owner->bytes) abort();
        owner->allocator.deallocate(owner->allocator.context, block, bytes); owner->bytes -= bytes;
    }
}
static unsigned compression(vstr input) {
    const unsigned char *p = (const unsigned char *)input.data;
    if (input.len >= 2u && p[0] == 31u && (p[1] == 139u || p[1] == 157u)) return p[1] == 139u ? SOURCE_GZIP : SOURCE_LZW;
    return input.len >= 3u && p[0] == 'B' && p[1] == 'Z' && p[2] == 'h' ? SOURCE_BZIP2 : 0u;
}
typedef struct source_scan { size_t length; unsigned members; unsigned char prefix[3]; } source_scan;
typedef union source_decoder { z_stream gzip; bz_stream bzip2; } source_decoder;
static cleartty_status source_error(unsigned kind,int code,const source_memory *memory) {
    if (memory->failure != CLEARTTY_OK) return memory->failure;
    if (kind == SOURCE_GZIP) { if (code == Z_MEM_ERROR) return CLEARTTY_OUT_OF_MEMORY; return code == Z_STREAM_ERROR || code == Z_VERSION_ERROR ? CLEARTTY_DEPENDENCY_ERROR : CLEARTTY_INVALID_DATA; }
    if (code == BZ_MEM_ERROR) return CLEARTTY_OUT_OF_MEMORY;
    return code == BZ_PARAM_ERROR || code == BZ_SEQUENCE_ERROR || code == BZ_CONFIG_ERROR ? CLEARTTY_DEPENDENCY_ERROR : CLEARTTY_INVALID_DATA;
}
static cleartty_status source_open(unsigned kind,source_decoder *decoder,source_memory *memory) {
    *decoder = (source_decoder){0}; int code;
    if (kind == SOURCE_GZIP) { decoder->gzip.zalloc = source_alloc; decoder->gzip.zfree = source_free; decoder->gzip.opaque = memory; code = inflateInit2(&decoder->gzip,15+16); }
    else { decoder->bzip2.bzalloc = source_bzip_alloc; decoder->bzip2.bzfree = source_free; decoder->bzip2.opaque = memory; code = BZ2_bzDecompressInit(&decoder->bzip2,0,0); }
    return code == 0 ? CLEARTTY_OK : source_error(kind,code,memory);
}
static cleartty_status source_close(unsigned kind,source_decoder *decoder) {
    int code = kind == SOURCE_GZIP ? inflateEnd(&decoder->gzip) : BZ2_bzDecompressEnd(&decoder->bzip2); return code == 0 ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}
/* Adapt only codec I/O/errors. The source walk owns cursor, byte/member limits
 * and publication; neither codec may accept a partial prefix as a source. */
static cleartty_status source_step(unsigned kind,source_decoder *decoder,source_memory *memory,vstr *input,unsigned char *buffer,uInt room,size_t *produced,bool *end) {
    int code;
    if (kind == SOURCE_GZIP) {
        z_stream *z = &decoder->gzip; z->next_in = (Bytef *)input->data; z->avail_in = (uInt)input->len; z->next_out = buffer; z->avail_out = room; code = inflate(z,Z_NO_FLUSH);
        *input = vstr_from_buf((const char *)z->next_in,z->avail_in); *produced = room-z->avail_out; *end = code == Z_STREAM_END;
        return code == Z_OK || *end ? CLEARTTY_OK : source_error(kind,code,memory);
    }
    bz_stream *b = &decoder->bzip2; b->next_in = (char *)input->data; b->avail_in = (unsigned)input->len; b->next_out = (char *)buffer; b->avail_out = room; code = BZ2_bzDecompress(b);
    *input = vstr_from_buf(b->next_in,b->avail_in); *produced = room-b->avail_out; *end = code == BZ_STREAM_END;
    return code == BZ_OK || *end ? CLEARTTY_OK : source_error(kind,code,memory);
}
/* The same bounded walk validates into scratch or materializes into exact
 * storage. A member transition occurs only after the codec checks its trailer. */
static cleartty_status source_compressed(stl_allocator allocator,unsigned kind,vstr input,size_t limit,char *output,source_scan *out) {
    if (kind == SOURCE_LZW) { source_scan result = {.members = 1u}; cleartty_status status = font_source_lzw(allocator,input,limit,output,&result.length,result.prefix); if (status == CLEARTTY_OK) *out = result; return status; }
    source_memory memory = {.allocator = allocator, .limit = kind == SOURCE_GZIP ? SOURCE_ZLIB_BYTES : SOURCE_BZIP2_BYTES}; source_decoder decoder;
    cleartty_status status = source_open(kind,&decoder,&memory);
    if (status != CLEARTTY_OK) { if (memory.bytes != 0u) abort(); return status; }
    bool opened = true;
    source_scan result = {.members = 1u}; unsigned char *scratch = NULL;
    size_t scratch_bytes = 0u;
    if (memory.failure != CLEARTTY_OK) { status = memory.failure; goto done; }
    if (output == NULL) {
        void *storage = NULL;
        status = array_allocate(allocator, SOURCE_WINDOW_BYTES, 1u, &storage, &scratch_bytes);
        if (status != CLEARTTY_OK) { memory.failure = status; goto done; }
        scratch = storage;
    }
    for (;;) {
        size_t remaining = limit-result.length; uInt room = remaining >= SOURCE_WINDOW_BYTES ? SOURCE_WINDOW_BYTES : (uInt)remaining+1u;
        unsigned char *buffer = output ? (unsigned char *)output+result.length : scratch; size_t input_before = input.len,produced; bool end;
        status = source_step(kind,&decoder,&memory,&input,buffer,room,&produced,&end);
        if (produced > remaining) { status = CLEARTTY_CAPACITY_EXCEEDED; break; }
        if (result.length < sizeof(result.prefix)) { size_t copy = sizeof(result.prefix)-result.length; if (copy > produced) copy = produced; memcpy(result.prefix+result.length,buffer,copy); }
        result.length += produced;
        if (memory.failure != CLEARTTY_OK) { status = memory.failure; break; }
        if (status != CLEARTTY_OK) break;
        if (end) {
            if (!input.len) break;
            if (input.len < (kind == SOURCE_GZIP ? 18u : 4u) || compression(input) != kind) { status = CLEARTTY_INVALID_DATA; break; }
            if (result.members == FONT_SOURCE_MEMBERS) { status = CLEARTTY_CAPACITY_EXCEEDED; break; }
            if (kind == SOURCE_GZIP) { int code = inflateReset2(&decoder.gzip,15+16); if (code != Z_OK) { status = source_error(kind,code,&memory); break; } }
            else { status = source_close(kind,&decoder); opened = false; if (status != CLEARTTY_OK) break; status = source_open(kind,&decoder,&memory); if (status != CLEARTTY_OK) break; opened = true; }
            ++result.members;
        } else if (!produced && input_before == input.len) { status = CLEARTTY_INVALID_DATA; break; }
    }
done:
    if (opened) {
        cleartty_status closed = source_close(kind,&decoder);
        if (status == CLEARTTY_OK) status = closed;
    }
    if (scratch != NULL) allocator.deallocate(allocator.context, scratch, scratch_bytes);
    if (memory.bytes != 0u) abort();
    if (memory.failure != CLEARTTY_OK) status = memory.failure;
    if (status == CLEARTTY_OK) *out = result; return status;
}
cleartty_status font_source_decode(stl_allocator allocator,vstr input,size_t limit,font_decoded *out) {
    if (!allocator_valid(allocator) || !out || !vstr_is_valid(input) || !input.len || !limit || limit > FONT_SOURCE_BYTES) return CLEARTTY_INVALID_ARGUMENT;
    if (input.len > FONT_SOURCE_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    unsigned kind = compression(input); if (!kind) { if (input.len > limit) return CLEARTTY_CAPACITY_EXCEEDED; *out = (font_decoded){0}; return CLEARTTY_OK; }
    if (input.len < (kind == SOURCE_GZIP ? 18u : kind == SOURCE_LZW ? 3u : 4u)) return CLEARTTY_INVALID_DATA;
    source_scan checked,expanded; cleartty_status status = source_compressed(allocator,kind,input,limit,NULL,&checked); if (status != CLEARTTY_OK) return status;
    if (!checked.length || compression(vstr_from_buf((const char *)checked.prefix,checked.length < 3u ? checked.length : 3u))) return CLEARTTY_INVALID_DATA;
    void *decoded = NULL; size_t bytes = 0u;
    status = array_allocate(allocator,checked.length+1u,1u,&decoded,&bytes);
    if (status != CLEARTTY_OK) return status;
    status = source_compressed(allocator,kind,input,checked.length,decoded,&expanded);
    if (status == CLEARTTY_OK && (expanded.length != checked.length || compression(vstr_from_buf(decoded,expanded.length)))) status = CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK) *out = (font_decoded){vstr_from_buf(decoded,checked.length),allocator};
    else allocator.deallocate(allocator.context,decoded,bytes);
    return status;
}

void font_source_close(font_decoded *source) {
    if (source->bytes.data != NULL)
        source->allocator.deallocate(source->allocator.context,(void *)source->bytes.data,source->bytes.len+1u);
    *source = (font_decoded){0};
}
