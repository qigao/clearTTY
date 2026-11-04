#ifndef CLEARTTY_HB_MEMORY_H
#define CLEARTTY_HB_MEMORY_H
#include "../common/allocation_internal.h"
#include <hb.h>
#include <stdlib.h>

/* Stable per-handle buffer owner. The optional constructor latch is borrowed
 * only while FreeType construction is active; clear it before publication. */
typedef struct gty_hb_buffer_memory {
    stl_allocator allocator;
    size_t bytes;
    gty_status failure;
    gty_status *construction_failure;
} gty_hb_buffer_memory;
static inline void gty_hb_buffer_failure(gty_hb_buffer_memory *owner,gty_status status) {
    owner->failure=status;
    if (owner->construction_failure!=NULL) *owner->construction_failure=status;
}
static inline void *gty_hb_buffer_allocate(void *context,size_t bytes) {
    gty_hb_buffer_memory *owner=context;
    if (owner->failure!=GTY_OK) return NULL;
    if (owner->construction_failure!=NULL && *owner->construction_failure!=GTY_OK) {
        owner->failure=*owner->construction_failure;return NULL;
    }
    if (bytes>SIZE_MAX-owner->bytes) {
        gty_hb_buffer_failure(owner,GTY_CAPACITY_EXCEEDED);return NULL;
    }
    void *storage=NULL;
    stl_status status=owner->allocator.allocate(owner->allocator.context,bytes,&storage);
    if (status!=STL_OK) { gty_hb_buffer_failure(owner,gty_allocation_status(status));return NULL; }
    if (storage==NULL) { gty_hb_buffer_failure(owner,GTY_INVALID_DATA);return NULL; }
    owner->bytes+=bytes;return storage;
}
static inline void gty_hb_buffer_deallocate(void *context,void *storage,size_t bytes) {
    gty_hb_buffer_memory *owner=context;
    if (bytes>owner->bytes) abort();
    owner->allocator.deallocate(owner->allocator.context,storage,bytes);owner->bytes-=bytes;
}
static inline gty_status gty_hb_buffer_create(stl_allocator allocator,gty_status *construction_failure,
    gty_hb_buffer_memory *memory,hb_buffer_t **out) {
    *memory=(gty_hb_buffer_memory){.allocator=allocator,.construction_failure=construction_failure};
    const hb_buffer_allocator_t callbacks={memory,gty_hb_buffer_allocate,gty_hb_buffer_deallocate};
    hb_buffer_t *buffer=hb_buffer_create_with_allocator(&callbacks);
    if (buffer==NULL) return memory->failure!=GTY_OK?memory->failure:GTY_OUT_OF_MEMORY;
    *out=buffer;return GTY_OK;
}
#endif
