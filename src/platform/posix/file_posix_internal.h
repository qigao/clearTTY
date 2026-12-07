#ifndef CLEARTTY_FILE_POSIX_INTERNAL_H
#define CLEARTTY_FILE_POSIX_INTERNAL_H

#include <cleartty/owned_bytes.h>
#include <sys/stat.h>

/* Successful reads may publish the stat result from the same open descriptor. */
gty_status gty_posix_read_file(stl_allocator allocator, const char *path,
    size_t max_bytes, gty_owned_bytes *out, struct stat *out_info);

#endif
