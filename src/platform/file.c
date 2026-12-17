#include "file_internal.h"
#include "../common/owned_bytes_internal.h"
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#endif

cleartty_status read_file_descriptor(stl_allocator allocator, file_t file,
    uint64_t length, size_t maximum, cleartty_owned_bytes *out) {
    cleartty_owned_bytes bytes = {0};
    cleartty_status status = length > maximum || length >= SIZE_MAX
        ? CLEARTTY_CAPACITY_EXCEEDED
        : owned_bytes_allocate(allocator, (size_t)length, maximum, &bytes);
    size_t offset = 0;
    while (status == CLEARTTY_OK && offset < bytes.bytes.len) {
        const size_t remaining = bytes.bytes.len - offset;
        const size_t chunk = remaining > 1024u * 1024u ? 1024u * 1024u : remaining;
        const int count = fs_read(file, (char *)bytes.bytes.data + offset, chunk);
        if (count <= 0) status = CLEARTTY_IO_ERROR;
        else offset += (size_t)count;
    }
    char extra;
    if (status == CLEARTTY_OK && fs_read(file, &extra, 1u) != 0) status = CLEARTTY_IO_ERROR;
    if (fs_close(file) != 0 && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    if (status == CLEARTTY_OK) *out = bytes;
    else cleartty_owned_bytes_destroy(&bytes);
    return status;
}

cleartty_status read_regular_file(stl_allocator allocator, const char *path,
    size_t maximum, cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || !path || !*path || !maximum || !out)
        return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    const vstr name = vstr_from_cstr(path);
    if (!vstr_utf8_valid(name)) return CLEARTTY_INVALID_DATA;
    if (name.len > 32767u) return CLEARTTY_CAPACITY_EXCEEDED;
    fs_stat_t info;
    if (fs_stat(path, &info) != 0 || !info.is_file) return CLEARTTY_IO_ERROR;
    if (info.size > maximum) return CLEARTTY_CAPACITY_EXCEEDED;
    const file_t file = fs_open(path, SALTS_FS_O_RDONLY, 0);
    if (file == SALTS_INVALID_FILE) return CLEARTTY_IO_ERROR;
#ifdef _WIN32
    /* Salts opens with shared writes. Hold a guard on that same object to
     * reject a concurrent writer while reading an immutable snapshot. */
    HANDLE guard = ReOpenFile((HANDLE)_get_osfhandle(file), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, 0);
    if (guard == INVALID_HANDLE_VALUE) {
        (void)fs_close(file);
        return CLEARTTY_IO_ERROR;
    }
#endif
    cleartty_status status = read_file_descriptor(allocator, file, info.size, maximum, out);
#ifdef _WIN32
    if (!CloseHandle(guard) && status == CLEARTTY_OK) {
        cleartty_owned_bytes_destroy(out);
        status = CLEARTTY_IO_ERROR;
    }
#endif
    return status;
}
