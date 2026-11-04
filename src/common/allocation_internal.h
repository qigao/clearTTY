#ifndef CLEARTTY_ALLOCATION_INTERNAL_H
#define CLEARTTY_ALLOCATION_INTERNAL_H
#include <cleartty/allocation.h>
#include <cleartty/status.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

/* Fixed blocks/arrays only; selected allocator owns every byte. No growth or
 * container algorithm, fallback or retained entry view. Outputs initially empty. */
static inline bool gty_allocator_valid(stl_allocator allocator) {
    return allocator.allocate != NULL && allocator.deallocate != NULL;
}
static inline gty_status gty_allocation_status(stl_status status) {
    switch (status) {
    case STL_OK: return GTY_OK;
    case STL_OUT_OF_MEMORY: return GTY_OUT_OF_MEMORY;
    case STL_CAPACITY_EXCEEDED: return GTY_CAPACITY_EXCEEDED;
    case STL_INVALID_ARGUMENT: return GTY_INVALID_ARGUMENT;
    default: return GTY_DEPENDENCY_ERROR;
    }
}
static inline gty_status gty_array_allocate(stl_allocator allocator, size_t count, size_t size,
    void **out, size_t *out_bytes) {
    if (count == 0u || size == 0u || count > SIZE_MAX/size) return GTY_CAPACITY_EXCEEDED;
    size_t bytes = count*size; void *storage = NULL;
    stl_status status = allocator.allocate(allocator.context, bytes, &storage);
    if (status != STL_OK) return gty_allocation_status(status);
    if (storage == NULL) return GTY_INVALID_DATA;
    memset(storage, 0, bytes); *out = storage; *out_bytes = bytes; return GTY_OK;
}
#endif
