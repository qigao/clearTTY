#ifndef CLEARTTY_BASE64_INTERNAL_H
#define CLEARTTY_BASE64_INTERNAL_H
#include <cleartty/owned_bytes.h>

/* One synchronous, unique owner. storage keeps its admitted capacity+NUL extent;
 * bytes borrows only the decoded prefix, including arbitrary binary/NUL data.
 * Required allocator context/code survive destroy. Do not copy a live owner. */
typedef struct gty_base64_payload {
    gty_owned_bytes storage;
    vstr bytes;
} gty_base64_payload;

/* Decode a nonempty, unfolded Base64 span with Salts Core's counted decoder.
 * max_bytes limits decoded content; capacity rounding is separately charged to
 * allocator. Empty out required. Failure preserves out and propagates admission,
 * invalid-data, limit or dependency errors. Partial decode is never published. */
gty_status gty_base64_decode(stl_allocator allocator,vstr encoded,size_t max_bytes,
    gty_base64_payload *out);
void gty_base64_payload_destroy(gty_base64_payload *payload);
#endif
