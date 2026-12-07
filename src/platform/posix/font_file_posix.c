#include "../font_file_internal.h"
#include "file_posix_internal.h"
#include "../../font/source_internal.h"
#include "../../common/owned_bytes_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

/* Exact file source. O_NONBLOCK prevents a named pipe from blocking admission
 * before fstat rejects it. The same descriptor supplies size and content. */
gty_status gty_posix_read_file(stl_allocator allocator, const char *path,
    size_t max_bytes, gty_owned_bytes *out, struct stat *out_info) {
    if (!vstr_utf8_valid(vstr_from_cstr(path))) return GTY_INVALID_DATA;
    int fd;
    do { fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK); } while (fd < 0 && errno == EINTR);
    if (fd < 0) return GTY_IO_ERROR;
    struct stat info;
    int queried;
    do { queried = fstat(fd, &info); } while (queried != 0 && errno == EINTR);
    gty_status status = GTY_OK;
    gty_owned_bytes file = {0};
    if (queried != 0 || !S_ISREG(info.st_mode)) status = GTY_IO_ERROR;
    else if (info.st_size < 0) status = GTY_INVALID_DATA;
    else if ((uintmax_t)info.st_size > max_bytes) status = GTY_CAPACITY_EXCEEDED;
    else {
        status = gty_owned_bytes_allocate(allocator, (size_t)info.st_size, max_bytes, &file);
        size_t offset = 0u;
        while (status == GTY_OK && offset < file.bytes.len) {
            const size_t remaining = file.bytes.len - offset;
            const size_t chunk = remaining > 1024u * 1024u ? 1024u * 1024u : remaining;
            ssize_t count;
            do { count = read(fd, (char *)file.bytes.data + offset, chunk); } while (count < 0 && errno == EINTR);
            if (count <= 0) status = GTY_IO_ERROR;
            else offset += (size_t)count;
        }
        if (status == GTY_OK) {
            char extra;
            ssize_t count;
            do { count = read(fd, &extra, 1u); } while (count < 0 && errno == EINTR);
            if (count != 0) status = GTY_IO_ERROR;
        }
    }
    if (close(fd) != 0 && status == GTY_OK) status = GTY_IO_ERROR;
    if (status == GTY_OK) {
        *out = file;
        if (out_info != NULL) *out_info = info;
    }
    else gty_owned_bytes_destroy(&file);
    return status;
}

gty_status gty_native_font_file_read(stl_allocator allocator, const char *path,
    gty_owned_bytes *out) {
    return gty_posix_read_file(allocator, path, GTY_FONT_SOURCE_BYTES, out, NULL);
}
