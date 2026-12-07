#ifndef CLEARTTY_CONFIG_PATH_INTERNAL_H
#define CLEARTTY_CONFIG_PATH_INTERNAL_H

#include "../common/owned_bytes_internal.h"
#include <cleartty/config_source.h>
#include <file/fs.h>

static inline gty_status gty_config_path_admit(vstr path) {
    if (!vstr_is_valid(path)) return GTY_INVALID_ARGUMENT;
    if (path.len>GTY_CONFIG_MAX_PATH_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (path.len!=0u && (memchr(path.data,0,path.len)!=NULL || !vstr_utf8_valid(path))) return GTY_INVALID_DATA;
    return GTY_OK;
}
static inline gty_status gty_config_owned_path(stl_allocator allocator,vstr name,vstr owner,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || !vstr_is_valid(owner) || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    gty_status status=gty_config_path_admit(name);
    if (status!=GTY_OK) return status;
    gty_owned_bytes path={0},origin={0},base={0},joined={0};
    status=gty_owned_bytes_copy(allocator,name,GTY_CONFIG_MAX_PATH_BYTES,&path);
    if (status!=GTY_OK) return status;
    if (fs_path_is_absolute(path.bytes.data)) { *out=path; return GTY_OK; }
    if (owner.data==NULL) { status=GTY_INVALID_STATE; goto cleanup; }
    status=gty_config_path_admit(owner);
    if (status!=GTY_OK) goto cleanup;
    status=gty_owned_bytes_copy(allocator,owner,GTY_CONFIG_MAX_PATH_BYTES,&origin);
    if (status==GTY_OK) status=gty_owned_bytes_allocate(allocator,owner.len,GTY_CONFIG_MAX_PATH_BYTES,&base);
    if (status==GTY_OK && fs_path_dirname(origin.bytes.data,(char *)base.bytes.data,base.bytes.len+1u)!=0)
        status=GTY_IO_ERROR;
    if (status==GTY_OK) {
        if (owner.len>SIZE_MAX-name.len-1u) status=GTY_CAPACITY_EXCEEDED;
        else status=gty_owned_bytes_allocate(allocator,owner.len+name.len+1u,2u*GTY_CONFIG_MAX_PATH_BYTES+1u,&joined);
    }
    if (status==GTY_OK && fs_path_join((char *)joined.bytes.data,joined.bytes.len+1u,base.bytes.data,path.bytes.data)!=0)
        status=GTY_IO_ERROR;
    if (status==GTY_OK) {
        const char *end=memchr(joined.bytes.data,0,joined.bytes.len+1u);
        if (end==NULL) status=GTY_INVALID_STATE;
        else status=gty_owned_bytes_copy(allocator,vstr_from_buf(joined.bytes.data,(size_t)(end-joined.bytes.data)),GTY_CONFIG_MAX_PATH_BYTES,out);
    }
cleanup:
    gty_owned_bytes_destroy(&joined); gty_owned_bytes_destroy(&base);
    gty_owned_bytes_destroy(&origin); gty_owned_bytes_destroy(&path); return status;
}

#endif
