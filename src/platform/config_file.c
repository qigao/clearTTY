#ifndef _WIN32
#define _XOPEN_SOURCE 700
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#elif defined(__linux__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
#endif
#endif
#include "config_file_internal.h"
#include "config_path_internal.h"
#include <core/fmt.h>

#ifdef _WIN32
#include "win32/file_win32.h"
#include <windows.h>
#else
#include "file_internal.h"
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <unistd.h>
#endif

static cleartty_status read_source(stl_allocator allocator, const char *path,
    size_t max_bytes, cleartty_config_file *out) {
#ifdef _WIN32
    win32_source source = {0};
    const cleartty_status status = win32_read_source(allocator, path, max_bytes, &source);
    if (status == CLEARTTY_OK) *out = (cleartty_config_file){source.path, source.text,
        source.device, source.object, source.object_high, source.allocator};
    return status;
#else
    char *canonical = realpath(path, NULL);
    if (canonical == NULL) return errno == ENOMEM ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_IO_ERROR;
    cleartty_owned_bytes filename = {0}, bytes = {0};
    struct stat info;
    cleartty_status status = cleartty_owned_bytes_copy(allocator, vstr_from_cstr(canonical),
        CLEARTTY_CONFIG_MAX_PATH_BYTES, &filename);
    free(canonical);
    if (status == CLEARTTY_OK) {
        // Read the same object whose identity is used for include cycles and replacement.
        int fd;
        do { fd = open(filename.bytes.data, O_RDONLY | O_CLOEXEC | O_NONBLOCK); } while (fd < 0 && errno == EINTR);
        if (fd < 0) status = CLEARTTY_IO_ERROR;
        else {
            int result;
            do { result = fstat(fd, &info); } while (result != 0 && errno == EINTR);
            if (result != 0 || !S_ISREG(info.st_mode) || info.st_size < 0) {
                (void)fs_close(fd);
                status = CLEARTTY_IO_ERROR;
            } else status = read_file_descriptor(allocator, fd, (uint64_t)info.st_size, max_bytes, &bytes);
        }
    }
    if (status == CLEARTTY_OK) *out = (cleartty_config_file){filename.bytes, bytes.bytes,
        (uint64_t)info.st_dev, (uint64_t)info.st_ino, 0, allocator};
    else cleartty_owned_bytes_destroy(&filename);
    return status;
#endif
}

cleartty_status native_config_read(void *context, vstr parent, vstr name,
    size_t max_bytes, cleartty_config_file *out) {
    if (!context || !out || !max_bytes) return CLEARTTY_INVALID_ARGUMENT;
    const stl_allocator allocator = *(const stl_allocator *)context;
    if (!allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_owned_bytes path = {0};
    cleartty_status status = config_path_admit(name);
    if (status == CLEARTTY_OK) status = parent.len != 0 ? config_owned_path(allocator, name, parent, &path)
        : cleartty_owned_bytes_copy(allocator, name, CLEARTTY_CONFIG_MAX_PATH_BYTES, &path);
    if (status == CLEARTTY_OK) status = read_source(allocator, path.bytes.data, max_bytes, out);
    cleartty_owned_bytes_destroy(&path);
    return status;
}

static cleartty_status replace_config(stl_allocator allocator, const cleartty_config_file *expected,
    vstr contents, bool *published) {
    cleartty_config_file latest = {0};
    cleartty_status status = read_source(allocator, expected->path.data, CLEARTTY_CONFIG_MAX_SOURCE_BYTES, &latest);
    if (status != CLEARTTY_OK) return status;
    bool same = latest.device == expected->device && latest.object == expected->object &&
        latest.object_high == expected->object_high && vstr_eq(latest.text, expected->text);
    cleartty_config_file_destroy(&latest);
    if (!same) return CLEARTTY_INVALID_STATE;

    tstr staging = tstr_new_len(expected->path.data, expected->path.len);
    if (staging == NULL) return CLEARTTY_OUT_OF_MEMORY;
#ifdef _WIN32
    tstr named = tstr_append_format(staging, ".cleartty-{}-{}.tmp", GetCurrentProcessId(), GetTickCount64());
    if (named == NULL) status = CLEARTTY_OUT_OF_MEMORY;
    else {
        staging = named;
        win32_publication result;
        status = win32_replace_file(allocator, expected->path, vstr_from_cstr(staging),
            contents, CLEARTTY_CONFIG_MAX_SOURCE_BYTES, &result);
        *published = result.state != SALTS_FS_REPLACE_NOT_PUBLISHED;
    }
#else
    struct stat mode;
    if (stat(expected->path.data, &mode) != 0) status = CLEARTTY_IO_ERROR;
    else if ((uint64_t)mode.st_dev != expected->device || (uint64_t)mode.st_ino != expected->object)
        status = CLEARTTY_INVALID_STATE;
    else if (!tstr_append(&staging, vstr_from_cstr(".cleartty-XXXXXX"))) status = CLEARTTY_OUT_OF_MEMORY;
    else {
        int fd = mkstemp(staging);
        if (fd < 0) status = CLEARTTY_IO_ERROR;
        else {
            size_t offset = 0;
            while (offset < contents.len && status == CLEARTTY_OK) {
                int count = fs_write(fd, contents.data + offset, contents.len - offset);
                if (count <= 0) status = CLEARTTY_IO_ERROR;
                else offset += (size_t)count;
            }
            if (status == CLEARTTY_OK && fchmod(fd, mode.st_mode & 0777) != 0) status = CLEARTTY_IO_ERROR;
            if (fs_close(fd) != 0) status = CLEARTTY_IO_ERROR;
            if (status == CLEARTTY_OK) {
                fs_replace_state_t state;
                if (fs_replace_durable(staging, expected->path.data, &state) != 0) status = CLEARTTY_IO_ERROR;
                *published = state != SALTS_FS_REPLACE_NOT_PUBLISHED;
            }
            if (!*published) (void)fs_unlink(staging);
        }
    }
#endif
    tstr_free(staging);
    return status;
}

cleartty_status native_config_replace(stl_allocator allocator, const cleartty_config_file *expected,
    vstr contents, bool *published) {
    *published = false;
    if (contents.len > CLEARTTY_CONFIG_MAX_SOURCE_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
#ifdef _WIN32
    char name[128];
    const int used = fmt(name, sizeof(name), "Local\\ClearTTY.Config.{}.{}.{}", expected->device,
        expected->object, expected->object_high);
    if (used < 0 || (size_t)used >= sizeof(name)) return CLEARTTY_INVALID_STATE;
    HANDLE mutex = CreateMutexA(NULL, FALSE, name);
    if (!mutex) return CLEARTTY_IO_ERROR;
    const DWORD acquired = WaitForSingleObject(mutex, 0);
    cleartty_status status = acquired == WAIT_TIMEOUT ? CLEARTTY_TIMEOUT : CLEARTTY_IO_ERROR;
    if (acquired == WAIT_OBJECT_0 || acquired == WAIT_ABANDONED) {
        status = replace_config(allocator, expected, contents, published);
        if (!ReleaseMutex(mutex) && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    }
    if (!CloseHandle(mutex) && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    return status;
#else
    const int locked = open(expected->path.data, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (locked < 0) return CLEARTTY_IO_ERROR;
    int acquired;
    do { acquired = flock(locked, LOCK_EX | LOCK_NB); } while (acquired < 0 && errno == EINTR);
    cleartty_status status = acquired == 0 ? replace_config(allocator, expected, contents, published)
        : errno == EWOULDBLOCK ? CLEARTTY_TIMEOUT : CLEARTTY_IO_ERROR;
    if (close(locked) != 0 && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    return status;
#endif
}
