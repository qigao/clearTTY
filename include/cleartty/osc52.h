#ifndef CLEARTTY_OSC52_H
#define CLEARTTY_OSC52_H
#include <cleartty/status.h>
#include <core/vstr.h>
#include <cleartty/owned_bytes.h>
#include <stdbool.h>

enum { GTY_OSC52_READ = 1u, GTY_OSC52_WRITE = 2u,
    GTY_OSC52_MAX_TEXT_BYTES = 32768, GTY_OSC52_MAX_ENCODED_BYTES = 43692,
    GTY_OSC52_MAX_SELECTION_BYTES = 12 };
typedef struct gty_osc52_request {
    vstr text; /* Empty for query/clear; synchronous borrow, never retained. */
    char selection; /* c or s; native Windows s selects its system clipboard. */
    bool query;
} gty_osc52_request;
typedef gty_status (*gty_vt_clipboard_fn)(void *context, const gty_osc52_request *request);

/* Encode a validated UTF-8 text reply using OSC52/ST. c/s only, no embedded NUL,
 * <=32768 text bytes; bound failure is CAPACITY_EXCEEDED, malformed text is
 * INVALID_DATA. Synchronous input borrow. Requires zero out and a valid explicit allocator; success transfers selected
 * bytes, caller destroys the owner before retiring its allocator context. Errors preserve output, no clipping/alternate codec.
 * Example: reply(allocator,'c',vstr_from_cstr("中文"),&text); gty_owned_bytes_destroy(&text). */
gty_status gty_osc52_reply(stl_allocator allocator,char selection, vstr text, gty_owned_bytes *out);
#endif
