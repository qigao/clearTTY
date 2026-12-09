#include <cleartty/tab_registry.h>
#include "identity_index_internal.h"

struct cleartty_tab_registry { identity_index index; const cleartty_window_registry *windows; };
typedef enum tab_registration_phase { TAB_PENDING, TAB_PUBLISHED, TAB_CLOSING } tab_registration_phase;
struct cleartty_tab_registration {
    cleartty_tab_registry *registry;
    uint64_t id;
    cleartty_count_lease charge;
    cleartty_tab_location location;
    tab_registration_phase phase;
};
cleartty_status cleartty_tab_registry_create(cleartty_count_budget *budget, const cleartty_window_registry *windows,
    const stl_allocator *allocator, cleartty_tab_registry **out) {
    if (budget == NULL || windows == NULL || budget->limit == 0u || budget->used > budget->limit || out == NULL ||
        allocator == NULL || allocator->allocate == NULL || allocator->deallocate == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (*out != NULL) return CLEARTTY_INVALID_STATE;
    void *storage = NULL;
    stl_status allocated = allocator->allocate(allocator->context, sizeof(cleartty_tab_registry), &storage);
    if (allocated != STL_OK) return identity_index_status(allocated);
    if (storage == NULL) return CLEARTTY_INVALID_DATA;
    cleartty_tab_registry *registry = storage;
    registry->windows = windows;
    cleartty_status status = identity_index_init(&registry->index, budget, allocator);
    if (status != CLEARTTY_OK) { allocator->deallocate(allocator->context, registry, sizeof(*registry)); return status; }
    *out = registry; return CLEARTTY_OK;
}
size_t cleartty_tab_registry_used(const cleartty_tab_registry *registry) {
    if (registry == NULL) abort();
    return identity_index_used(&registry->index);
}
void cleartty_tab_registry_destroy(cleartty_tab_registry *registry) {
    if (registry == NULL) return;
    stl_allocator allocator = registry->index.allocator;
    identity_index_destroy(&registry->index);
    allocator.deallocate(allocator.context, registry, sizeof(*registry));
}
cleartty_status cleartty_tab_registry_lookup(const cleartty_tab_registry *registry, cleartty_tab_token token, cleartty_tab_location *out) {
    if (registry == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (token.registry != registry) return CLEARTTY_INVALID_STATE;
    identity_entry *entry = identity_index_find(&registry->index, token.id);
    if (entry == NULL || entry->owner == NULL) return CLEARTTY_INVALID_STATE;
    cleartty_tab_registration *registration = entry->owner;
    *out = registration->location; return CLEARTTY_OK;
}
cleartty_status cleartty_tab_registration_create(cleartty_tab_registry *registry, cleartty_count_reservation *reservation,
    cleartty_tab_registration **out) {
    if (registry == NULL || reservation == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (*out != NULL || !cleartty_count_reservation_ready(reservation)) return CLEARTTY_INVALID_STATE;
    if (reservation->budget != registry->index.budget) return CLEARTTY_INVALID_ARGUMENT;
    stl_allocator allocator = registry->index.allocator; void *storage = NULL;
    stl_status allocated = allocator.allocate(allocator.context, sizeof(cleartty_tab_registration), &storage);
    if (allocated != STL_OK) return identity_index_status(allocated);
    if (storage == NULL) return CLEARTTY_INVALID_DATA;
    cleartty_tab_registration *registration = storage;
    *registration = (cleartty_tab_registration){.registry = registry};
    cleartty_status status = identity_index_reserve(&registry->index, &registration->id);
    if (status == CLEARTTY_OK) status = cleartty_count_reservation_take(reservation, &registration->charge);
    if (status != CLEARTTY_OK) {
        if (registration->id != 0u) identity_index_remove(&registry->index, registration->id);
        allocator.deallocate(allocator.context, registration, sizeof(*registration)); return status;
    }
    *out = registration; return CLEARTTY_OK;
}
cleartty_tab_token cleartty_tab_registration_identity(const cleartty_tab_registration *registration) {
    return registration != NULL ? (cleartty_tab_token){registration->id, registration->registry} : (cleartty_tab_token){0};
}
cleartty_status cleartty_tab_registration_bind(cleartty_tab_registration *registration, cleartty_window_token window, uint32_t local_id) {
    if (registration == NULL || local_id == 0u || window.registry == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (registration->phase == TAB_CLOSING || window.registry != registration->registry->windows) return CLEARTTY_INVALID_STATE;
    cleartty_window_binding binding;
    cleartty_status status = cleartty_window_registry_lookup(window.registry, window, &binding);
    if (status != CLEARTTY_OK || binding.owner == NULL) return CLEARTTY_INVALID_STATE;
    for (size_t i = 0u; i < identity_index_used(&registration->registry->index); ++i) {
        identity_entry *entry = vec_alloc_at(registration->registry->index.entries, i);
        cleartty_tab_registration *other = entry->owner;
        if (other != NULL && other != registration && other->location.local_id == local_id &&
            other->location.window.id == window.id && other->location.window.registry == window.registry)
            return CLEARTTY_INVALID_STATE;
    }
    registration->location = (cleartty_tab_location){window, local_id};
    if (registration->phase == TAB_PENDING)
        identity_index_publish(&registration->registry->index, registration->id, registration);
    registration->phase = TAB_PUBLISHED; return CLEARTTY_OK;
}
void cleartty_tab_registration_close(cleartty_tab_registration *registration) {
    if (registration == NULL || registration->phase == TAB_CLOSING) return;
    if (registration->phase == TAB_PUBLISHED)
        identity_index_unpublish(&registration->registry->index, registration->id, registration);
    registration->phase = TAB_CLOSING;
}
void cleartty_tab_registration_destroy(cleartty_tab_registration *registration) {
    if (registration == NULL) return;
    cleartty_tab_registration_close(registration);
    cleartty_tab_registry *registry = registration->registry;
    stl_allocator allocator = registry->index.allocator;
    identity_index_remove(&registry->index, registration->id);
    cleartty_count_lease_release(&registration->charge);
    allocator.deallocate(allocator.context, registration, sizeof(*registration));
}
