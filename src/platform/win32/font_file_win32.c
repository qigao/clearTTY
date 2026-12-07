#include "../font_file_internal.h"
#include "../../font/source_internal.h"
#include "file_win32.h"

gty_status gty_native_font_file_read(stl_allocator allocator, const char *path,
    gty_owned_bytes *out) {
    gty_win32_file file = {0};
    const gty_status status = gty_win32_read_file(allocator, path, GTY_FONT_SOURCE_BYTES, &file);
    if (status == GTY_OK) *out = (gty_owned_bytes){file.bytes, file.allocator};
    return status;
}
