#include "source_internal.h"
#include "../common/allocation_internal.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct lzw_entry { uint32_t length; uint16_t parent; unsigned char suffix,prefix[3]; } lzw_entry;
_Static_assert(sizeof(lzw_entry) <= 12u,"LZW dictionary workspace bound");
typedef struct lzw_bits { vstr bytes; size_t group; unsigned bit,width; } lzw_bits;

/* .Z packs eight codes per width-byte group. Growth/CLEAR discard the rest
 * of that group; a physical final group may have only0..7 unused bits. */
static cleartty_status lzw_align(lzw_bits *bits,unsigned width) {
    size_t bytes = bits->bytes.len-bits->group; if (bytes > bits->width) bytes = bits->width;
    if (bytes < bits->width && bytes*8u-bits->bit > 7u) return CLEARTTY_INVALID_DATA;
    bits->group += bytes; bits->bit = 0u; bits->width = width; return CLEARTTY_OK;
}
static cleartty_status lzw_code(lzw_bits *bits,unsigned *code,bool *end) {
    if (bits->bit == bits->width*8u) { bits->group += bits->width; bits->bit = 0u; }
    size_t bytes = bits->bytes.len-bits->group; if (bytes > bits->width) bytes = bits->width;
    unsigned available = (unsigned)bytes*8u-bits->bit;
    if (available < bits->width) { *end = true; return available <= 7u ? CLEARTTY_OK : CLEARTTY_INVALID_DATA; }
    unsigned result = 0u;
    for (unsigned i = 0; i < bits->width; ++i) { unsigned at = bits->bit+i; result |= (((const unsigned char *)bits->bytes.data)[bits->group+at/8u]>>(at%8u)&1u)<<i; }
    bits->bit += bits->width; *code = result; *end = false; return CLEARTTY_OK;
}
static lzw_entry lzw_append(lzw_entry entry,unsigned parent,unsigned char byte) {
    if (entry.length < 3u) entry.prefix[entry.length] = byte; ++entry.length; entry.parent = (uint16_t)parent; entry.suffix = byte; return entry;
}
/* One state machine counts or materializes, never storing expanded dictionary
 * strings. Parent links point only to older assigned codes. The counting pass
 * is O(codes*width); reverse emission adds O(decoded bytes), without recursion
 * or a separate expansion stack. CLEAR reuses the same fixed-size table. */
cleartty_status font_source_lzw(stl_allocator allocator,vstr input,size_t limit,char *output,size_t *length,unsigned char prefix[3]) {
    if (!allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    unsigned flags = (unsigned char)input.data[2],maxbits = flags&31u;
    if ((flags&96u) || maxbits < 9u || maxbits > 16u) return CLEARTTY_INVALID_DATA;
    bool block = (flags&128u) != 0u,have_old = false,started = false;
    unsigned capacity = 1u<<maxbits,next = block ? 257u : 256u;
    void *storage = NULL; size_t bytes = 0u;
    cleartty_status allocated = array_allocate(allocator, capacity, sizeof(lzw_entry), &storage, &bytes);
    if (allocated != CLEARTTY_OK) return allocated;
    lzw_entry *table = storage;
    for (unsigned i = 0; i < 256u; ++i) table[i] = (lzw_entry){.length = 1u,.suffix = (unsigned char)i,.prefix = {(unsigned char)i,0u,0u}};
    lzw_entry old = {0},current; unsigned old_code = 0u; lzw_bits bits = {input,3u,0u,9u}; size_t total = 0u; unsigned char first[3] = {0}; cleartty_status status;
    for (;;) {
        if (next == (1u<<bits.width) && bits.width < maxbits) { status = lzw_align(&bits,bits.width+1u); if (status != CLEARTTY_OK) break; }
        unsigned code = 0u; bool end = false; status = lzw_code(&bits,&code,&end); if (status != CLEARTTY_OK || end) break;
        if (block && code == 256u) {
            if (!started) { status = CLEARTTY_INVALID_DATA; break; }
            status = lzw_align(&bits,9u); if (status != CLEARTTY_OK) break; next = 257u; have_old = false; continue;
        }
        if (!have_old && code >= 256u) { status = CLEARTTY_INVALID_DATA; break; }
        if (code < next) current = table[code];
        else if (code == next && have_old && next < capacity) current = lzw_append(old,old_code,old.prefix[0]);
        else { status = CLEARTTY_INVALID_DATA; break; }
        if (current.length > limit-total) { status = CLEARTTY_CAPACITY_EXCEEDED; break; }
        if (total < 3u) { size_t copy = 3u-total; if (copy > current.length) copy = current.length; memcpy(first+total,current.prefix,copy); }
        if (output) {
            size_t at = total+current.length; lzw_entry entry = current;
            while (entry.length > 1u) { output[--at] = (char)entry.suffix; entry = table[entry.parent]; } output[--at] = (char)entry.prefix[0];
        }
        total += current.length;
        if (have_old && next < capacity) table[next++] = lzw_append(old,old_code,current.prefix[0]);
        old = current; old_code = code; have_old = true; started = true;
    }
    allocator.deallocate(allocator.context, table, bytes); if (status == CLEARTTY_OK) { *length = total; memcpy(prefix,first,3u); } return status;
}

