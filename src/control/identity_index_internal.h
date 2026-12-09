#ifndef CLEARTTY_IDENTITY_INDEX_INTERNAL_H
#define CLEARTTY_IDENTITY_INDEX_INTERNAL_H
#include <cleartty/count_budget.h>
#include <cstl/vec_alloc.h>
#include <stdlib.h>
#include <string.h>

/* Shared storage protocol only. Typed owners enforce provenance, publication
 * and resource cleanup. No entry borrow crosses mutation/provider callbacks. */
typedef struct identity_entry { uint64_t id; void *owner; } identity_entry;
typedef struct identity_index {
    cleartty_count_budget *budget;
    stl_allocator allocator;
    vec_alloc_t *entries;
    uint64_t next_id;
} identity_index;
static inline cleartty_status identity_index_status(stl_status status) {
    switch (status) {
    case STL_OK: return CLEARTTY_OK;
    case STL_OUT_OF_MEMORY: return CLEARTTY_OUT_OF_MEMORY;
    case STL_CAPACITY_EXCEEDED: return CLEARTTY_CAPACITY_EXCEEDED;
    case STL_INVALID_ARGUMENT: return CLEARTTY_INVALID_ARGUMENT;
    default: return CLEARTTY_DEPENDENCY_ERROR;
    }
}
static inline cleartty_status identity_index_init(identity_index *index, cleartty_count_budget *budget,
    const stl_allocator *allocator) {
    *index = (identity_index){.budget = budget, .allocator = *allocator, .next_id = 1u};
    size_t limit = SIZE_MAX/sizeof(identity_entry);
    if (budget->limit < limit) limit = (size_t)budget->limit;
    return identity_index_status(vec_alloc_new_bytes(sizeof(identity_entry), _Alignof(identity_entry),
        limit, allocator, &index->entries));
}
static inline size_t identity_index_used(const identity_index *index) {
    return vec_size(vec_alloc_view(index->entries));
}
static inline void identity_index_destroy(identity_index *index) {
    if (identity_index_used(index) != 0u) abort();
    vec_alloc_destroy(index->entries);
}
static inline identity_entry *identity_index_find(const identity_index *index, uint64_t id) {
    if (id == 0u) return NULL;
    size_t first = 0u, last = identity_index_used(index);
    while (first < last) {
        size_t middle = first+(last-first)/2u;
        identity_entry *entry = vec_alloc_at(index->entries, middle);
        if (entry->id < id) first = middle+1u;
        else if (entry->id > id) last = middle;
        else return entry;
    }
    return NULL;
}
static inline cleartty_status identity_index_reserve(identity_index *index, uint64_t *out) {
    if (index->next_id == UINT64_MAX || identity_index_used(index) >= index->budget->limit)
        return CLEARTTY_CAPACITY_EXCEEDED;
    identity_entry entry = {.id = index->next_id};
    stl_status status = vec_alloc_push(index->entries, &entry);
    if (status != STL_OK) return identity_index_status(status);
    *out = index->next_id++; return CLEARTTY_OK;
}
static inline void identity_index_publish(identity_index *index, uint64_t id, void *owner) {
    identity_entry *entry = identity_index_find(index, id);
    if (entry == NULL || entry->owner != NULL || owner == NULL) abort();
    entry->owner = owner;
}
static inline void identity_index_unpublish(identity_index *index, uint64_t id, void *expected) {
    identity_entry *entry = identity_index_find(index, id);
    if (entry == NULL || entry->owner != expected || expected == NULL) abort();
    entry->owner = NULL;
}
static inline void identity_index_remove(identity_index *index, uint64_t id) {
    identity_entry *entry = identity_index_find(index, id);
    if (entry == NULL || entry->owner != NULL) abort();
    identity_entry *begin = vec_alloc_at(index->entries, 0u);
    size_t size = identity_index_used(index), position = (size_t)(entry-begin);
    memmove(entry, entry+1u, (size-position-1u)*sizeof(*entry));
    if (vec_alloc_resize(index->entries, size-1u) != STL_OK) abort();
}
#endif
