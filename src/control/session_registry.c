#include "session_registry_internal.h"
#include "identity_index_internal.h"

struct gty_session_registry { gty_identity_index index; };
size_t gty_session_registry_used(const gty_session_registry *registry) {
    if (registry == NULL) abort();
    return identity_index_used(&registry->index);
}
bool gty_session_registry_matches(const gty_session_registry *registry, const gty_count_budget *budget) {
    return registry != NULL && registry->index.budget == budget;
}
gty_status gty_session_registry_create(gty_count_budget *budget, const stl_allocator *allocator,
    gty_session_registry **out) {
    if (budget == NULL || budget->limit == 0u || budget->used > budget->limit || out == NULL ||
        allocator == NULL || allocator->allocate == NULL || allocator->deallocate == NULL) return GTY_INVALID_ARGUMENT;
    if (*out != NULL) return GTY_INVALID_STATE;
    void *storage = NULL;
    stl_status allocated = allocator->allocate(allocator->context, sizeof(gty_session_registry), &storage);
    if (allocated != STL_OK) return identity_index_status(allocated);
    if (storage == NULL) return GTY_INVALID_DATA;
    gty_session_registry *registry = storage;
    gty_status status = identity_index_init(&registry->index, budget, allocator);
    if (status != GTY_OK) {
        allocator->deallocate(allocator->context, registry, sizeof(*registry)); return status;
    }
    *out = registry; return GTY_OK;
}
void gty_session_registry_destroy(gty_session_registry *registry) {
    if (registry == NULL) return;
    stl_allocator allocator = registry->index.allocator;
    identity_index_destroy(&registry->index);
    allocator.deallocate(allocator.context, registry, sizeof(*registry));
}
gty_status gty_session_registry_lookup(const gty_session_registry *registry,
    gty_session_token token, gty_session **out) {
    if (registry == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (token.registry != registry) return GTY_INVALID_STATE;
    gty_identity_entry *entry = identity_index_find(&registry->index, token.id);
    if (entry == NULL || entry->owner == NULL) return GTY_INVALID_STATE;
    *out = entry->owner; return GTY_OK;
}
gty_status gty_session_registry_reserve(gty_session_registry *registry, gty_session_token *out) {
    if (registry == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (out->id != 0u || out->registry != NULL) return GTY_INVALID_STATE;
    uint64_t id;
    gty_status status = identity_index_reserve(&registry->index, &id);
    if (status == GTY_OK) *out = (gty_session_token){id, registry};
    return status;
}
void gty_session_registry_publish(gty_session_registry *registry, gty_session_token token, gty_session *owner) {
    if (token.registry != registry) abort();
    identity_index_publish(&registry->index, token.id, owner);
}
void gty_session_registry_unpublish(gty_session_registry *registry, gty_session_token token, gty_session *expected) {
    if (token.registry != registry) abort();
    identity_index_unpublish(&registry->index, token.id, expected);
}
void gty_session_registry_remove(gty_session_registry *registry, gty_session_token token) {
    if (token.registry != registry) abort();
    identity_index_remove(&registry->index, token.id);
}
