#ifndef CLEARTTY_WORKSPACE_STORAGE_H
#define CLEARTTY_WORKSPACE_STORAGE_H
#include <cleartty/workspace.h>
#include "../common/owned_bytes_internal.h"
#include <cstl/vec_alloc.h>
#include <stdlib.h>

/* Format4 fixed words, excluding variable text bytes. Used for early byte
 * admission, never as an independent parser or a configurable product count. */
enum { WORKSPACE_TAB_FIXED_BYTES = 4*(2+5*CLEARTTY_SPLIT_MAX_NODES+CLEARTTY_SPLIT_MAX_PANES),
       WORKSPACE_TAB_MIN_BYTES = WORKSPACE_TAB_FIXED_BYTES+5*4+16+1,
       WORKSPACE_WINDOW_MIN_BYTES = 10*4+WORKSPACE_TAB_MIN_BYTES };
typedef struct workspace_memory { stl_allocator upstream; size_t bytes; } workspace_memory;
static inline cleartty_status workspace_storage_status(stl_status status) {
    switch (status) {
    case STL_OK: return CLEARTTY_OK;
    case STL_INVALID_ARGUMENT: return CLEARTTY_INVALID_ARGUMENT;
    case STL_OUT_OF_MEMORY: return CLEARTTY_OUT_OF_MEMORY;
    case STL_CAPACITY_EXCEEDED: return CLEARTTY_CAPACITY_EXCEEDED;
    default: return CLEARTTY_DEPENDENCY_ERROR;
    }
}
static inline stl_status workspace_metadata_allocate(void *context, size_t bytes, void **out) {
    workspace_memory *memory = context; *out = NULL;
    if (bytes > CLEARTTY_WORKSPACE_MAX_METADATA_BYTES-memory->bytes) return STL_CAPACITY_EXCEEDED;
    stl_status status = memory->upstream.allocate(memory->upstream.context, bytes, out);
    if (status == STL_OK) memory->bytes += bytes;
    return status;
}
static inline void workspace_metadata_deallocate(void *context, void *data, size_t bytes) {
    workspace_memory *memory = context;
    if (bytes > memory->bytes) abort();
    memory->upstream.deallocate(memory->upstream.context, data, bytes); memory->bytes -= bytes;
}
static inline cleartty_status workspace_vec_new(workspace_memory *memory, size_t size,
    size_t alignment, size_t count, vec_alloc_t **out) {
    if (count == 0u || count > SIZE_MAX/size || count > CLEARTTY_WORKSPACE_MAX_METADATA_BYTES/size)
        return CLEARTTY_CAPACITY_EXCEEDED;
    stl_allocator allocator = {memory, workspace_metadata_allocate, workspace_metadata_deallocate};
    vec_alloc_t *storage = NULL;
    stl_status status = vec_alloc_new_bytes(size, alignment, CLEARTTY_WORKSPACE_MAX_METADATA_BYTES/size, &allocator, &storage);
    if (status == STL_OK) status = vec_alloc_resize(storage, count);
    if (status != STL_OK) { vec_alloc_destroy(storage); return workspace_storage_status(status); }
    *out = storage; return CLEARTTY_OK;
}
cleartty_status workspace_source_wire_size(const cleartty_config_source *source, int generation, size_t *out);
stl_allocator workspace_metadata_upstream(const cleartty_workspace *workspace);
#endif
