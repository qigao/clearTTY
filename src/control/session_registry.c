#include "session_registry_internal.h"
#include "identity_index_internal.h"

struct cleartty_session_registry { identity_index index; };
size_t cleartty_session_registry_used(const cleartty_session_registry *registry) {
    if (registry == NULL) abort();
    return identity_index_used(&registry->index);
}
bool session_registry_matches(const cleartty_session_registry *registry, const cleartty_count_budget *budget) {
    return registry != NULL && registry->index.budget == budget;
}
cleartty_status cleartty_session_registry_create(cleartty_count_budget *budget, const stl_allocator *allocator,
    cleartty_session_registry **out) {
    if (budget == NULL || budget->limit == 0u || budget->used > budget->limit || out == NULL ||
        allocator == NULL || allocator->allocate == NULL || allocator->deallocate == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (*out != NULL) return CLEARTTY_INVALID_STATE;
    void *storage = NULL;
    stl_status allocated = allocator->allocate(allocator->context, sizeof(cleartty_session_registry), &storage);
    if (allocated != STL_OK) return identity_index_status(allocated);
    if (storage == NULL) return CLEARTTY_INVALID_DATA;
    cleartty_session_registry *registry = storage;
    cleartty_status status = identity_index_init(&registry->index, budget, allocator);
    if (status != CLEARTTY_OK) {
        allocator->deallocate(allocator->context, registry, sizeof(*registry)); return status;
    }
    *out = registry; return CLEARTTY_OK;
}
void cleartty_session_registry_destroy(cleartty_session_registry *registry) {
    if (registry == NULL) return;
    stl_allocator allocator = registry->index.allocator;
    identity_index_destroy(&registry->index);
    allocator.deallocate(allocator.context, registry, sizeof(*registry));
}
cleartty_status cleartty_session_registry_lookup(const cleartty_session_registry *registry,
    cleartty_session_token token, cleartty_session **out) {
    if (registry == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (token.registry != registry) return CLEARTTY_INVALID_STATE;
    identity_entry *entry = identity_index_find(&registry->index, token.id);
    if (entry == NULL || entry->owner == NULL) return CLEARTTY_INVALID_STATE;
    *out = entry->owner; return CLEARTTY_OK;
}
cleartty_status session_registry_reserve(cleartty_session_registry *registry, cleartty_session_token *out) {
    if (registry == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (out->id != 0u || out->registry != NULL) return CLEARTTY_INVALID_STATE;
    uint64_t id;
    cleartty_status status = identity_index_reserve(&registry->index, &id);
    if (status == CLEARTTY_OK) *out = (cleartty_session_token){id, registry};
    return status;
}
void session_registry_publish(cleartty_session_registry *registry, cleartty_session_token token, cleartty_session *owner) {
    if (token.registry != registry) abort();
    identity_index_publish(&registry->index, token.id, owner);
}
void session_registry_unpublish(cleartty_session_registry *registry, cleartty_session_token token, cleartty_session *expected) {
    if (token.registry != registry) abort();
    identity_index_unpublish(&registry->index, token.id, expected);
}
void session_registry_remove(cleartty_session_registry *registry, cleartty_session_token token) {
    if (token.registry != registry) abort();
    identity_index_remove(&registry->index, token.id);
}
