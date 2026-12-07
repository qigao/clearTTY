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
#include "posix/file_posix_internal.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/file.h>
#include <unistd.h>
#endif

static gty_status read_source(stl_allocator allocator, const char *path,
    size_t max_bytes, gty_config_file *out) {
#ifdef _WIN32
    gty_win32_source source = {0};
    const gty_status status = gty_win32_read_source(allocator, path, max_bytes, &source);
    if (status == GTY_OK) *out = (gty_config_file){source.path, source.text,
        source.device, source.object, source.object_high, source.allocator};
    return status;
#else
    char *canonical = realpath(path, NULL);
    if (canonical == NULL) return errno == ENOMEM ? GTY_OUT_OF_MEMORY : GTY_IO_ERROR;
    gty_owned_bytes filename = {0}, bytes = {0};
    struct stat info;
    gty_status status = gty_owned_bytes_copy(allocator, vstr_from_cstr(canonical),
        GTY_CONFIG_MAX_PATH_BYTES, &filename);
    free(canonical);
    if (status == GTY_OK) status = gty_posix_read_file(allocator, filename.bytes.data,
        max_bytes, &bytes, &info);
    if (status == GTY_OK) *out = (gty_config_file){filename.bytes, bytes.bytes,
        (uint64_t)info.st_dev, (uint64_t)info.st_ino, 0, allocator};
    else gty_owned_bytes_destroy(&filename);
    return status;
#endif
}

gty_status gty_native_config_read(void *context, vstr parent, vstr name,
    size_t max_bytes, gty_config_file *out) {
    const stl_allocator allocator = *(const stl_allocator *)context;
    gty_owned_bytes path = {0};
    gty_status status = gty_config_path_admit(name);
    if (status == GTY_OK) status = parent.len != 0 ? gty_config_owned_path(allocator, name, parent, &path)
        : gty_owned_bytes_copy(allocator, name, GTY_CONFIG_MAX_PATH_BYTES, &path);
    if (status == GTY_OK) status = read_source(allocator, path.bytes.data, max_bytes, out);
    gty_owned_bytes_destroy(&path);
    return status;
}

static gty_status replace_config(stl_allocator allocator, const gty_config_file *expected,
    vstr contents, bool *published) {
    gty_config_file latest = {0};
    gty_status status = read_source(allocator, expected->path.data, GTY_CONFIG_MAX_SOURCE_BYTES, &latest);
    if (status != GTY_OK) return status;
    bool same = latest.device == expected->device && latest.object == expected->object &&
        latest.object_high == expected->object_high && vstr_eq(latest.text, expected->text);
    gty_config_file_destroy(&latest);
    if (!same) return GTY_INVALID_STATE;

    tstr staging = tstr_new_len(expected->path.data, expected->path.len);
    if (staging == NULL) return GTY_OUT_OF_MEMORY;
#ifdef _WIN32
    tstr named = tstr_append_format(staging, ".cleartty-{}-{}.tmp", GetCurrentProcessId(), GetTickCount64());
    if (named == NULL) status = GTY_OUT_OF_MEMORY;
    else {
        staging = named;
        gty_win32_publication result;
        status = gty_win32_replace_file(allocator, expected->path, vstr_from_cstr(staging),
            contents, GTY_CONFIG_MAX_SOURCE_BYTES, &result);
        *published = result.state != SALTS_FS_REPLACE_NOT_PUBLISHED;
    }
#else
    struct stat mode;
    if (stat(expected->path.data, &mode) != 0) status = GTY_IO_ERROR;
    else if ((uint64_t)mode.st_dev != expected->device || (uint64_t)mode.st_ino != expected->object)
        status = GTY_INVALID_STATE;
    else if (!tstr_append(&staging, vstr_from_cstr(".cleartty-XXXXXX"))) status = GTY_OUT_OF_MEMORY;
    else {
        int fd = mkstemp(staging);
        if (fd < 0) status = GTY_IO_ERROR;
        else {
            size_t offset = 0;
            while (offset < contents.len && status == GTY_OK) {
                ssize_t count = write(fd, contents.data + offset, contents.len - offset);
                if (count < 0 && errno == EINTR) continue;
                if (count <= 0) status = GTY_IO_ERROR;
                else offset += (size_t)count;
            }
            if (status == GTY_OK && fchmod(fd, mode.st_mode & 0777) != 0) status = GTY_IO_ERROR;
            if (close(fd) != 0) status = GTY_IO_ERROR;
            if (status == GTY_OK) {
                fs_replace_state_t state;
                if (fs_replace_durable(staging, expected->path.data, &state) != 0) status = GTY_IO_ERROR;
                *published = state != SALTS_FS_REPLACE_NOT_PUBLISHED;
            }
            if (!*published) (void)unlink(staging);
        }
    }
#endif
    tstr_free(staging);
    return status;
}

gty_status gty_native_config_replace(stl_allocator allocator, const gty_config_file *expected,
    vstr contents, bool *published) {
    *published = false;
    if (contents.len > GTY_CONFIG_MAX_SOURCE_BYTES) return GTY_CAPACITY_EXCEEDED;
#ifdef _WIN32
    char name[128];
    const int used = fmt(name, sizeof(name), "Local\\ClearTTY.Config.{}.{}.{}", expected->device,
        expected->object, expected->object_high);
    if (used < 0 || (size_t)used >= sizeof(name)) return GTY_INVALID_STATE;
    HANDLE mutex = CreateMutexA(NULL, FALSE, name);
    if (!mutex) return GTY_IO_ERROR;
    const DWORD acquired = WaitForSingleObject(mutex, 0);
    gty_status status = acquired == WAIT_TIMEOUT ? GTY_TIMEOUT : GTY_IO_ERROR;
    if (acquired == WAIT_OBJECT_0 || acquired == WAIT_ABANDONED) {
        status = replace_config(allocator, expected, contents, published);
        if (!ReleaseMutex(mutex) && status == GTY_OK) status = GTY_IO_ERROR;
    }
    if (!CloseHandle(mutex) && status == GTY_OK) status = GTY_IO_ERROR;
    return status;
#else
    const int locked = open(expected->path.data, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (locked < 0) return GTY_IO_ERROR;
    int acquired;
    do { acquired = flock(locked, LOCK_EX | LOCK_NB); } while (acquired < 0 && errno == EINTR);
    gty_status status = acquired == 0 ? replace_config(allocator, expected, contents, published)
        : errno == EWOULDBLOCK ? GTY_TIMEOUT : GTY_IO_ERROR;
    if (close(locked) != 0 && status == GTY_OK) status = GTY_IO_ERROR;
    return status;
#endif
}
