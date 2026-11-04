#include <cleartty/tab_registry.h>
#include "identity_index_internal.h"

struct gty_tab_registry { gty_identity_index index; const gty_window_registry *windows; };
typedef enum tab_registration_phase { TAB_PENDING, TAB_PUBLISHED, TAB_CLOSING } tab_registration_phase;
struct gty_tab_registration {
    gty_tab_registry *registry;
    uint64_t id;
    gty_count_lease charge;
    gty_tab_location location;
    tab_registration_phase phase;
};
gty_status gty_tab_registry_create(gty_count_budget *budget, const gty_window_registry *windows,
    const stl_allocator *allocator, gty_tab_registry **out) {
    if (budget == NULL || windows == NULL || budget->limit == 0u || budget->used > budget->limit || out == NULL ||
        allocator == NULL || allocator->allocate == NULL || allocator->deallocate == NULL) return GTY_INVALID_ARGUMENT;
    if (*out != NULL) return GTY_INVALID_STATE;
    void *storage = NULL;
    stl_status allocated = allocator->allocate(allocator->context, sizeof(gty_tab_registry), &storage);
    if (allocated != STL_OK) return identity_index_status(allocated);
    if (storage == NULL) return GTY_INVALID_DATA;
    gty_tab_registry *registry = storage;
    registry->windows = windows;
    gty_status status = identity_index_init(&registry->index, budget, allocator);
    if (status != GTY_OK) { allocator->deallocate(allocator->context, registry, sizeof(*registry)); return status; }
    *out = registry; return GTY_OK;
}
size_t gty_tab_registry_used(const gty_tab_registry *registry) {
    if (registry == NULL) abort();
    return identity_index_used(&registry->index);
}
void gty_tab_registry_destroy(gty_tab_registry *registry) {
    if (registry == NULL) return;
    stl_allocator allocator = registry->index.allocator;
    identity_index_destroy(&registry->index);
    allocator.deallocate(allocator.context, registry, sizeof(*registry));
}
gty_status gty_tab_registry_lookup(const gty_tab_registry *registry, gty_tab_token token, gty_tab_location *out) {
    if (registry == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (token.registry != registry) return GTY_INVALID_STATE;
    gty_identity_entry *entry = identity_index_find(&registry->index, token.id);
    if (entry == NULL || entry->owner == NULL) return GTY_INVALID_STATE;
    gty_tab_registration *registration = entry->owner;
    *out = registration->location; return GTY_OK;
}
gty_status gty_tab_registration_create(gty_tab_registry *registry, gty_count_reservation *reservation,
    gty_tab_registration **out) {
    if (registry == NULL || reservation == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (*out != NULL || !gty_count_reservation_ready(reservation)) return GTY_INVALID_STATE;
    if (reservation->budget != registry->index.budget) return GTY_INVALID_ARGUMENT;
    stl_allocator allocator = registry->index.allocator; void *storage = NULL;
    stl_status allocated = allocator.allocate(allocator.context, sizeof(gty_tab_registration), &storage);
    if (allocated != STL_OK) return identity_index_status(allocated);
    if (storage == NULL) return GTY_INVALID_DATA;
    gty_tab_registration *registration = storage;
    *registration = (gty_tab_registration){.registry = registry};
    gty_status status = identity_index_reserve(&registry->index, &registration->id);
    if (status == GTY_OK) status = gty_count_reservation_take(reservation, &registration->charge);
    if (status != GTY_OK) {
        if (registration->id != 0u) identity_index_remove(&registry->index, registration->id);
        allocator.deallocate(allocator.context, registration, sizeof(*registration)); return status;
    }
    *out = registration; return GTY_OK;
}
gty_tab_token gty_tab_registration_identity(const gty_tab_registration *registration) {
    return registration != NULL ? (gty_tab_token){registration->id, registration->registry} : (gty_tab_token){0};
}
gty_status gty_tab_registration_bind(gty_tab_registration *registration, gty_window_token window, uint32_t local_id) {
    if (registration == NULL || local_id == 0u || window.registry == NULL) return GTY_INVALID_ARGUMENT;
    if (registration->phase == TAB_CLOSING || window.registry != registration->registry->windows) return GTY_INVALID_STATE;
    gty_window_binding binding;
    gty_status status = gty_window_registry_lookup(window.registry, window, &binding);
    if (status != GTY_OK || binding.owner == NULL) return GTY_INVALID_STATE;
    for (size_t i = 0u; i < identity_index_used(&registration->registry->index); ++i) {
        gty_identity_entry *entry = vec_alloc_at(registration->registry->index.entries, i);
        gty_tab_registration *other = entry->owner;
        if (other != NULL && other != registration && other->location.local_id == local_id &&
            other->location.window.id == window.id && other->location.window.registry == window.registry)
            return GTY_INVALID_STATE;
    }
    registration->location = (gty_tab_location){window, local_id};
    if (registration->phase == TAB_PENDING)
        identity_index_publish(&registration->registry->index, registration->id, registration);
    registration->phase = TAB_PUBLISHED; return GTY_OK;
}
void gty_tab_registration_close(gty_tab_registration *registration) {
    if (registration == NULL || registration->phase == TAB_CLOSING) return;
    if (registration->phase == TAB_PUBLISHED)
        identity_index_unpublish(&registration->registry->index, registration->id, registration);
    registration->phase = TAB_CLOSING;
}
void gty_tab_registration_destroy(gty_tab_registration *registration) {
    if (registration == NULL) return;
    gty_tab_registration_close(registration);
    gty_tab_registry *registry = registration->registry;
    stl_allocator allocator = registry->index.allocator;
    identity_index_remove(&registry->index, registration->id);
    gty_count_lease_release(&registration->charge);
    allocator.deallocate(allocator.context, registration, sizeof(*registration));
}
