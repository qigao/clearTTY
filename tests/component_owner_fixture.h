#ifndef CLEARTTY_COMPONENT_OWNER_FIXTURE_H
#define CLEARTTY_COMPONENT_OWNER_FIXTURE_H
#include <cleartty/allocation.h>
#include <stdlib.h>

/* Observe one opaque root while delegating the real allocation and accounting
 * to its explicit parent. Context lives through destroy; no heap substitute. */
typedef struct component_owner_fixture {
    stl_allocator parent;
    void *storage;
    size_t bytes;
} component_owner_fixture;
static stl_status component_owner_allocate(void *context,size_t bytes,void **out) {
    component_owner_fixture *owner=context;
    if (owner->storage!=NULL || bytes==0u) return STL_INVALID_ARGUMENT;
    stl_status status=owner->parent.allocate(owner->parent.context,bytes,out);
    if (status==STL_OK) { owner->storage=*out; owner->bytes=bytes; }
    return status;
}
static void component_owner_deallocate(void *context,void *storage,size_t bytes) {
    component_owner_fixture *owner=context;
    if (storage!=owner->storage || bytes!=owner->bytes) abort();
    owner->parent.deallocate(owner->parent.context,storage,bytes);
    owner->storage=NULL; owner->bytes=0u;
}
static stl_allocator component_owner_allocator(component_owner_fixture *owner,stl_allocator parent) {
    if (parent.allocate==NULL || parent.deallocate==NULL) abort();
    if (owner->storage!=NULL) {
        if (parent.context!=owner->parent.context || parent.allocate!=owner->parent.allocate ||
            parent.deallocate!=owner->parent.deallocate) abort();
    } else owner->parent=parent;
    return (stl_allocator){owner,component_owner_allocate,component_owner_deallocate};
}
#endif
