#include "image_media_win32.h"
#include "../../common/owned_bytes_internal.h"
#include <windows.h>
#include <string.h>
#include <wchar.h>

enum { IMAGE_NATIVE_PATH_UNITS = 32768, IMAGE_READ_CHUNK = 1024 * 1024 };

static cleartty_status image_wide(stl_allocator allocator, vstr name, wchar_t **out, size_t *out_bytes) {
    *out = NULL;
    if (!vstr_is_valid(name) || name.len == 0u || name.len > CLEARTTY_IMAGE_MAX_NAME_BYTES ||
        memchr(name.data, 0, name.len) != NULL) return CLEARTTY_INVALID_DATA;
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data, (int)name.len, NULL, 0);
    if (units <= 0) return CLEARTTY_INVALID_DATA;
    void *storage = NULL; size_t bytes;
    cleartty_status status = array_allocate(allocator, (size_t)units+1u, sizeof(wchar_t), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    wchar_t *wide = storage;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name.data, (int)name.len, wide, units) != units) {
        allocator.deallocate(allocator.context, wide, bytes); return CLEARTTY_INVALID_DATA;
    }
    wide[units] = L'\0'; *out = wide; *out_bytes = bytes; return CLEARTTY_OK;
}
static bool image_separator(wchar_t c) { return c == L'\\' || c == L'/'; }
static bool image_device_component(const wchar_t *name, size_t length) {
    size_t base = 0u;
    while (base < length && name[base] != L'.') ++base;
    while (base != 0u && name[base - 1u] == L' ') --base;
    if (base == 3u && (CompareStringOrdinal(name, 3, L"CON", 3, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(name, 3, L"PRN", 3, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(name, 3, L"AUX", 3, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(name, 3, L"NUL", 3, TRUE) == CSTR_EQUAL)) return true;
    if (base == 4u && (CompareStringOrdinal(name, 3, L"COM", 3, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(name, 3, L"LPT", 3, TRUE) == CSTR_EQUAL)) {
        wchar_t digit = name[3];
        return (digit >= L'1' && digit <= L'9') || digit == 0x00b9 || digit == 0x00b2 || digit == 0x00b3;
    }
    return false;
}
static bool image_local_path(const wchar_t *path) {
    if (!(((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
        path[1] == L':' && image_separator(path[2]))) return false;
    for (size_t start = 3u, pos = 3u;; ++pos) {
        if (path[pos] == L':') return false; /* No alternate data streams. */
        if (path[pos] == 0 || image_separator(path[pos])) {
            size_t length = pos - start;
            bool dots = (length == 1u && path[start] == L'.') ||
                (length == 2u && path[start] == L'.' && path[start + 1u] == L'.');
            if (length != 0u && !dots && (image_device_component(path + start, length) ||
                path[pos - 1u] == L'.' || path[pos - 1u] == L' ')) return false;
            if (path[pos] == 0) return true;
            start = pos + 1u;
        }
    }
}
static cleartty_status image_final_path(stl_allocator allocator, HANDLE file, wchar_t **out, size_t *out_bytes) {
    *out = NULL;
    DWORD needed = GetFinalPathNameByHandleW(file, NULL, 0u, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (needed == 0u) return CLEARTTY_IO_ERROR;
    if (needed >= IMAGE_NATIVE_PATH_UNITS) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL; size_t bytes;
    cleartty_status status = array_allocate(allocator, (size_t)needed+1u, sizeof(wchar_t), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    wchar_t *path = storage;
    DWORD length = GetFinalPathNameByHandleW(file, path, needed + 1u, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length == 0u || length > needed) { allocator.deallocate(allocator.context, path, bytes); return CLEARTTY_IO_ERROR; }
    /* Only strip a namespace prefix supplied by the OS, never from input. */
    if (length < 7u || wcsncmp(path, L"\\\\?\\", 4u) != 0 || !image_local_path(path + 4u)) {
        allocator.deallocate(allocator.context, path, bytes); return CLEARTTY_INVALID_DATA;
    }
    *out = path; *out_bytes = bytes; return CLEARTTY_OK;
}
static cleartty_status image_temp_path(stl_allocator allocator, const wchar_t *file_path) {
    DWORD needed = GetTempPathW(0u, NULL);
    if (needed == 0u) return CLEARTTY_IO_ERROR;
    if (needed >= IMAGE_NATIVE_PATH_UNITS) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL; size_t temp_bytes, canonical_bytes = 0u;
    cleartty_status status = array_allocate(allocator, (size_t)needed+1u, sizeof(wchar_t), &storage, &temp_bytes);
    if (status != CLEARTTY_OK) return status;
    wchar_t *temp = storage, *canonical = NULL;
    DWORD count = GetTempPathW(needed + 1u, temp);
    HANDLE root = INVALID_HANDLE_VALUE;
    if (count == 0u || count > needed || !image_local_path(temp)) status = CLEARTTY_IO_ERROR;
    else {
        root = CreateFileW(temp, 0u, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (root == INVALID_HANDLE_VALUE) status = CLEARTTY_IO_ERROR;
        else status = image_final_path(allocator, root, &canonical, &canonical_bytes);
    }
    if (status == CLEARTTY_OK) {
        size_t length = wcslen(canonical), file_length = wcslen(file_path);
        while (length != 0u && image_separator(canonical[length - 1u])) --length;
        if (file_length <= length || !image_separator(file_path[length]) ||
            /* Both paths came from normalized handles. Require exact spelling
             * so case-sensitive Windows directories cannot spoof containment. */
            CompareStringOrdinal(canonical, (int)length, file_path, (int)length, FALSE) != CSTR_EQUAL ||
            wcsstr(file_path, L"tty-graphics-protocol") == NULL) status = CLEARTTY_INVALID_DATA;
    }
    if (root != INVALID_HANDLE_VALUE && !CloseHandle(root) && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    if (canonical != NULL) allocator.deallocate(allocator.context, canonical, canonical_bytes);
    allocator.deallocate(allocator.context, temp, temp_bytes); return status;
}
static cleartty_status image_read_disk(stl_allocator allocator, const wchar_t *path, const cleartty_image_source *source, cleartty_owned_bytes *out) {
    HANDLE metadata = INVALID_HANDLE_VALUE, file = INVALID_HANDLE_VALUE;
    wchar_t *canonical = NULL; size_t canonical_bytes = 0u;
    cleartty_owned_bytes data = {0};
    cleartty_status status = CLEARTTY_OK;
    WIN32_FILE_ATTRIBUTE_DATA attributes;
    FILE_STANDARD_INFO info;
    if (!image_local_path(path) || !GetFileAttributesExW(path, GetFileExInfoStandard, &attributes) ||
        (attributes.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE)) != 0u) return CLEARTTY_INVALID_DATA;
    /* Access zero is metadata-only, including when following a symlink. Data
     * access is requested only after regular-file and resolved-path admission. */
    metadata = CreateFileW(path, 0u, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (metadata == INVALID_HANDLE_VALUE) return CLEARTTY_IO_ERROR;
    if (GetFileType(metadata) != FILE_TYPE_DISK ||
        !GetFileInformationByHandleEx(metadata, FileStandardInfo, &info, sizeof(info)) || info.Directory)
        status = CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK) status = image_final_path(allocator, metadata, &canonical, &canonical_bytes);
    if (status == CLEARTTY_OK && source->medium == 't') status = image_temp_path(allocator, canonical);
    if (status == CLEARTTY_OK) {
        file = ReOpenFile(metadata, GENERIC_READ | (source->medium == 't' ? DELETE : 0u),
            FILE_SHARE_READ, FILE_FLAG_SEQUENTIAL_SCAN);
        if (file == INVALID_HANDLE_VALUE) status = CLEARTTY_IO_ERROR;
    }
    if (status == CLEARTTY_OK) {
        if (!GetFileInformationByHandleEx(file, FileStandardInfo, &info, sizeof(info))) {
            status = CLEARTTY_IO_ERROR; goto cleanup;
        }
        uint64_t total = (uint64_t)info.EndOfFile.QuadPart;
        uint64_t length = source->size != 0u ? source->size : source->expected_size != 0u ? source->expected_size :
            total >= source->offset ? total - source->offset : 0u;
        if (info.EndOfFile.QuadPart < 0 || source->offset > total || length > total - source->offset) status = CLEARTTY_INVALID_DATA;
        else if (length > CLEARTTY_IMAGE_MAX_SOURCE_BYTES) status = CLEARTTY_CAPACITY_EXCEEDED;
        else {
            LARGE_INTEGER position; position.QuadPart = source->offset;
            if (!SetFilePointerEx(file, position, NULL, FILE_BEGIN)) status = CLEARTTY_IO_ERROR;
            else {
                status = owned_bytes_allocate(allocator,(size_t)length,CLEARTTY_IMAGE_MAX_SOURCE_BYTES,&data);
                for (size_t offset = 0u; status == CLEARTTY_OK && offset < length;) {
                    size_t remaining = (size_t)length - offset;
                    DWORD count, chunk = (DWORD)(remaining < IMAGE_READ_CHUNK ? remaining : IMAGE_READ_CHUNK);
                    if (!ReadFile(file, (char *)data.bytes.data + offset, chunk, &count, NULL) || count == 0u) status = CLEARTTY_IO_ERROR;
                    else offset += count;
                }
            }
        }
    }
    if (status == CLEARTTY_OK && source->medium == 't') {
        FILE_DISPOSITION_INFO disposition = {TRUE};
        if (!SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition))) status = CLEARTTY_IO_ERROR;
    }
cleanup:
    if (file != INVALID_HANDLE_VALUE && !CloseHandle(file) && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    if (!CloseHandle(metadata) && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    if (canonical != NULL) allocator.deallocate(allocator.context, canonical, canonical_bytes);
    if (status == CLEARTTY_OK) *out = data;
    else cleartty_owned_bytes_destroy(&data);
    return status;
}
static cleartty_status image_read_mapping(stl_allocator allocator, const wchar_t *name, const cleartty_image_source *source, cleartty_owned_bytes *out) {
    uint32_t length = source->size != 0u ? source->size : source->expected_size;
    if (length == 0u) return CLEARTTY_INVALID_DATA;
    if (length > CLEARTTY_IMAGE_MAX_SOURCE_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
    if (mapping == NULL) return CLEARTTY_IO_ERROR;
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    uint32_t aligned = source->offset - source->offset % system.dwAllocationGranularity;
    size_t prefix = source->offset - aligned;
    /* At most18MiB plus one allocation-granularity prefix. No whole-view map. */
    const uint8_t *view = MapViewOfFile(mapping, FILE_MAP_READ, 0u, aligned, prefix + length);
    cleartty_owned_bytes data = {0};
    cleartty_status status = view == NULL ? CLEARTTY_IO_ERROR : CLEARTTY_OK;
    if (status == CLEARTTY_OK) {
        status = cleartty_owned_bytes_copy(allocator,vstr_from_buf((const char *)view+prefix,length),CLEARTTY_IMAGE_MAX_SOURCE_BYTES,&data);
    }
    if (view != NULL && !UnmapViewOfFile(view) && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    if (!CloseHandle(mapping) && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    if (status == CLEARTTY_OK) *out = data;
    else cleartty_owned_bytes_destroy(&data);
    return status;
}
cleartty_status win32_read_image_source(stl_allocator allocator, void *context, const cleartty_image_source *source, cleartty_owned_bytes *out) {
    (void)context;
    if (source == NULL || out == NULL || !allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    if (source->medium != 'f' && source->medium != 't' && source->medium != 's') return CLEARTTY_INVALID_ARGUMENT;
    wchar_t *name; size_t name_bytes;
    cleartty_status status = image_wide(allocator, source->name, &name, &name_bytes);
    if (status != CLEARTTY_OK) return status;
    cleartty_owned_bytes data = {0};
    status = source->medium == 's' ? image_read_mapping(allocator,name, source, &data) : image_read_disk(allocator, name, source, &data);
    allocator.deallocate(allocator.context, name, name_bytes);
    if (status == CLEARTTY_OK) *out = data;
    return status;
}
