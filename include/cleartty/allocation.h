#ifndef CLEARTTY_ALLOCATION_H
#define CLEARTTY_ALLOCATION_H
#include <cstl/allocator.h>

/* Explicit ordinary malloc-aligned heap selection. Descriptor is copied; no
 * mutable context/global hooks, retained state, quota or alternate allocator.
 * Nonzero requested bytes, exact original size on deallocate, as stl_allocator.
 * Allocation failure returns OUT_OF_MEMORY with NULL, never retries. Example:
 * render_state_init(cleartty_heap_allocator(),&state,24,80). */
stl_allocator cleartty_heap_allocator(void);
#endif
