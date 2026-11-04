#ifndef TRE_INSTANCE_ALLOC_H
#define TRE_INSTANCE_ALLOC_H
#include <stddef.h>
#include <tre/tre.h>

/* Local extension: one synchronous compiled instance, not a global hook.
 * Prefixes borrow their scope until compile/match work and graph release end. */
typedef struct tre_alloc_scope tre_alloc_scope_t;
tre_alloc_scope_t *tre_alloc_scope_new(const tre_allocator_t *allocator);
void tre_alloc_scope_destroy(tre_alloc_scope_t *memory);
int tre_alloc_failed(const tre_alloc_scope_t *memory);
void tre_alloc_mark_failed(tre_alloc_scope_t *memory);
void *tre_alloc_malloc(tre_alloc_scope_t *memory,size_t bytes);
void *tre_alloc_calloc(tre_alloc_scope_t *memory,size_t count,size_t bytes);
void *tre_alloc_realloc(tre_alloc_scope_t *memory,void *storage,size_t bytes);
void tre_alloc_free(void *storage);
#endif
