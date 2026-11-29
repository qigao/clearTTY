#ifndef CLEARTTY_NATIVE_FONT_FILE_INTERNAL_H
#define CLEARTTY_NATIVE_FONT_FILE_INTERNAL_H
#include <cleartty/owned_bytes.h>
/* Selected native exact-path reader. Inputs passed public admission, out
 * initially empty. Exact size, EOF and close precede publication of selected
 * length+1 bytes. No alternate path or allocator. */
gty_status gty_native_font_file_read(stl_allocator allocator, const char *path,
    gty_owned_bytes *out);
#endif
