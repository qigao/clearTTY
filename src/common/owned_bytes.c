#include <cleartty/owned_bytes.h>
#include "owned_bytes_internal.h"

gty_status gty_owned_bytes_copy(stl_allocator allocator,vstr bytes,size_t maximum,gty_owned_bytes *out) {
    if (!vstr_is_valid(bytes)) return GTY_INVALID_ARGUMENT;
    gty_owned_bytes data={0};
    if (out==NULL || !gty_allocator_valid(allocator)) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    gty_status status=gty_owned_bytes_allocate(allocator,bytes.len,maximum,&data);
    if (status==GTY_OK) {
        if (bytes.len!=0u) memcpy((void *)data.bytes.data,bytes.data,bytes.len);
        *out=data;
    }
    return status;
}
void gty_owned_bytes_destroy(gty_owned_bytes *data) {
    if (data==NULL) return;
    if (data->bytes.data!=NULL) data->allocator.deallocate(data->allocator.context,(void *)data->bytes.data,data->bytes.len+1u);
    *data=(gty_owned_bytes){0};
}
