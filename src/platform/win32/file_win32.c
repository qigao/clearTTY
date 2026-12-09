#include "file_win32.h"
#include "../../common/owned_bytes_internal.h"
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <ktmw32.h>

enum { FILE_MAX_SECURITY_BYTES = 1024*1024, FILE_MAX_PATH_UNITS = 32767 };

cleartty_status win32_full_path(stl_allocator allocator, vstr path, wchar_t **out, size_t *out_bytes, size_t *out_parent, uint32_t *native_error) {
    if (!vstr_is_valid(path) || path.len == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (path.len > 131072u) return CLEARTTY_CAPACITY_EXCEEDED;
    if (memchr(path.data, 0, path.len) != NULL) return CLEARTTY_INVALID_DATA;
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data, (int)path.len, NULL, 0);
    if (units <= 0) return CLEARTTY_INVALID_DATA;
    if (units >= FILE_MAX_PATH_UNITS) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL; size_t wide_bytes;
    cleartty_status status = array_allocate(allocator, (size_t)units+1u, sizeof(wchar_t), &storage, &wide_bytes);
    if (status != CLEARTTY_OK) return status;
    wchar_t *wide = storage;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data, (int)path.len, wide, units) != units) { allocator.deallocate(allocator.context, wide, wide_bytes); return CLEARTTY_INVALID_DATA; }
    wide[units] = L'\0';
    DWORD count = GetFullPathNameW(wide, 0u, NULL, NULL);
    if (count == 0u || count > FILE_MAX_PATH_UNITS) {
        if (count == 0u) *native_error = GetLastError();
        allocator.deallocate(allocator.context, wide, wide_bytes); return count == 0u ? CLEARTTY_IO_ERROR : CLEARTTY_CAPACITY_EXCEEDED;
    }
    storage = NULL; size_t full_bytes;
    status = array_allocate(allocator, count, sizeof(wchar_t), &storage, &full_bytes);
    if (status != CLEARTTY_OK) { allocator.deallocate(allocator.context, wide, wide_bytes); return status; }
    wchar_t *full = storage;
    DWORD length = GetFullPathNameW(wide, count, full, NULL);
    if (length == 0u) *native_error = GetLastError();
    allocator.deallocate(allocator.context, wide, wide_bytes);
    if (length == 0u || length >= count) { allocator.deallocate(allocator.context, full, full_bytes); return CLEARTTY_IO_ERROR; }
    size_t parent = 0u;
    for (size_t i = 0u; i < length; ++i) {
        if (full[i] == L'/') full[i] = L'\\';
        if (full[i] == L'\\') parent = i+1u;
        /* No alternate data streams/device namespace or ambiguous Win32 names. */
        if (full[i] < 0x20 || (full[i] == L':' && i != 1u)) { allocator.deallocate(allocator.context, full, full_bytes); return CLEARTTY_INVALID_DATA; }
    }
    if (parent == 0u || parent == length || full[length-1u] == L'.' || full[length-1u] == L' ' ||
        (length >= 4u && full[0] == L'\\' && full[1] == L'\\' && (full[2] == L'?' || full[2] == L'.'))) { allocator.deallocate(allocator.context, full, full_bytes); return CLEARTTY_INVALID_DATA; }
    const wchar_t *leaf = full+parent; size_t base = wcscspn(leaf, L".");
    bool device = (base == 3u && (CompareStringOrdinal(leaf, 3, L"CON", 3, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(leaf, 3, L"PRN", 3, TRUE) == CSTR_EQUAL || CompareStringOrdinal(leaf, 3, L"AUX", 3, TRUE) == CSTR_EQUAL ||
        CompareStringOrdinal(leaf, 3, L"NUL", 3, TRUE) == CSTR_EQUAL)) ||
        (base == 4u && (CompareStringOrdinal(leaf, 3, L"COM", 3, TRUE) == CSTR_EQUAL || CompareStringOrdinal(leaf, 3, L"LPT", 3, TRUE) == CSTR_EQUAL) &&
         ((leaf[3] >= L'1' && leaf[3] <= L'9') || leaf[3] == 0xb9 || leaf[3] == 0xb2 || leaf[3] == 0xb3));
    if (device) { allocator.deallocate(allocator.context, full, full_bytes); return CLEARTTY_INVALID_DATA; }
    *out = full; *out_bytes = full_bytes; *out_parent = parent; return CLEARTTY_OK;
}

static cleartty_status security_read(stl_allocator allocator, HANDLE file, PSECURITY_DESCRIPTOR *out, size_t *out_bytes, uint32_t *native_error) {
    const SECURITY_INFORMATION fields = OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
    DWORD count = 0u;
    if (GetKernelObjectSecurity(file, fields, NULL, 0u, &count)) { *native_error = ERROR_INVALID_DATA; return CLEARTTY_IO_ERROR; }
    DWORD error = GetLastError();
    if (error != ERROR_INSUFFICIENT_BUFFER) { *native_error = error; return CLEARTTY_IO_ERROR; }
    if (count == 0u || count > FILE_MAX_SECURITY_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL; size_t descriptor_bytes;
    cleartty_status status = array_allocate(allocator, count, 1u, &storage, &descriptor_bytes);
    if (status != CLEARTTY_OK) return status;
    PSECURITY_DESCRIPTOR descriptor = storage;
    if (!GetKernelObjectSecurity(file, fields, descriptor, count, &count)) { *native_error = GetLastError(); allocator.deallocate(allocator.context, descriptor, descriptor_bytes); return CLEARTTY_IO_ERROR; }
    *out = descriptor; *out_bytes = descriptor_bytes; return CLEARTTY_OK;
}
static bool security_equal(PSECURITY_DESCRIPTOR a, PSECURITY_DESCRIPTOR b) {
    PSID ao, bo, ag, bg; PACL aa, ba; BOOL ignored, ap, bp;
    SECURITY_DESCRIPTOR_CONTROL ac, bc; DWORD revision;
    if (!GetSecurityDescriptorOwner(a, &ao, &ignored) || !GetSecurityDescriptorOwner(b, &bo, &ignored) ||
        !GetSecurityDescriptorGroup(a, &ag, &ignored) || !GetSecurityDescriptorGroup(b, &bg, &ignored) ||
        !GetSecurityDescriptorDacl(a, &ap, &aa, &ignored) || !GetSecurityDescriptorDacl(b, &bp, &ba, &ignored) ||
        !GetSecurityDescriptorControl(a, &ac, &revision) || !GetSecurityDescriptorControl(b, &bc, &revision)) return false;
    if (ao == NULL || bo == NULL || ag == NULL || bg == NULL || !EqualSid(ao, bo) || !EqualSid(ag, bg) || ap != bp ||
        ((ac ^ bc) & SE_DACL_PROTECTED) != 0u || (aa == NULL) != (ba == NULL)) return false;
    return aa == NULL || (aa->AclSize == ba->AclSize && memcmp(aa, ba, aa->AclSize) == 0);
}

struct win32_checkpoint {
    stl_allocator allocator;
    HANDLE transaction;
    bool active;
    win32_checkpoint_result result;
};
static void checkpoint_release_handle(HANDLE handle) {
    /* No pending IO, no shared authority and no HANDLE_FLAG_PROTECT_FROM_CLOSE.
     * A failure here is invalid ownership, not a recoverable storage operation. */
    if (!CloseHandle(handle)) abort();
}
void win32_checkpoint_destroy(win32_checkpoint *checkpoint) {
    if (checkpoint == NULL) return;
    if (checkpoint->active) abort();
    checkpoint_release_handle(checkpoint->transaction);
    stl_allocator allocator = checkpoint->allocator;
    allocator.deallocate(allocator.context, checkpoint, sizeof(*checkpoint));
}
cleartty_status win32_checkpoint_abort(win32_checkpoint *checkpoint,
    win32_checkpoint_result *result) {
    if (checkpoint == NULL || result == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!checkpoint->active) return CLEARTTY_INVALID_STATE;
    checkpoint->active = false;
    if (!RollbackTransaction(checkpoint->transaction)) {
        checkpoint->result.native_error = GetLastError();
        *result = checkpoint->result; return CLEARTTY_IO_ERROR;
    }
    *result = checkpoint->result; return CLEARTTY_OK;
}
cleartty_status win32_checkpoint_commit(win32_checkpoint *checkpoint,
    win32_checkpoint_result *result) {
    if (checkpoint == NULL || result == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!checkpoint->active) return CLEARTTY_INVALID_STATE;
    checkpoint->active = false;
    if (!CommitTransaction(checkpoint->transaction)) {
        checkpoint->result.native_error = GetLastError();
        checkpoint->result.state = SALTS_FS_REPLACE_DURABILITY_UNKNOWN;
        DWORD outcome = 0u;
        if (GetTransactionInformation(checkpoint->transaction, &outcome, NULL, NULL, NULL, 0u, NULL)) {
            if (outcome == TransactionOutcomeAborted) checkpoint->result.state = SALTS_FS_REPLACE_NOT_PUBLISHED;
            else if (outcome == TransactionOutcomeUndetermined && RollbackTransaction(checkpoint->transaction))
                checkpoint->result.state = SALTS_FS_REPLACE_NOT_PUBLISHED;
        }
        *result = checkpoint->result; return CLEARTTY_IO_ERROR;
    }
    checkpoint->result.state = SALTS_FS_REPLACE_PUBLISHED_DURABLE;
    *result = checkpoint->result; return CLEARTTY_OK;
}
cleartty_status win32_checkpoint_prepare(stl_allocator allocator, vstr path, vstr contents, size_t max_bytes,
    win32_checkpoint_validator validator, void *context,
    win32_checkpoint **out, win32_checkpoint_result *result) {
    if (result == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *result = (win32_checkpoint_result){SALTS_FS_REPLACE_NOT_PUBLISHED, 0u};
    if (!allocator_valid(allocator) || out == NULL || validator == NULL || !vstr_is_valid(contents) || max_bytes == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (*out != NULL) return CLEARTTY_INVALID_STATE;
    if (contents.len > max_bytes) return CLEARTTY_CAPACITY_EXCEEDED;
    wchar_t *target = NULL; size_t parent = 0u, target_bytes = 0u;
    cleartty_status status = win32_full_path(allocator, path, &target, &target_bytes, &parent, &result->native_error);
    if (status != CLEARTTY_OK) return status;
    void *owner = NULL; size_t owner_bytes;
    status = array_allocate(allocator, 1u, sizeof(win32_checkpoint), &owner, &owner_bytes);
    if (status != CLEARTTY_OK) { allocator.deallocate(allocator.context, target, target_bytes); return status; }
    win32_checkpoint *checkpoint = owner; checkpoint->allocator = allocator;
    checkpoint->transaction = CreateTransaction(NULL, NULL, 0u, 0u, 0u, 0u, L"ClearTTY checkpoint");
    if (checkpoint->transaction == INVALID_HANDLE_VALUE) {
        result->native_error = GetLastError(); allocator.deallocate(allocator.context, target, target_bytes);
        allocator.deallocate(allocator.context, checkpoint, owner_bytes); return CLEARTTY_IO_ERROR;
    }
    checkpoint->active = true;
    HANDLE file = CreateFileTransactedW(target, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ,
        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL, checkpoint->transaction, NULL, NULL);
    DWORD opened = GetLastError(); allocator.deallocate(allocator.context, target, target_bytes);
    cleartty_owned_bytes previous={0};
    if (file == INVALID_HANDLE_VALUE) { result->native_error = opened; status = CLEARTTY_IO_ERROR; goto cleanup; }
    FILE_ATTRIBUTE_TAG_INFO attributes;
    if (GetFileType(file) != FILE_TYPE_DISK || !GetFileInformationByHandleEx(file, FileAttributeTagInfo, &attributes, sizeof(attributes))) {
        result->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup;
    }
    if ((attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0u) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
    if (opened == ERROR_ALREADY_EXISTS) {
        LARGE_INTEGER length;
        if (!GetFileSizeEx(file, &length)) { result->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
        if (length.QuadPart < 0 || (uint64_t)length.QuadPart > max_bytes || (uint64_t)length.QuadPart >= SIZE_MAX) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
        size_t size = (size_t)length.QuadPart, offset = 0u;
        status=owned_bytes_allocate(allocator,size,max_bytes,&previous);
        if (status!=CLEARTTY_OK) goto cleanup;
        while (offset < size) {
            DWORD read = 0u, chunk = (DWORD)(size-offset > 1024u*1024u ? 1024u*1024u : size-offset);
            if (!ReadFile(file,(char *)previous.bytes.data+offset, chunk, &read, NULL)) { result->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
            if (read == 0u) { status = CLEARTTY_IO_ERROR; goto cleanup; }
            offset += read;
        }
        status = validator(context,previous.bytes); if (status != CLEARTTY_OK) goto cleanup;
    }
    LARGE_INTEGER start = {0};
    if (!SetFilePointerEx(file, start, NULL, FILE_BEGIN)) { result->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
    size_t offset = 0u;
    while (offset < contents.len) {
        DWORD written = 0u, chunk = (DWORD)(contents.len-offset > 1024u*1024u ? 1024u*1024u : contents.len-offset);
        if (!WriteFile(file, contents.data+offset, chunk, &written, NULL)) { result->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
        if (written == 0u) { result->native_error = ERROR_WRITE_FAULT; status = CLEARTTY_IO_ERROR; goto cleanup; }
        offset += written;
    }
    if (!SetEndOfFile(file)) { result->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
cleanup:
    cleartty_owned_bytes_destroy(&previous);
    if (file != INVALID_HANDLE_VALUE) checkpoint_release_handle(file);
    if (status == CLEARTTY_OK) { checkpoint->result = *result; *out = checkpoint; return CLEARTTY_OK; }
    win32_checkpoint_result aborted;
    cleartty_status abort_status = win32_checkpoint_abort(checkpoint, &aborted);
    if (abort_status != CLEARTTY_OK && result->native_error == 0u) result->native_error = aborted.native_error;
    win32_checkpoint_destroy(checkpoint); return status;
}

cleartty_status win32_replace_file(stl_allocator allocator, vstr path, vstr staging, vstr contents,
    size_t max_bytes, win32_publication *out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = (win32_publication){SALTS_FS_REPLACE_NOT_PUBLISHED, false, 0u};
    if (!allocator_valid(allocator) || !vstr_is_valid(contents) || max_bytes == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (contents.len > max_bytes) return CLEARTTY_CAPACITY_EXCEEDED;
    wchar_t *target = NULL, *stage = NULL; size_t parent = 0u, stage_parent = 0u;
    size_t target_bytes = 0u, stage_bytes = 0u, security_bytes = 0u, stage_security_bytes = 0u;
    HANDLE existing = INVALID_HANDLE_VALUE, created = INVALID_HANDLE_VALUE;
    PSECURITY_DESCRIPTOR security = NULL, stage_security = NULL;
    cleartty_status status = win32_full_path(allocator, path, &target, &target_bytes, &parent, &out->native_error);
    if (status == CLEARTTY_OK) status = win32_full_path(allocator, staging, &stage, &stage_bytes, &stage_parent, &out->native_error);
    if (status != CLEARTTY_OK) goto cleanup;
    if (parent != stage_parent || CompareStringOrdinal(target, (int)parent, stage, (int)parent, TRUE) != CSTR_EQUAL ||
        CompareStringOrdinal(target, -1, stage, -1, TRUE) == CSTR_EQUAL) { status = CLEARTTY_INVALID_ARGUMENT; goto cleanup; }
    existing = CreateFileW(target, READ_CONTROL | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE,
        NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    bool replace = existing != INVALID_HANDLE_VALUE;
    if (!replace && GetLastError() != ERROR_FILE_NOT_FOUND) { out->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
    if (replace) {
        FILE_ATTRIBUTE_TAG_INFO attributes;
        if (GetFileType(existing) != FILE_TYPE_DISK || !GetFileInformationByHandleEx(existing, FileAttributeTagInfo, &attributes, sizeof(attributes)) ||
            (attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0u) { out->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
        status = security_read(allocator, existing, &security, &security_bytes, &out->native_error); if (status != CLEARTTY_OK) goto cleanup;
    }
    SECURITY_ATTRIBUTES attributes = {sizeof(attributes), security, FALSE};
    created = CreateFileW(stage, GENERIC_WRITE | READ_CONTROL, 0u, security != NULL ? &attributes : NULL,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (created == INVALID_HANDLE_VALUE) { out->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
    out->staging_owned = true;
    if (GetFileType(created) != FILE_TYPE_DISK) { status = CLEARTTY_IO_ERROR; goto cleanup; }
    if (security != NULL) {
        status = security_read(allocator, created, &stage_security, &stage_security_bytes, &out->native_error); if (status != CLEARTTY_OK) goto cleanup;
        if (!security_equal(security, stage_security)) { out->native_error = ERROR_INVALID_SECURITY_DESCR; status = CLEARTTY_IO_ERROR; goto cleanup; }
    }
    size_t offset = 0u;
    while (offset < contents.len) {
        size_t remaining = contents.len-offset; DWORD written = 0u;
        DWORD chunk = (DWORD)(remaining > 1024u*1024u ? 1024u*1024u : remaining);
        if (!WriteFile(created, contents.data+offset, chunk, &written, NULL)) { out->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
        if (written == 0u) { out->native_error = ERROR_WRITE_FAULT; status = CLEARTTY_IO_ERROR; goto cleanup; }
        offset += written;
    }
    if (!FlushFileBuffers(created)) { out->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
    if (!CloseHandle(created)) { out->native_error = GetLastError(); created = INVALID_HANDLE_VALUE; status = CLEARTTY_IO_ERROR; goto cleanup; }
    created = INVALID_HANDLE_VALUE;
    if (existing != INVALID_HANDLE_VALUE) {
        if (!CloseHandle(existing)) { out->native_error = GetLastError(); existing = INVALID_HANDLE_VALUE; status = CLEARTTY_IO_ERROR; goto cleanup; }
        existing = INVALID_HANDLE_VALUE;
    }
    if (!MoveFileExW(stage, target, MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0u))) { out->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; goto cleanup; }
    out->staging_owned = false;
    out->state = SALTS_FS_REPLACE_PUBLISHED_DURABLE;
cleanup:
    if (created != INVALID_HANDLE_VALUE && !CloseHandle(created)) { if (out->native_error == 0u) out->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; }
    if (existing != INVALID_HANDLE_VALUE && !CloseHandle(existing)) { if (out->native_error == 0u) out->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; }
    if (out->staging_owned && out->state == SALTS_FS_REPLACE_NOT_PUBLISHED) {
        if (DeleteFileW(stage)) out->staging_owned = false;
        else { if (out->native_error == 0u) out->native_error = GetLastError(); status = CLEARTTY_IO_ERROR; }
    }
    if (target != NULL) allocator.deallocate(allocator.context, target, target_bytes);
    if (stage != NULL) allocator.deallocate(allocator.context, stage, stage_bytes);
    if (security != NULL) allocator.deallocate(allocator.context, security, security_bytes);
    if (stage_security != NULL) allocator.deallocate(allocator.context, stage_security, stage_security_bytes);
    return status;
}

static cleartty_status win32_read_file_impl(stl_allocator allocator, const char *path, size_t max_bytes,
    vstr *out,win32_source *source) {
    if (!allocator_valid(allocator) || path == NULL || path[0] == '\0' || max_bytes == 0u || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (out->data != NULL || out->len != 0u) return CLEARTTY_INVALID_STATE;
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (units <= 0) return CLEARTTY_INVALID_DATA;
    if (units > FILE_MAX_PATH_UNITS+1) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL; size_t wide_bytes;
    cleartty_status status = array_allocate(allocator, (size_t)units, sizeof(wchar_t), &storage, &wide_bytes);
    if (status != CLEARTTY_OK) return status;
    wchar_t *wide = storage;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, units) != units) {
        allocator.deallocate(allocator.context, wide, wide_bytes); return CLEARTTY_INVALID_DATA;
    }
    HANDLE file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    allocator.deallocate(allocator.context, wide, wide_bytes);
    if (file == INVALID_HANDLE_VALUE) return CLEARTTY_IO_ERROR;
    LARGE_INTEGER size;
    FILE_ID_INFO info = {0};
    char *bytes = NULL; size_t length = 0u,allocated_bytes = 0u;
    status = CLEARTTY_OK;
    if (GetFileType(file) != FILE_TYPE_DISK || !GetFileSizeEx(file, &size)) status = CLEARTTY_IO_ERROR;
    else if (size.QuadPart < 0) status = CLEARTTY_INVALID_DATA;
    else if ((uint64_t)size.QuadPart > max_bytes || (uint64_t)size.QuadPart >= SIZE_MAX) status = CLEARTTY_CAPACITY_EXCEEDED;
    else if (source != NULL && !GetFileInformationByHandleEx(file, FileIdInfo, &info, sizeof(info))) status = CLEARTTY_DEPENDENCY_ERROR;
    else {
        length = (size_t)size.QuadPart; size_t offset = 0u;
        void *payload = NULL;
        status = array_allocate(allocator,length+1u,1u,&payload,&allocated_bytes);
        if (status == CLEARTTY_OK) bytes = payload;
        while (status == CLEARTTY_OK && offset < length) {
            size_t remaining = length - offset;
            DWORD count, chunk = (DWORD)(remaining > 1024u * 1024u ? 1024u * 1024u : remaining);
            if (!ReadFile(file, bytes + offset, chunk, &count, NULL) || count == 0u) status = CLEARTTY_IO_ERROR;
            else offset += count;
        }
        if (status == CLEARTTY_OK) {
            char extra; DWORD count;
            if (!ReadFile(file, &extra, 1u, &count, NULL) || count != 0u) status = CLEARTTY_IO_ERROR;
        }
    }
    if (!CloseHandle(file) && status == CLEARTTY_OK) status = CLEARTTY_IO_ERROR;
    if (status == CLEARTTY_OK) {
        *out = vstr_from_buf(bytes,length);
        if (source != NULL) {
            source->device = info.VolumeSerialNumber;
            memcpy(&source->object, info.FileId.Identifier, sizeof(source->object));
            memcpy(&source->object_high, info.FileId.Identifier + sizeof(source->object), sizeof(source->object_high));
        }
    }
    else if (bytes != NULL) allocator.deallocate(allocator.context,bytes,allocated_bytes);
    return status;
}

cleartty_status win32_read_file(stl_allocator allocator,const char *path,size_t max_bytes,win32_file *out) {
    if (!allocator_valid(allocator) || out == NULL || path == NULL || path[0] == '\0' || max_bytes == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (out->bytes.data != NULL || out->bytes.len != 0u || out->allocator.context != NULL ||
        out->allocator.allocate != NULL || out->allocator.deallocate != NULL) return CLEARTTY_INVALID_STATE;
    vstr bytes = {0};
    cleartty_status status = win32_read_file_impl(allocator,path,max_bytes,&bytes,NULL);
    if (status == CLEARTTY_OK) *out = (win32_file){bytes,allocator};
    return status;
}

void win32_file_destroy(win32_file *file) {
    if (file->bytes.data != NULL)
        file->allocator.deallocate(file->allocator.context,(void *)file->bytes.data,file->bytes.len+1u);
    *file = (win32_file){0};
}

cleartty_status win32_read_source(stl_allocator allocator, const char *path, size_t max_bytes, win32_source *out) {
    if (!allocator_valid(allocator) || path == NULL || path[0] == '\0' || max_bytes == 0u || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (out->path.data != NULL || out->path.len != 0u || out->text.data != NULL || out->text.len != 0u ||
        out->device != 0u || out->object != 0u || out->object_high != 0u || out->allocator.context != NULL ||
        out->allocator.allocate != NULL || out->allocator.deallocate != NULL)
        return CLEARTTY_INVALID_STATE;
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (units <= 0) return CLEARTTY_INVALID_DATA;
    if (units > FILE_MAX_PATH_UNITS+1) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL; size_t wide_bytes, full_bytes = 0u;
    cleartty_status status = array_allocate(allocator, (size_t)units, sizeof(wchar_t), &storage, &wide_bytes);
    if (status != CLEARTTY_OK) return status;
    wchar_t *wide = storage, *full = NULL;
    char *canonical = NULL; size_t canonical_bytes = 0u;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, units) != units) {
        status = CLEARTTY_INVALID_DATA; goto cleanup;
    }
    DWORD needed = GetFullPathNameW(wide, 0u, NULL, NULL);
    if (needed == 0u) { status = CLEARTTY_DEPENDENCY_ERROR; goto cleanup; }
    if (needed > FILE_MAX_PATH_UNITS+1u) { status = CLEARTTY_CAPACITY_EXCEEDED; goto cleanup; }
    storage = NULL;
    status = array_allocate(allocator, needed, sizeof(wchar_t), &storage, &full_bytes);
    if (status != CLEARTTY_OK) goto cleanup;
    full = storage;
    DWORD length = GetFullPathNameW(wide, needed, full, NULL);
    if (length == 0u || length >= needed) { status = CLEARTTY_DEPENDENCY_ERROR; goto cleanup; }
    int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, full, -1, NULL, 0, NULL, NULL);
    if (bytes <= 0) { status = CLEARTTY_INVALID_DATA; goto cleanup; }
    storage = NULL;
    status = array_allocate(allocator,(size_t)bytes,1u,&storage,&canonical_bytes);
    if (status != CLEARTTY_OK) goto cleanup;
    canonical = storage;
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, full, -1, canonical, bytes, NULL, NULL) != bytes) {
        status = CLEARTTY_INVALID_DATA; goto cleanup;
    }
    win32_source candidate = {.allocator=allocator};
    status = win32_read_file_impl(allocator, canonical, max_bytes, &candidate.text,&candidate);
    if (status == CLEARTTY_OK) { candidate.path = vstr_from_buf(canonical,canonical_bytes-1u); canonical = NULL; *out = candidate; }
cleanup:
    if (canonical != NULL) allocator.deallocate(allocator.context,canonical,canonical_bytes);
    if (full != NULL) allocator.deallocate(allocator.context, full, full_bytes);
    allocator.deallocate(allocator.context, wide, wide_bytes); return status;
}

void win32_source_destroy(win32_source *source) {
    if (source->text.data != NULL) source->allocator.deallocate(source->allocator.context,(void *)source->text.data,source->text.len+1u);
    if (source->path.data != NULL) source->allocator.deallocate(source->allocator.context,(void *)source->path.data,source->path.len+1u);
    *source = (win32_source){0};
}
