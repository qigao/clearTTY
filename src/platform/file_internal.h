#ifndef CLEARTTY_FILE_INTERNAL_H
#define CLEARTTY_FILE_INTERNAL_H
#include <cleartty/owned_bytes.h>
#include <file/fs.h>

/* Bounded binary input. Publish only a complete, NUL-terminated allocation. */
cleartty_status read_regular_file(stl_allocator allocator, const char *path,
    size_t maximum, cleartty_owned_bytes *out);

/* Takes ownership of the open descriptor, including on error. Config readers
 * supply the descriptor whose physical identity they recorded. */
cleartty_status read_file_descriptor(stl_allocator allocator, file_t file,
    uint64_t length, size_t maximum, cleartty_owned_bytes *out);
#endif
