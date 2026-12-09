#include "../font_file_internal.h"
#include "../../font/source_internal.h"
#include "file_win32.h"

cleartty_status native_font_file_read(stl_allocator allocator, const char *path,
    cleartty_owned_bytes *out) {
    win32_file file = {0};
    const cleartty_status status = win32_read_file(allocator, path, FONT_SOURCE_BYTES, &file);
    if (status == CLEARTTY_OK) *out = (cleartty_owned_bytes){file.bytes, file.allocator};
    return status;
}
