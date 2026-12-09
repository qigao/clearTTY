#ifndef CLEARTTY_HB_MEMORY_H
#define CLEARTTY_HB_MEMORY_H
#include "../common/allocation_internal.h"
#include <hb.h>
#include <stdlib.h>

/* Stable per-handle buffer owner. The optional constructor latch is borrowed
 * only while FreeType construction is active; clear it before publication. */
typedef struct hb_buffer_memory {
    stl_allocator allocator;
    size_t bytes;
    cleartty_status failure;
    cleartty_status *construction_failure;
} hb_buffer_memory;
static inline void hb_buffer_failure(hb_buffer_memory *owner,cleartty_status status) {
    owner->failure=status;
    if (owner->construction_failure!=NULL) *owner->construction_failure=status;
}
static inline void *hb_buffer_allocate(void *context,size_t bytes) {
    hb_buffer_memory *owner=context;
    if (owner->failure!=CLEARTTY_OK) return NULL;
    if (owner->construction_failure!=NULL && *owner->construction_failure!=CLEARTTY_OK) {
        owner->failure=*owner->construction_failure;return NULL;
    }
    if (bytes>SIZE_MAX-owner->bytes) {
        hb_buffer_failure(owner,CLEARTTY_CAPACITY_EXCEEDED);return NULL;
    }
    void *storage=NULL;
    stl_status status=owner->allocator.allocate(owner->allocator.context,bytes,&storage);
    if (status!=STL_OK) { hb_buffer_failure(owner,status_from_allocation(status));return NULL; }
    if (storage==NULL) { hb_buffer_failure(owner,CLEARTTY_INVALID_DATA);return NULL; }
    owner->bytes+=bytes;return storage;
}
static inline void hb_buffer_deallocate(void *context,void *storage,size_t bytes) {
    hb_buffer_memory *owner=context;
    if (bytes>owner->bytes) abort();
    owner->allocator.deallocate(owner->allocator.context,storage,bytes);owner->bytes-=bytes;
}
static inline cleartty_status hb_buffer_create_owned(stl_allocator allocator,cleartty_status *construction_failure,
    hb_buffer_memory *memory,hb_buffer_t **out) {
    *memory=(hb_buffer_memory){.allocator=allocator,.construction_failure=construction_failure};
    const hb_buffer_allocator_t callbacks={memory,hb_buffer_allocate,hb_buffer_deallocate};
    hb_buffer_t *buffer=hb_buffer_create_with_allocator(&callbacks);
    if (buffer==NULL) return memory->failure!=CLEARTTY_OK?memory->failure:CLEARTTY_OUT_OF_MEMORY;
    *out=buffer;return CLEARTTY_OK;
}
#endif
