#ifdef HAVE_CONFIG_H
#include <config.h>
#endif
#include "tre-alloc.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(TRE_USE_ALLOCA) || defined(MALLOC_DEBUGGING) || defined(TRE_USE_SYSTEM_REGEX_H)
#error The instance allocator port requires ordinary heap work and private regex_t
#endif

struct tre_alloc_scope {
  tre_allocator_t allocator;
  int failed;
};
typedef union tre_alloc_header {
  long double alignment;
  void *pointer;
  struct {
    tre_alloc_scope_t *memory;
    size_t bytes;
  } owned;
} tre_alloc_header;

tre_alloc_scope_t *tre_alloc_scope_new(const tre_allocator_t *allocator) {
  tre_alloc_scope_t *memory=allocator->allocate(allocator->context,sizeof(*memory));
  if (memory!=NULL) { memory->allocator=*allocator; memory->failed=0; }
  return memory;
}
void tre_alloc_scope_destroy(tre_alloc_scope_t *memory) {
  if (memory!=NULL) {
    tre_allocator_t allocator=memory->allocator;
    allocator.deallocate(allocator.context,memory,sizeof(*memory));
  }
}
int tre_alloc_failed(const tre_alloc_scope_t *memory) { return memory!=NULL && memory->failed; }
void tre_alloc_mark_failed(tre_alloc_scope_t *memory) { if (memory!=NULL) memory->failed=1; }

void *tre_alloc_malloc(tre_alloc_scope_t *memory,size_t bytes) {
  tre_alloc_header *header;
  size_t extent;
  if (tre_alloc_failed(memory)) return NULL;
  if (bytes>SIZE_MAX-sizeof(*header)) { tre_alloc_mark_failed(memory); return NULL; }
  extent=sizeof(*header)+bytes;
  /* NULL is selected only by standard vendor constructors. An explicit
   * allocation refusal never changes domain or retries another allocator. */
  header=memory!=NULL ? memory->allocator.allocate(memory->allocator.context,extent) : malloc(extent);
  if (header==NULL) { tre_alloc_mark_failed(memory); return NULL; }
  header->owned.memory=memory; header->owned.bytes=bytes;
  return header+1;
}
void *tre_alloc_calloc(tre_alloc_scope_t *memory,size_t count,size_t bytes) {
  void *storage;
  if (bytes!=0u && count>SIZE_MAX/bytes) { tre_alloc_mark_failed(memory); return NULL; }
  bytes*=count;
  storage=tre_alloc_malloc(memory,bytes);
  if (storage!=NULL) memset(storage,0,bytes);
  return storage;
}
void tre_alloc_free(void *storage) {
  if (storage!=NULL) {
    tre_alloc_header *header=(tre_alloc_header *)storage-1;
    tre_alloc_scope_t *memory=header->owned.memory;
    size_t extent=sizeof(*header)+header->owned.bytes;
    if (memory!=NULL) memory->allocator.deallocate(memory->allocator.context,header,extent);
    else free(header);
  }
}
void *tre_alloc_realloc(tre_alloc_scope_t *memory,void *storage,size_t bytes) {
  void *candidate;
  size_t previous;
  if (storage==NULL) return tre_alloc_malloc(memory,bytes);
  if (bytes==0u) { tre_alloc_free(storage); return NULL; }
  previous=((tre_alloc_header *)storage-1)->owned.bytes;
  memory=((tre_alloc_header *)storage-1)->owned.memory;
  candidate=tre_alloc_malloc(memory,bytes);
  if (candidate==NULL) return NULL;
  memcpy(candidate,storage,previous<bytes?previous:bytes);
  tre_alloc_free(storage);
  return candidate;
}
