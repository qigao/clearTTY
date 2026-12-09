#ifndef CLEARTTY_FT_MEMORY_H
#define CLEARTTY_FT_MEMORY_H
#include "../common/allocation_internal.h"
#include <ft2build.h>
#include FT_SYSTEM_H
#include <stdlib.h>

enum { FONT_FT_BYTES = 128 * 1024 * 1024 };
typedef union ft_block { long double alignment; size_t size; uint64_t padding[2]; } ft_block;
/* Stable synchronous owner; never copy/move while its FT library is alive.
 * Realloc charges old+candidate and preserves the old block on rejection. */
typedef struct ft_memory_owner {
    struct FT_MemoryRec_ memory;
    stl_allocator allocator;
    size_t bytes;
    cleartty_status failure;
} ft_memory_owner;
static inline void *ft_alloc(FT_Memory memory, long size) {
    ft_memory_owner *owner = memory->user;
    if (owner->failure != CLEARTTY_OK || size <= 0) return NULL;
    if ((size_t)size > FONT_FT_BYTES-sizeof(ft_block) ||
        sizeof(ft_block)+(size_t)size > FONT_FT_BYTES-owner->bytes) {
        owner->failure = CLEARTTY_CAPACITY_EXCEEDED; return NULL;
    }
    size_t total = sizeof(ft_block)+(size_t)size; void *storage = NULL;
    stl_status status = owner->allocator.allocate(owner->allocator.context, total, &storage);
    if (status != STL_OK) { owner->failure = status_from_allocation(status); return NULL; }
    if (storage == NULL) { owner->failure = CLEARTTY_INVALID_DATA; return NULL; }
    ft_block *block = storage; block->size = (size_t)size; owner->bytes += total;
    return block+1;
}
static inline void ft_free(FT_Memory memory, void *pointer) {
    if (pointer == NULL) return;
    ft_memory_owner *owner = memory->user; ft_block *block = (ft_block *)pointer-1;
    size_t bytes = sizeof(*block)+block->size;
    if (bytes > owner->bytes) abort();
    owner->allocator.deallocate(owner->allocator.context, block, bytes); owner->bytes -= bytes;
}
static inline void *ft_realloc(FT_Memory memory, long old_size, long new_size, void *pointer) {
    (void)old_size;
    if (new_size <= 0) { ft_free(memory, pointer); return NULL; }
    void *next = ft_alloc(memory, new_size); if (next == NULL) return NULL;
    if (pointer != NULL) {
        size_t previous = ((ft_block *)pointer-1)->size;
        memcpy(next, pointer, previous < (size_t)new_size ? previous : (size_t)new_size);
        ft_free(memory, pointer);
    }
    return next;
}
static inline void ft_memory_init(ft_memory_owner *owner, stl_allocator allocator) {
    *owner = (ft_memory_owner){.allocator = allocator};
    owner->memory = (struct FT_MemoryRec_){owner, ft_alloc, ft_free, ft_realloc};
}
#endif
