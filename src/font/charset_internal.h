#ifndef CLEARTTY_FONT_CHARSET_INTERNAL_H
#define CLEARTTY_FONT_CHARSET_INTERNAL_H
#include <cleartty/status.h>
#include <cleartty/allocation.h>
#include <core/vstr.h>
#include <stdint.h>
#include <stdbool.h>
/* Constructor-local unique converter owner. Zero state is Unicode identity;
 * never copy a live owner or open over one. Fixed encoding units, no process locale or callbacks.
 * Mandatory allocator is copied for retained state; context/code outlive close.
 * Unicode identity allocates none. All outputs preserve their prior value on
 * failure. Close releases the original exact extent and resets the owner. */
typedef struct font_charset {
    unsigned id; void *decoder;
    stl_allocator allocator;
    uint32_t bytes[256]; uint8_t defined[32]; bool byte_map;
} font_charset;
cleartty_status font_charset_open(stl_allocator allocator,vstr registry,vstr encoding,font_charset *out);
/* Explicit single-byte WinFNT ID; a temporary converter builds a fixed table.
 * No converter or allocator borrow is retained; context is needed only through
 * return. Unsupported/locale-dependent IDs fail. */
cleartty_status font_charset_open_fnt(stl_allocator allocator,uint32_t id,font_charset *out);
bool font_charset_matches(const font_charset *charset,vstr registry,vstr encoding);

/* Only FNT byte-table holes commit present=false, without changing scalar.
 * PCF units remain strict; decoder failures preserve both outputs. */
cleartty_status font_charset_lookup(font_charset *charset,uint32_t code,uint32_t *out,bool *present);
cleartty_status font_charset_scalar(font_charset *charset,uint32_t code,uint32_t *out);
void font_charset_close(font_charset *charset);
#endif
