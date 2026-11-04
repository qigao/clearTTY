#ifndef CLEARTTY_IDENTITY_INDEX_INTERNAL_H
#define CLEARTTY_IDENTITY_INDEX_INTERNAL_H
#include <cleartty/count_budget.h>
#include <cstl/vec_alloc.h>
#include <stdlib.h>
#include <string.h>

/* Shared storage protocol only. Typed owners enforce provenance, publication
 * and resource cleanup. No entry borrow crosses mutation/provider callbacks. */
typedef struct gty_identity_entry { uint64_t id; void *owner; } gty_identity_entry;
typedef struct gty_identity_index {
    gty_count_budget *budget;
    stl_allocator allocator;
    vec_alloc_t *entries;
    uint64_t next_id;
} gty_identity_index;
static inline gty_status identity_index_status(stl_status status) {
    switch (status) {
    case STL_OK: return GTY_OK;
    case STL_OUT_OF_MEMORY: return GTY_OUT_OF_MEMORY;
    case STL_CAPACITY_EXCEEDED: return GTY_CAPACITY_EXCEEDED;
    case STL_INVALID_ARGUMENT: return GTY_INVALID_ARGUMENT;
    default: return GTY_DEPENDENCY_ERROR;
    }
}
static inline gty_status identity_index_init(gty_identity_index *index, gty_count_budget *budget,
    const stl_allocator *allocator) {
    *index = (gty_identity_index){.budget = budget, .allocator = *allocator, .next_id = 1u};
    size_t limit = SIZE_MAX/sizeof(gty_identity_entry);
    if (budget->limit < limit) limit = (size_t)budget->limit;
    return identity_index_status(vec_alloc_new_bytes(sizeof(gty_identity_entry), _Alignof(gty_identity_entry),
        limit, allocator, &index->entries));
}
static inline size_t identity_index_used(const gty_identity_index *index) {
    return vec_size(vec_alloc_view(index->entries));
}
static inline void identity_index_destroy(gty_identity_index *index) {
    if (identity_index_used(index) != 0u) abort();
    vec_alloc_destroy(index->entries);
}
static inline gty_identity_entry *identity_index_find(const gty_identity_index *index, uint64_t id) {
    if (id == 0u) return NULL;
    size_t first = 0u, last = identity_index_used(index);
    while (first < last) {
        size_t middle = first+(last-first)/2u;
        gty_identity_entry *entry = vec_alloc_at(index->entries, middle);
        if (entry->id < id) first = middle+1u;
        else if (entry->id > id) last = middle;
        else return entry;
    }
    return NULL;
}
static inline gty_status identity_index_reserve(gty_identity_index *index, uint64_t *out) {
    if (index->next_id == UINT64_MAX || identity_index_used(index) >= index->budget->limit)
        return GTY_CAPACITY_EXCEEDED;
    gty_identity_entry entry = {.id = index->next_id};
    stl_status status = vec_alloc_push(index->entries, &entry);
    if (status != STL_OK) return identity_index_status(status);
    *out = index->next_id++; return GTY_OK;
}
static inline void identity_index_publish(gty_identity_index *index, uint64_t id, void *owner) {
    gty_identity_entry *entry = identity_index_find(index, id);
    if (entry == NULL || entry->owner != NULL || owner == NULL) abort();
    entry->owner = owner;
}
static inline void identity_index_unpublish(gty_identity_index *index, uint64_t id, void *expected) {
    gty_identity_entry *entry = identity_index_find(index, id);
    if (entry == NULL || entry->owner != expected || expected == NULL) abort();
    entry->owner = NULL;
}
static inline void identity_index_remove(gty_identity_index *index, uint64_t id) {
    gty_identity_entry *entry = identity_index_find(index, id);
    if (entry == NULL || entry->owner != NULL) abort();
    gty_identity_entry *begin = vec_alloc_at(index->entries, 0u);
    size_t size = identity_index_used(index), position = (size_t)(entry-begin);
    memmove(entry, entry+1u, (size-position-1u)*sizeof(*entry));
    if (vec_alloc_resize(index->entries, size-1u) != STL_OK) abort();
}
#endif
