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
    gty_win32_source current, next;
} watch_file;
struct gty_file_watch {
    stl_allocator allocator;
    watch_directory *directories;
    watch_file *files;
    size_t count, directory_count, directory_limit, maximum;
    size_t owner_bytes, directory_bytes, file_bytes;
    gty_status status;
    bool active;
};
static void watch_source_clear(gty_win32_source *source) {
    gty_win32_source_destroy(source);
}
static void watch_request_clear(stl_allocator allocator,watch_file *file) {
    if (file->request.data != NULL) allocator.deallocate(allocator.context,(void *)file->request.data,file->request.len+1u);
    file->request = (vstr){0};
}
static gty_status watch_directory_add(gty_file_watch *watch, const wchar_t *path, size_t units) {
    for (size_t i = 0u; i < watch->directory_count; ++i) {
        watch_directory *d = &watch->directories[i];
        int order = CompareStringOrdinal(d->path,(int)d->units,path,(int)units,TRUE);
        if (order == 0) return GTY_DEPENDENCY_ERROR;
        if (order == CSTR_EQUAL) return GTY_OK;
    }
    if (watch->directory_count == watch->directory_limit) return GTY_CAPACITY_EXCEEDED;
    watch_directory *d = &watch->directories[watch->directory_count++];
    d->handle = INVALID_HANDLE_VALUE;
    void *storage = NULL;
    gty_status status = gty_array_allocate(watch->allocator,units+1u,sizeof(wchar_t),&storage,&d->bytes);
    if (status != GTY_OK) return status;
    d->path = storage; d->units = units;
    memcpy(d->path,path,units*sizeof(wchar_t)); d->path[units] = L'\0';
    d->handle = FindFirstChangeNotificationW(d->path,FALSE,FILE_NOTIFY_CHANGE_FILE_NAME |
        FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE |
        FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SECURITY);
    return d->handle == INVALID_HANDLE_VALUE ? GTY_IO_ERROR : GTY_OK;
}
static gty_status watch_path(gty_file_watch *watch, vstr path) {
    wchar_t *wide = NULL; size_t bytes = 0u, parent = 0u; uint32_t native_error = 0u;
    gty_status status = gty_win32_full_path(watch->allocator,path,&wide,&bytes,&parent,&native_error);
    if (status != GTY_OK) return status;
    /* Remote notification delivery is not guaranteed by this native protocol.
     * Admit local drive paths explicitly, never substitute directory/file polling. */
    if (parent < 3u || wide[1] != L':' || wide[2] != L'\\') status = GTY_INVALID_STATE;
    if (status == GTY_OK) {
        wchar_t saved = wide[3]; wide[3] = L'\0'; UINT type = GetDriveTypeW(wide); wide[3] = saved;
        if (type == DRIVE_REMOTE) status = GTY_INVALID_STATE;
        else if (type == DRIVE_UNKNOWN || type == DRIVE_NO_ROOT_DIR) status = GTY_IO_ERROR;
    }
    if (status == GTY_OK) for (size_t i = 2u; i < parent; ++i) if (wide[i] == L'\\') {
        status = watch_directory_add(watch,wide,i+1u);
        if (status != GTY_OK) break;
    }
    watch->allocator.deallocate(watch->allocator.context,wide,bytes);
    return status;
}
gty_status gty_file_watch_create(stl_allocator allocator, const gty_file_watch_input *inputs,
    size_t count, size_t directory_limit, size_t maximum_bytes, gty_file_watch **out) {
    if (!gty_allocator_valid(allocator) || inputs == NULL || count == 0u || directory_limit == 0u ||
        maximum_bytes == 0u || out == NULL) return GTY_INVALID_ARGUMENT;
    if (*out != NULL) return GTY_INVALID_STATE;
    if (count > SIZE_MAX/sizeof(watch_file) || directory_limit > SIZE_MAX/sizeof(watch_directory)) return GTY_CAPACITY_EXCEEDED;
    for (size_t i = 0u; i < count; ++i)
        if (!vstr_is_valid(inputs[i].path) || inputs[i].path.len == 0u || inputs[i].maximum_bytes == 0u ||
            inputs[i].maximum_bytes > maximum_bytes) return GTY_INVALID_ARGUMENT;
    void *storage = NULL; size_t bytes = 0u;
    gty_status status = gty_array_allocate(allocator,1u,sizeof(gty_file_watch),&storage,&bytes);
    if (status != GTY_OK) return status;
    gty_file_watch *watch = storage;
    watch->allocator = allocator; watch->owner_bytes = bytes;
    watch->count = count; watch->directory_limit = directory_limit; watch->maximum = maximum_bytes;
    watch->status = GTY_INVALID_STATE; *out = watch;
    storage = NULL;
    status = gty_array_allocate(allocator,count,sizeof(watch_file),&storage,&watch->file_bytes);
    watch->files = storage;
    if (status == GTY_OK) {
        storage = NULL;
        status = gty_array_allocate(allocator,directory_limit,sizeof(watch_directory),&storage,&watch->directory_bytes);
        watch->directories = storage;
    }
    for (size_t i = 0u; status == GTY_OK && i < count; ++i) {
        watch->files[i].maximum = inputs[i].maximum_bytes;
        status = watch_path(watch,inputs[i].path);
        if (status == GTY_OK) {
            void *request = NULL; size_t request_bytes = 0u;
            status = gty_array_allocate(allocator,inputs[i].path.len+1u,1u,&request,&request_bytes);
            if (status == GTY_OK) {
                memcpy(request,inputs[i].path.data,inputs[i].path.len);
                watch->files[i].request = vstr_from_buf(request,inputs[i].path.len);
            }
        }
    }
    size_t total = 0u;
    for (size_t i = 0u; status == GTY_OK && i < count; ++i) {
        watch_file *f = &watch->files[i];
        status = gty_win32_read_source(allocator,f->request.data,f->maximum,&f->current);
        if (status == GTY_OK) {
            size_t length = f->current.text.len;
            if (length > maximum_bytes-total) status = GTY_CAPACITY_EXCEEDED;
            else total += length;
        }
        watch_request_clear(allocator,f);
    }
    watch->active = status == GTY_OK; watch->status = status;
    return status;
}
gty_status gty_file_watch_snapshot_at(const gty_file_watch *watch, size_t index, gty_file_watch_snapshot *out) {
    if (watch == NULL || out == NULL || index >= watch->count) return GTY_INVALID_ARGUMENT;
    if (!watch->active || watch->status != GTY_OK) return watch->status;
    const gty_win32_source *s = &watch->files[index].current;
    *out = (gty_file_watch_snapshot){s->path,s->text,s->device,s->object,s->object_high};
    return GTY_OK;
}
gty_status gty_file_watch_poll(gty_file_watch *watch, bool *out_changed) {
    if (watch == NULL || out_changed == NULL) return GTY_INVALID_ARGUMENT;
    if (!watch->active || watch->status != GTY_OK) return watch->status;
    bool signaled = false;
    for (size_t i = 0u; i < watch->directory_count; ++i) {
        DWORD result = WaitForSingleObject(watch->directories[i].handle,0u);
        if (result == WAIT_TIMEOUT) continue;
        if (result != WAIT_OBJECT_0) { watch->status = GTY_IO_ERROR; return watch->status; }
        if (!FindNextChangeNotification(watch->directories[i].handle)) { watch->status = GTY_IO_ERROR; return watch->status; }
        signaled = true;
    }
    *out_changed = signaled; return GTY_OK;
}
gty_status gty_file_watch_refresh(gty_file_watch *watch, bool *out_changed) {
    if (watch == NULL || out_changed == NULL) return GTY_INVALID_ARGUMENT;
    if (!watch->active || watch->status != GTY_OK) return watch->status;
    size_t total = 0u; bool changed = false;
    for (size_t i = 0u; i < watch->count; ++i) {
        watch_file *f = &watch->files[i];
        gty_status status = gty_win32_read_source(watch->allocator,f->current.path.data,f->maximum,&f->next);
        if (status == GTY_OK) {
            size_t length = f->next.text.len;
            if (length > watch->maximum-total) status = GTY_CAPACITY_EXCEEDED;
            else total += length;
        }
        if (status != GTY_OK) {
            for (size_t j = 0u; j <= i; ++j) watch_source_clear(&watch->files[j].next);
            watch->status = status; return status;
        }
        if (f->current.device != f->next.device || f->current.object != f->next.object ||
            f->current.object_high != f->next.object_high || !vstr_eq(f->current.text,f->next.text)) changed = true;
    }
    for (size_t i = 0u; i < watch->count; ++i) {
        watch_file *f = &watch->files[i]; watch_source_clear(&f->current);
        f->current = f->next; f->next = (gty_win32_source){0};
    }
    *out_changed = changed; return GTY_OK;
}
gty_status gty_file_watch_close(gty_file_watch **owner) {
    if (owner == NULL) return GTY_INVALID_ARGUMENT;
    gty_file_watch *watch = *owner;
    if (watch == NULL) return GTY_OK;
    gty_status status = GTY_OK;
    for (size_t i = 0u; i < watch->directory_count; ++i) {
        watch_directory *d = &watch->directories[i];
        if (d->handle != INVALID_HANDLE_VALUE && !FindCloseChangeNotification(d->handle)) status = GTY_IO_ERROR;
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
