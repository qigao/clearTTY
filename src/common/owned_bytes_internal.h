#ifndef CLEARTTY_OWNED_BYTES_INTERNAL_H
#define CLEARTTY_OWNED_BYTES_INTERNAL_H
#include <cleartty/owned_bytes.h>
#include "allocation_internal.h"

static inline bool owned_bytes_empty(const cleartty_owned_bytes *data) {
    return data->bytes.data==NULL && data->bytes.len==0u && data->allocator.context==NULL &&
        data->allocator.allocate==NULL && data->allocator.deallocate==NULL;
}
/* Successful provider owners retain the exact requested storage domain. Empty
 * optional data is allowed; an allocated empty sequence still has provenance. */
static inline bool owned_bytes_matches(const cleartty_owned_bytes *data,stl_allocator allocator) {
    if (owned_bytes_empty(data)) return true;
    return data->bytes.data!=NULL && data->allocator.context==allocator.context &&
        data->allocator.allocate==allocator.allocate && data->allocator.deallocate==allocator.deallocate;
}
/* Private producer storage: populate synchronously before publishing the owner.
 * No borrow crosses mutation; no mutable byte/string API is exposed publicly. */
static inline cleartty_status owned_bytes_allocate(stl_allocator allocator,size_t length,
    size_t maximum,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    if (length>maximum || length==SIZE_MAX) return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage=NULL; size_t bytes=0u;
    cleartty_status status=array_allocate(allocator,length+1u,1u,&storage,&bytes);
    if (status==CLEARTTY_OK) *out=(cleartty_owned_bytes){vstr_from_buf(storage,length),allocator};
    return status;
}
#endif
