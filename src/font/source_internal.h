#ifndef CLEARTTY_FONT_SOURCE_INTERNAL_H
#define CLEARTTY_FONT_SOURCE_INTERNAL_H
#include <cleartty/status.h>
#include <cleartty/allocation.h>
#include <core/vstr.h>

enum { GTY_FONT_SOURCE_BYTES = 64*1024*1024, GTY_FONT_SOURCE_MEMBERS = 4096 };
/* Sole owner of immutable expanded/normalized decoder bytes, not a mutable string.
 * Move by assignment only when retiring the source value without closing it.
 * allocator context/code must outlive all borrowed views and close. */
typedef struct gty_font_decoded { vstr bytes; stl_allocator allocator; } gty_font_decoded;
/* Synchronous borrowed input, one explicit gzip/bzip2/LZW layer, no codec retry.
 * limit is1..64MiB decoded content. Plain input commits an empty owner; compressed
 * input commits one selected length+1 allocation, with a NUL beyond bytes.len.
 * Close only after all consumers stop borrowing. Gzip/bzip2 admit
 * at most4096 same-codec members; empties count, empty aggregate fails.
 * Input stays immutable through validation/count and exact materialization.
 * Encoded input is also bounded to64MiB. Gzip/bzip2 workspace is1/8MiB; the
 * shared32KiB window collects their validated aggregate. Mixed member codecs
 * and nested transport prefixes fail. LZW has one physical-EOF bitstream, no checksum/member
 * semantics: each phase uses at most768KiB dictionary metadata, with no
 * expanded dictionary strings or separately allocated expansion stack.
 * Plain bytes still require raw font admission.
 * Failure preserves *out: INVALID_DATA for malformed/unsupported transport,
 * CAPACITY_EXCEEDED for resource bounds, OUT_OF_MEMORY for allocations,
 * DEPENDENCY_ERROR for codec API/version failures. No retained decoder state. */
/* Output must not contain an owner on success: retire any previous owner first.
 * On failure its complete value is untouched. */
gty_status gty_font_source_decode(stl_allocator allocator,vstr input,size_t limit,gty_font_decoded *out);
/* Exclusive close of a valid owner or zero value; resets after exact retirement. */
void gty_font_source_close(gty_font_decoded *source);
/* Private .Z phase: input header>=3 and immutable. output=NULL validates/counts;
 * output!=NULL requires prior successful validation and limit=measured length,
 * with writable limit bytes. No retained state; outputs commit only on success. */
gty_status gty_font_source_lzw(stl_allocator allocator,vstr input,size_t limit,char *output,size_t *length,unsigned char prefix[3]);
#endif
