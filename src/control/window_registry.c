#include <cleartty/window_registry.h>
#include <cstl/vec_alloc.h>
#include <stdlib.h>
#include <string.h>

typedef struct registry_slot { uint64_t id; void *owner; } registry_slot;
struct gty_window_registry {
    stl_allocator allocator;
    vec_alloc_t *slots;
    size_t capacity, used;
    uint64_t next_id;
};
static gty_status registry_status(stl_status status) {
    switch (status) {
    case STL_OK: return GTY_OK;
    case STL_OUT_OF_MEMORY: return GTY_OUT_OF_MEMORY;
    case STL_CAPACITY_EXCEEDED: return GTY_CAPACITY_EXCEEDED;
    case STL_INVALID_ARGUMENT: return GTY_INVALID_ARGUMENT;
    default: return GTY_DEPENDENCY_ERROR;
    }
}
static registry_slot *registry_at(const gty_window_registry *r, size_t slot) {
    return vec_alloc_at(r->slots, slot);
}
gty_status gty_window_registry_create(uint64_t limit, const stl_allocator *allocator,
    gty_window_registry **out) {
    if (out == NULL || allocator == NULL || allocator->allocate == NULL || allocator->deallocate == NULL || limit == 0u)
        return GTY_INVALID_ARGUMENT;
    if (*out != NULL) return GTY_INVALID_STATE;
    if (limit > SIZE_MAX / sizeof(registry_slot)) return GTY_CAPACITY_EXCEEDED;
    void *storage = NULL;
    stl_status status = allocator->allocate(allocator->context, sizeof(gty_window_registry), &storage);
    if (status != STL_OK) return registry_status(status);
    if (storage == NULL) return GTY_INVALID_DATA;
    gty_window_registry *r = storage;
    memset(r, 0, sizeof(*r)); r->allocator = *allocator; r->capacity = (size_t)limit; r->next_id = 1u;
    status = vec_alloc_new_bytes(sizeof(registry_slot), _Alignof(registry_slot), r->capacity, allocator, &r->slots);
    if (status == STL_OK) status = vec_alloc_resize(r->slots, r->capacity);
    if (status != STL_OK) {
        vec_alloc_destroy(r->slots);
        allocator->deallocate(allocator->context, r, sizeof(*r));
        return registry_status(status);
    }
    *out = r; return GTY_OK;
}
void gty_window_registry_destroy(gty_window_registry *r) {
    if (r == NULL) return;
    if (r->used != 0u) abort();
    stl_allocator allocator = r->allocator;
    vec_alloc_destroy(r->slots); allocator.deallocate(allocator.context, r, sizeof(*r));
}
size_t gty_window_registry_capacity(const gty_window_registry *r) { if (r == NULL) abort(); return r->capacity; }
size_t gty_window_registry_used(const gty_window_registry *r) { if (r == NULL) abort(); return r->used; }
gty_status gty_window_registry_reserve(gty_window_registry *r, size_t count, gty_window_token *out) {
    if (r == NULL || out == NULL || count == 0u) return GTY_INVALID_ARGUMENT;
    if (count > r->capacity - r->used || count > UINT64_MAX - r->next_id) return GTY_CAPACITY_EXCEEDED;
    size_t written = 0u;
    for (size_t i = 0u; i < r->capacity && written < count; ++i) {
        registry_slot *slot = registry_at(r, i);
        if (slot->id != 0u) continue;
        slot->id = r->next_id++;
        out[written++] = (gty_window_token){i, slot->id, r};
    }
    if (written != count) abort();
    r->used += count; return GTY_OK;
}
static gty_status registry_token(const gty_window_registry *r, gty_window_token token) {
    if (token.registry != r || token.slot >= r->capacity || token.id == 0u || registry_at(r, token.slot)->id != token.id)
        return GTY_INVALID_STATE;
    return GTY_OK;
}
gty_status gty_window_registry_publish(gty_window_registry *r, gty_window_token token, void *owner) {
    if (r == NULL || owner == NULL) return GTY_INVALID_ARGUMENT;
    gty_status status = registry_token(r, token); if (status != GTY_OK) return status;
    registry_slot *slot = registry_at(r, token.slot);
    if (slot->owner != NULL) return GTY_INVALID_STATE;
    for (size_t i = 0u; i < r->capacity; ++i)
        if (registry_at(r, i)->owner == owner) return GTY_INVALID_STATE;
    slot->owner = owner; return GTY_OK;
}
gty_status gty_window_registry_retire(gty_window_registry *r, gty_window_token token, void *expected) {
    if (r == NULL) return GTY_INVALID_ARGUMENT;
    gty_status status = registry_token(r, token); if (status != GTY_OK) return status;
    registry_slot *slot = registry_at(r, token.slot);
    if (slot->owner != expected) return GTY_INVALID_ARGUMENT;
    *slot = (registry_slot){0}; --r->used; return GTY_OK;
}
gty_status gty_window_registry_cancel_pending(gty_window_registry *r) {
    if (r == NULL) return GTY_INVALID_ARGUMENT;
    for (size_t i = 0u; i < r->capacity; ++i) if (registry_at(r, i)->owner != NULL) return GTY_INVALID_STATE;
    for (size_t i = 0u; i < r->capacity; ++i) *registry_at(r, i) = (registry_slot){0};
    r->used = 0u; return GTY_OK;
}
gty_status gty_window_registry_inspect(const gty_window_registry *r, size_t index, gty_window_binding *out) {
    if (r == NULL || out == NULL || index >= r->capacity) return GTY_INVALID_ARGUMENT;
    registry_slot *slot = registry_at(r, index);
    *out = (gty_window_binding){{index, slot->id, r}, slot->owner}; return GTY_OK;
}
gty_status gty_window_registry_lookup(const gty_window_registry *r, gty_window_token token, gty_window_binding *out) {
    if (r == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    gty_status status = registry_token(r, token);
    return status == GTY_OK ? gty_window_registry_inspect(r, token.slot, out) : status;
}
