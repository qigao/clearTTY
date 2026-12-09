#ifndef CLEARTTY_NATIVE_FONT_FILE_INTERNAL_H
#define CLEARTTY_NATIVE_FONT_FILE_INTERNAL_H
#include <cleartty/owned_bytes.h>
#include "../font/asset_internal.h"
/* Selected native exact-path reader. Inputs passed public admission, out
 * initially empty. Exact size, EOF and close precede publication of selected
 * length+1 bytes. No alternate path or allocator. */
cleartty_status native_font_file_read(stl_allocator allocator, const char *path,
    cleartty_owned_bytes *out);
/* One read/decode/physical selection path, after public admission. */
cleartty_status native_font_asset_read(stl_allocator allocator, const char *path,
    const font_face_query *query, cleartty_font_asset *out);
#endif
