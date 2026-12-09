#include <cleartty/allocation.h>
#include <stdlib.h>

static stl_status heap_allocate(void *context, size_t bytes, void **out) {
    (void)context;
    if (out == NULL) return STL_INVALID_ARGUMENT;
    *out = NULL;
    if (bytes == 0u) return STL_INVALID_ARGUMENT;
    *out = malloc(bytes); return *out != NULL ? STL_OK : STL_OUT_OF_MEMORY;
}
static void heap_deallocate(void *context, void *data, size_t bytes) {
    (void)context; (void)bytes; free(data);
}
stl_allocator cleartty_heap_allocator(void) {
    return (stl_allocator){NULL, heap_allocate, heap_deallocate};
}
