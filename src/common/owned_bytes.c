#include <cleartty/owned_bytes.h>
#include "owned_bytes_internal.h"

cleartty_status cleartty_owned_bytes_copy(stl_allocator allocator,vstr bytes,size_t maximum,cleartty_owned_bytes *out) {
    if (!vstr_is_valid(bytes)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_owned_bytes data={0};
    if (out==NULL || !allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    cleartty_status status=owned_bytes_allocate(allocator,bytes.len,maximum,&data);
    if (status==CLEARTTY_OK) {
        if (bytes.len!=0u) memcpy((void *)data.bytes.data,bytes.data,bytes.len);
        *out=data;
    }
    return status;
}
void cleartty_owned_bytes_destroy(cleartty_owned_bytes *data) {
    if (data==NULL) return;
    if (data->bytes.data!=NULL) data->allocator.deallocate(data->allocator.context,(void *)data->bytes.data,data->bytes.len+1u);
    *data=(cleartty_owned_bytes){0};
}
