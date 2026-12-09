#ifndef CLEARTTY_CONFIG_PATH_INTERNAL_H
#define CLEARTTY_CONFIG_PATH_INTERNAL_H

#include "../common/owned_bytes_internal.h"
#include <cleartty/config_source.h>
#include <file/fs.h>

static inline cleartty_status config_path_admit(vstr path) {
    if (!vstr_is_valid(path)) return CLEARTTY_INVALID_ARGUMENT;
    if (path.len>CLEARTTY_CONFIG_MAX_PATH_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (path.len!=0u && (memchr(path.data,0,path.len)!=NULL || !vstr_utf8_valid(path))) return CLEARTTY_INVALID_DATA;
    return CLEARTTY_OK;
}
static inline cleartty_status config_owned_path(stl_allocator allocator,vstr name,vstr owner,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || !vstr_is_valid(owner) || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    cleartty_status status=config_path_admit(name);
    if (status!=CLEARTTY_OK) return status;
    cleartty_owned_bytes path={0},origin={0},base={0},joined={0};
    status=cleartty_owned_bytes_copy(allocator,name,CLEARTTY_CONFIG_MAX_PATH_BYTES,&path);
    if (status!=CLEARTTY_OK) return status;
    if (fs_path_is_absolute(path.bytes.data)) { *out=path; return CLEARTTY_OK; }
    if (owner.data==NULL) { status=CLEARTTY_INVALID_STATE; goto cleanup; }
    status=config_path_admit(owner);
    if (status!=CLEARTTY_OK) goto cleanup;
    status=cleartty_owned_bytes_copy(allocator,owner,CLEARTTY_CONFIG_MAX_PATH_BYTES,&origin);
    if (status==CLEARTTY_OK) status=owned_bytes_allocate(allocator,owner.len,CLEARTTY_CONFIG_MAX_PATH_BYTES,&base);
    if (status==CLEARTTY_OK && fs_path_dirname(origin.bytes.data,(char *)base.bytes.data,base.bytes.len+1u)!=0)
        status=CLEARTTY_IO_ERROR;
    if (status==CLEARTTY_OK) {
        if (owner.len>SIZE_MAX-name.len-1u) status=CLEARTTY_CAPACITY_EXCEEDED;
        else status=owned_bytes_allocate(allocator,owner.len+name.len+1u,2u*CLEARTTY_CONFIG_MAX_PATH_BYTES+1u,&joined);
    }
    if (status==CLEARTTY_OK && fs_path_join((char *)joined.bytes.data,joined.bytes.len+1u,base.bytes.data,path.bytes.data)!=0)
        status=CLEARTTY_IO_ERROR;
    if (status==CLEARTTY_OK) {
        const char *end=memchr(joined.bytes.data,0,joined.bytes.len+1u);
        if (end==NULL) status=CLEARTTY_INVALID_STATE;
        else status=cleartty_owned_bytes_copy(allocator,vstr_from_buf(joined.bytes.data,(size_t)(end-joined.bytes.data)),CLEARTTY_CONFIG_MAX_PATH_BYTES,out);
    }
cleanup:
    cleartty_owned_bytes_destroy(&joined); cleartty_owned_bytes_destroy(&base);
    cleartty_owned_bytes_destroy(&origin); cleartty_owned_bytes_destroy(&path); return status;
}

#endif
