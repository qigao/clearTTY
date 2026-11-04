#ifndef CLEARTTY_OWNED_BYTES_INTERNAL_H
#define CLEARTTY_OWNED_BYTES_INTERNAL_H
#include <cleartty/owned_bytes.h>
#include "allocation_internal.h"

static inline bool gty_owned_bytes_empty(const gty_owned_bytes *data) {
    return data->bytes.data==NULL && data->bytes.len==0u && data->allocator.context==NULL &&
        data->allocator.allocate==NULL && data->allocator.deallocate==NULL;
}
/* Successful provider owners retain the exact requested storage domain. Empty
 * optional data is allowed; an allocated empty sequence still has provenance. */
static inline bool gty_owned_bytes_matches(const gty_owned_bytes *data,stl_allocator allocator) {
    if (gty_owned_bytes_empty(data)) return true;
    return data->bytes.data!=NULL && data->allocator.context==allocator.context &&
        data->allocator.allocate==allocator.allocate && data->allocator.deallocate==allocator.deallocate;
}
/* Private producer storage: populate synchronously before publishing the owner.
 * No borrow crosses mutation; no mutable byte/string API is exposed publicly. */
static inline gty_status gty_owned_bytes_allocate(stl_allocator allocator,size_t length,
    size_t maximum,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || out==NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    if (length>maximum || length==SIZE_MAX) return GTY_CAPACITY_EXCEEDED;
    void *storage=NULL; size_t bytes=0u;
    gty_status status=gty_array_allocate(allocator,length+1u,1u,&storage,&bytes);
    if (status==GTY_OK) *out=(gty_owned_bytes){vstr_from_buf(storage,length),allocator};
    return status;
}
#endif
