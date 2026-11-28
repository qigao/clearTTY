#ifndef CLEARTTY_HB_SHARED_MEMORY_H
#define CLEARTTY_HB_SHARED_MEMORY_H
#include "../common/allocation_internal.h"
#include <hb.h>
#include <atomic/atomic.h>
#include <stdlib.h>

SALTS_ATOMIC_TYPE(gty_hb_shared_bytes,uint64_t);
SALTS_ATOMIC_TYPE(gty_hb_shared_failure,uint32_t);
/* Retained Font-data owner; never move/copy live atomics. Concurrent retained
 * shaping children require a thread-safe parent allocator. Constructor latch is borrowed
 * only before publication, then cleared before any concurrent readers. */
typedef struct gty_hb_shared_memory {
    stl_allocator allocator;
    gty_hb_shared_bytes bytes;
    gty_hb_shared_failure failure;
    gty_status *construction_failure;
} gty_hb_shared_memory;
static inline void gty_hb_shared_init(gty_hb_shared_memory *owner,stl_allocator allocator,gty_status *failure) {
    owner->allocator=allocator;owner->construction_failure=failure;
    if (gty_hb_shared_bytes_init(&owner->bytes,0u)!=SALTS_OK ||
        gty_hb_shared_failure_init(&owner->failure,GTY_OK)!=SALTS_OK) abort();
}
static inline gty_status gty_hb_shared_status(const gty_hb_shared_memory *owner) {
    uint32_t status;
    if (gty_hb_shared_failure_load(&owner->failure,memory_order_acquire,&status)!=SALTS_OK) abort();
    return (gty_status)status;
}
static inline uint64_t gty_hb_shared_used(const gty_hb_shared_memory *owner) {
    uint64_t bytes;
    if (gty_hb_shared_bytes_load(&owner->bytes,memory_order_relaxed,&bytes)!=SALTS_OK) abort();
    return bytes;
}
static inline void gty_hb_shared_fail(gty_hb_shared_memory *owner,gty_status status) {
    uint32_t expected=GTY_OK;bool exchanged;
    if (gty_hb_shared_failure_compare_exchange(&owner->failure,&expected,(uint32_t)status,
        memory_order_release,memory_order_relaxed,&exchanged)!=SALTS_OK) abort();
    if (owner->construction_failure!=NULL && *owner->construction_failure==GTY_OK)
        *owner->construction_failure=exchanged?status:(gty_status)expected;
}
static inline void gty_hb_shared_release(gty_hb_shared_memory *owner,size_t bytes) {
    uint64_t current=gty_hb_shared_used(owner);
    for (;;) {
        if (bytes>current) abort();
        bool exchanged;
        if (gty_hb_shared_bytes_compare_exchange(&owner->bytes,&current,current-bytes,
            memory_order_relaxed,memory_order_relaxed,&exchanged)!=SALTS_OK) abort();
        if (exchanged) return;
    }
}
static inline void *gty_hb_shared_allocate(void *context,size_t bytes) {
    gty_hb_shared_memory *owner=context;
    if (gty_hb_shared_status(owner)!=GTY_OK) return NULL;
    if (owner->construction_failure!=NULL && *owner->construction_failure!=GTY_OK) {
        gty_hb_shared_fail(owner,*owner->construction_failure);return NULL;
    }
    uint64_t current=gty_hb_shared_used(owner);
    for (;;) {
        if (bytes>UINT64_MAX-current) {gty_hb_shared_fail(owner,GTY_CAPACITY_EXCEEDED);return NULL;}
        bool exchanged;
        if (gty_hb_shared_bytes_compare_exchange(&owner->bytes,&current,current+bytes,
            memory_order_relaxed,memory_order_relaxed,&exchanged)!=SALTS_OK) abort();
        if (exchanged) break;
    }
    void *storage=NULL;
    stl_status status=owner->allocator.allocate(owner->allocator.context,bytes,&storage);
    if (status!=STL_OK || storage==NULL) {
        gty_hb_shared_fail(owner,status!=STL_OK?gty_allocation_status(status):GTY_INVALID_DATA);
        gty_hb_shared_release(owner,bytes);return NULL;
    }
    return storage;
}
static inline void gty_hb_shared_deallocate(void *context,void *storage,size_t bytes) {
    gty_hb_shared_memory *owner=context;
    owner->allocator.deallocate(owner->allocator.context,storage,bytes);
    gty_hb_shared_release(owner,bytes);
}
#endif
