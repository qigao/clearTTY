#include <cleartty/file_watch.h>
#include "file_win32.h"
#include "../../common/allocation_internal.h"
#include <windows.h>
#include <string.h>
#include <wchar.h>

typedef struct watch_directory { wchar_t *path; size_t units, bytes; HANDLE handle; } watch_directory;
typedef struct watch_file {
    vstr request;
    size_t maximum;
    win32_source current, next;
} watch_file;
struct cleartty_file_watch {
    stl_allocator allocator;
    watch_directory *directories;
    watch_file *files;
    size_t count, directory_count, directory_limit, maximum;
    size_t owner_bytes, directory_bytes, file_bytes;
    cleartty_status status;
    bool active;
};
static void watch_source_clear(win32_source *source) {
    win32_source_destroy(source);
}
static void watch_request_clear(stl_allocator allocator,watch_file *file) {
    if (file->request.data != NULL) allocator.deallocate(allocator.context,(void *)file->request.data,file->request.len+1u);
    file->request = (vstr){0};
}
static cleartty_status watch_directory_add(cleartty_file_watch *watch, const wchar_t *path, size_t units) {
    for (size_t i = 0u; i < watch->directory_count; ++i) {
        watch_directory *d = &watch->directories[i];
        int order = CompareStringOrdinal(d->path,(int)d->units,path,(int)units,TRUE);
        if (order == 0) return CLEARTTY_DEPENDENCY_ERROR;
        if (order == CSTR_EQUAL) return CLEARTTY_OK;
    }
    if (watch->directory_count == watch->directory_limit) return CLEARTTY_CAPACITY_EXCEEDED;
    watch_directory *d = &watch->directories[watch->directory_count++];
    d->handle = INVALID_HANDLE_VALUE;
    void *storage = NULL;
    cleartty_status status = array_allocate(watch->allocator,units+1u,sizeof(wchar_t),&storage,&d->bytes);
    if (status != CLEARTTY_OK) return status;
    d->path = storage; d->units = units;
    memcpy(d->path,path,units*sizeof(wchar_t)); d->path[units] = L'\0';
    d->handle = FindFirstChangeNotificationW(d->path,FALSE,FILE_NOTIFY_CHANGE_FILE_NAME |
        FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE |
        FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SECURITY);
    return d->handle == INVALID_HANDLE_VALUE ? CLEARTTY_IO_ERROR : CLEARTTY_OK;
}
static cleartty_status watch_path(cleartty_file_watch *watch, vstr path) {
    wchar_t *wide = NULL; size_t bytes = 0u, parent = 0u; uint32_t native_error = 0u;
    cleartty_status status = win32_full_path(watch->allocator,path,&wide,&bytes,&parent,&native_error);
    if (status != CLEARTTY_OK) return status;
    /* Remote notification delivery is not guaranteed by this native protocol.
     * Admit local drive paths explicitly, never substitute directory/file polling. */
    if (parent < 3u || wide[1] != L':' || wide[2] != L'\\') status = CLEARTTY_INVALID_STATE;
    if (status == CLEARTTY_OK) {
        wchar_t saved = wide[3]; wide[3] = L'\0'; UINT type = GetDriveTypeW(wide); wide[3] = saved;
        if (type == DRIVE_REMOTE) status = CLEARTTY_INVALID_STATE;
        else if (type == DRIVE_UNKNOWN || type == DRIVE_NO_ROOT_DIR) status = CLEARTTY_IO_ERROR;
    }
    if (status == CLEARTTY_OK) for (size_t i = 2u; i < parent; ++i) if (wide[i] == L'\\') {
        status = watch_directory_add(watch,wide,i+1u);
        if (status != CLEARTTY_OK) break;
    }
    watch->allocator.deallocate(watch->allocator.context,wide,bytes);
    return status;
}
cleartty_status cleartty_file_watch_create(stl_allocator allocator, const cleartty_file_watch_input *inputs,
    size_t count, size_t directory_limit, size_t maximum_bytes, cleartty_file_watch **out) {
    if (!allocator_valid(allocator) || inputs == NULL || count == 0u || directory_limit == 0u ||
        maximum_bytes == 0u || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (*out != NULL) return CLEARTTY_INVALID_STATE;
    if (count > SIZE_MAX/sizeof(watch_file) || directory_limit > SIZE_MAX/sizeof(watch_directory)) return CLEARTTY_CAPACITY_EXCEEDED;
    for (size_t i = 0u; i < count; ++i)
        if (!vstr_is_valid(inputs[i].path) || inputs[i].path.len == 0u || inputs[i].maximum_bytes == 0u ||
            inputs[i].maximum_bytes > maximum_bytes) return CLEARTTY_INVALID_ARGUMENT;
    void *storage = NULL; size_t bytes = 0u;
    cleartty_status status = array_allocate(allocator,1u,sizeof(cleartty_file_watch),&storage,&bytes);
    if (status != CLEARTTY_OK) return status;
    cleartty_file_watch *watch = storage;
    watch->allocator = allocator; watch->owner_bytes = bytes;
    watch->count = count; watch->directory_limit = directory_limit; watch->maximum = maximum_bytes;
    watch->status = CLEARTTY_INVALID_STATE; *out = watch;
    storage = NULL;
    status = array_allocate(allocator,count,sizeof(watch_file),&storage,&watch->file_bytes);
    watch->files = storage;
    if (status == CLEARTTY_OK) {
        storage = NULL;
        status = array_allocate(allocator,directory_limit,sizeof(watch_directory),&storage,&watch->directory_bytes);
        watch->directories = storage;
    }
    for (size_t i = 0u; status == CLEARTTY_OK && i < count; ++i) {
        watch->files[i].maximum = inputs[i].maximum_bytes;
        status = watch_path(watch,inputs[i].path);
        if (status == CLEARTTY_OK) {
            void *request = NULL; size_t request_bytes = 0u;
            status = array_allocate(allocator,inputs[i].path.len+1u,1u,&request,&request_bytes);
            if (status == CLEARTTY_OK) {
                memcpy(request,inputs[i].path.data,inputs[i].path.len);
                watch->files[i].request = vstr_from_buf(request,inputs[i].path.len);
            }
        }
    }
    size_t total = 0u;
    for (size_t i = 0u; status == CLEARTTY_OK && i < count; ++i) {
        watch_file *f = &watch->files[i];
        status = win32_read_source(allocator,f->request.data,f->maximum,&f->current);
        if (status == CLEARTTY_OK) {
            size_t length = f->current.text.len;
            if (length > maximum_bytes-total) status = CLEARTTY_CAPACITY_EXCEEDED;
            else total += length;
        }
        watch_request_clear(allocator,f);
    }
    watch->active = status == CLEARTTY_OK; watch->status = status;
    return status;
}
cleartty_status cleartty_file_watch_snapshot_at(const cleartty_file_watch *watch, size_t index, cleartty_file_watch_snapshot *out) {
    if (watch == NULL || out == NULL || index >= watch->count) return CLEARTTY_INVALID_ARGUMENT;
    if (!watch->active || watch->status != CLEARTTY_OK) return watch->status;
    const win32_source *s = &watch->files[index].current;
    *out = (cleartty_file_watch_snapshot){s->path,s->text,s->device,s->object,s->object_high};
    return CLEARTTY_OK;
}
cleartty_status cleartty_file_watch_poll(cleartty_file_watch *watch, bool *out_changed) {
    if (watch == NULL || out_changed == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!watch->active || watch->status != CLEARTTY_OK) return watch->status;
    bool signaled = false;
    for (size_t i = 0u; i < watch->directory_count; ++i) {
        DWORD result = WaitForSingleObject(watch->directories[i].handle,0u);
        if (result == WAIT_TIMEOUT) continue;
        if (result != WAIT_OBJECT_0) { watch->status = CLEARTTY_IO_ERROR; return watch->status; }
        if (!FindNextChangeNotification(watch->directories[i].handle)) { watch->status = CLEARTTY_IO_ERROR; return watch->status; }
        signaled = true;
    }
    *out_changed = signaled; return CLEARTTY_OK;
}
cleartty_status cleartty_file_watch_refresh(cleartty_file_watch *watch, bool *out_changed) {
    if (watch == NULL || out_changed == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!watch->active || watch->status != CLEARTTY_OK) return watch->status;
    size_t total = 0u; bool changed = false;
    for (size_t i = 0u; i < watch->count; ++i) {
        watch_file *f = &watch->files[i];
        cleartty_status status = win32_read_source(watch->allocator,f->current.path.data,f->maximum,&f->next);
        if (status == CLEARTTY_OK) {
            size_t length = f->next.text.len;
            if (length > watch->maximum-total) status = CLEARTTY_CAPACITY_EXCEEDED;
            else total += length;
        }
        if (status != CLEARTTY_OK) {
            for (size_t j = 0u; j <= i; ++j) watch_source_clear(&watch->files[j].next);
            watch->status = status; return status;
        }
        if (f->current.device != f->next.device || f->current.object != f->next.object ||
            f->current.object_high != f->next.object_high || !vstr_eq(f->current.text,f->next.text)) changed = true;
    }
    for (size_t i = 0u; i < watch->count; ++i) {
        watch_file *f = &watch->files[i]; watch_source_clear(&f->current);
        f->current = f->next; f->next = (win32_source){0};
    }
    *out_changed = changed; return CLEARTTY_OK;
}
cleartty_status cleartty_file_watch_close(cleartty_file_watch **owner) {
    if (owner == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_file_watch *watch = *owner;
    if (watch == NULL) return CLEARTTY_OK;
    cleartty_status status = CLEARTTY_OK;
    for (size_t i = 0u; i < watch->directory_count; ++i) {
        watch_directory *d = &watch->directories[i];
        if (d->handle != INVALID_HANDLE_VALUE && !FindCloseChangeNotification(d->handle)) status = CLEARTTY_IO_ERROR;
        if (d->path != NULL) watch->allocator.deallocate(watch->allocator.context,d->path,d->bytes);
    }
    if (watch->files != NULL) for (size_t i = 0u; i < watch->count; ++i) {
        watch_source_clear(&watch->files[i].current); watch_source_clear(&watch->files[i].next);
        watch_request_clear(watch->allocator,&watch->files[i]);
    }
    stl_allocator allocator = watch->allocator;
    if (watch->directories != NULL) allocator.deallocate(allocator.context,watch->directories,watch->directory_bytes);
    if (watch->files != NULL) allocator.deallocate(allocator.context,watch->files,watch->file_bytes);
    allocator.deallocate(allocator.context,watch,watch->owner_bytes); *owner = NULL;
    return status;
}
