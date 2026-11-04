#ifndef CLEARTTY_FT_MEMORY_H
#define CLEARTTY_FT_MEMORY_H
#include "../common/allocation_internal.h"
#include <ft2build.h>
#include FT_SYSTEM_H
#include <stdlib.h>

enum { GTY_FONT_FT_BYTES = 128 * 1024 * 1024 };
typedef union gty_ft_block { long double alignment; size_t size; uint64_t padding[2]; } gty_ft_block;
/* Stable synchronous owner; never copy/move while its FT library is alive.
 * Realloc charges old+candidate and preserves the old block on rejection. */
typedef struct gty_ft_memory {
    struct FT_MemoryRec_ memory;
    stl_allocator allocator;
    size_t bytes;
    gty_status failure;
} gty_ft_memory;
static inline void *gty_ft_alloc(FT_Memory memory, long size) {
    gty_ft_memory *owner = memory->user;
    if (owner->failure != GTY_OK || size <= 0) return NULL;
    if ((size_t)size > GTY_FONT_FT_BYTES-sizeof(gty_ft_block) ||
        sizeof(gty_ft_block)+(size_t)size > GTY_FONT_FT_BYTES-owner->bytes) {
        owner->failure = GTY_CAPACITY_EXCEEDED; return NULL;
    }
    size_t total = sizeof(gty_ft_block)+(size_t)size; void *storage = NULL;
    stl_status status = owner->allocator.allocate(owner->allocator.context, total, &storage);
    if (status != STL_OK) { owner->failure = gty_allocation_status(status); return NULL; }
    if (storage == NULL) { owner->failure = GTY_INVALID_DATA; return NULL; }
    gty_ft_block *block = storage; block->size = (size_t)size; owner->bytes += total;
    return block+1;
}
static inline void gty_ft_free(FT_Memory memory, void *pointer) {
    if (pointer == NULL) return;
    gty_ft_memory *owner = memory->user; gty_ft_block *block = (gty_ft_block *)pointer-1;
    size_t bytes = sizeof(*block)+block->size;
    if (bytes > owner->bytes) abort();
    owner->allocator.deallocate(owner->allocator.context, block, bytes); owner->bytes -= bytes;
}
static inline void *gty_ft_realloc(FT_Memory memory, long old_size, long new_size, void *pointer) {
    (void)old_size;
    if (new_size <= 0) { gty_ft_free(memory, pointer); return NULL; }
    void *next = gty_ft_alloc(memory, new_size); if (next == NULL) return NULL;
    if (pointer != NULL) {
        size_t previous = ((gty_ft_block *)pointer-1)->size;
        memcpy(next, pointer, previous < (size_t)new_size ? previous : (size_t)new_size);
        gty_ft_free(memory, pointer);
    }
    return next;
}
static inline void gty_ft_memory_init(gty_ft_memory *owner, stl_allocator allocator) {
    *owner = (gty_ft_memory){.allocator = allocator};
    owner->memory = (struct FT_MemoryRec_){owner, gty_ft_alloc, gty_ft_free, gty_ft_realloc};
}
#endif
