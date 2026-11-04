#ifndef CLEARTTY_ALLOCATION_FIXTURE_H
#define CLEARTTY_ALLOCATION_FIXTURE_H
#include <cleartty/allocation.h>
#include <stdint.h>
#include <stdlib.h>

/* FreeType discovery keeps modules and two faces live at once. This is the
 * test probe record bound, not a product quota. */
#ifndef ALLOCATION_TEST_BLOCKS
#define ALLOCATION_TEST_BLOCKS 512
#endif
typedef struct allocation_block { void *data; size_t bytes; } allocation_block;
/* One allocation caller at a time. Native constructor tests hand this context
 * to their worker, then join before inspection/destruction. No concurrent reads. */
typedef struct allocation_probe {
    allocation_block blocks[ALLOCATION_TEST_BLOCKS];
    size_t calls, fail_at, used, peak, limit, live;
    stl_status failure;
} allocation_probe;
static stl_status allocation_probe_allocate(void *self, size_t bytes, void **out) {
    allocation_probe *probe = self; *out = NULL;
    ++probe->calls;
    if (probe->calls == probe->fail_at) return probe->failure;
    if (bytes == 0u) return STL_INVALID_ARGUMENT;
    if (bytes > probe->limit-probe->used) return STL_CAPACITY_EXCEEDED;
    size_t slot = 0u;
    while (slot < ALLOCATION_TEST_BLOCKS && probe->blocks[slot].data != NULL) ++slot;
    if (slot == ALLOCATION_TEST_BLOCKS) abort();
    void *data = malloc(bytes); if (data == NULL) return STL_OUT_OF_MEMORY;
    probe->blocks[slot] = (allocation_block){data, bytes}; ++probe->live;
    probe->used += bytes; if (probe->used > probe->peak) probe->peak = probe->used;
    *out = data; return STL_OK;
}
static void allocation_probe_deallocate(void *self, void *data, size_t bytes) {
    allocation_probe *probe = self; size_t slot = 0u;
    while (slot < ALLOCATION_TEST_BLOCKS && probe->blocks[slot].data != data) ++slot;
    if (slot == ALLOCATION_TEST_BLOCKS || probe->blocks[slot].bytes != bytes || probe->used < bytes || probe->live == 0u) abort();
    probe->blocks[slot] = (allocation_block){0}; --probe->live;
    free(data); probe->used -= bytes;
}
static stl_allocator allocation_probe_allocator(allocation_probe *probe) {
    return (stl_allocator){probe, allocation_probe_allocate, allocation_probe_deallocate};
}
#endif
