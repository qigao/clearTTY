#ifndef CLEARTTY_WINDOW_REGISTRY_H
#define CLEARTTY_WINDOW_REGISTRY_H
#include <cleartty/status.h>
#include <cstl/allocator.h>
#include <stdint.h>

typedef struct gty_window_registry gty_window_registry;
typedef struct gty_window_token { size_t slot; uint64_t id; const gty_window_registry *registry; } gty_window_token;
typedef struct gty_window_binding { gty_window_token token; void *owner; } gty_window_binding;

/* One GUI owner; no live copies/concurrent/reentrant mutation. Allocator context
 * and code outlive destroy; every owner/Vec/backing byte uses that allocator.
 * Explicit positive uint64 quota, checked against size/alignment domains. Slot
 * capacity is allocated once and never grows; native owner addresses are external
 * and stable. Empty output required. Failed create retains nothing and leaves
 * output NULL. No quota default, alternate allocator or automatic expansion. */
gty_status gty_window_registry_create(uint64_t limit, const stl_allocator *allocator,
    gty_window_registry **out);
/* NULL is empty; nonempty reservations/bindings terminate instead of discarding
 * ownership obligations. Call only after native callback/worker borrows end. */
void gty_window_registry_destroy(gty_window_registry *registry);
size_t gty_window_registry_capacity(const gty_window_registry *registry);
size_t gty_window_registry_used(const gty_window_registry *registry);

/* Reserve count>0 slots atomically, in ascending free-slot order. out has count
 * elements and cannot alias registry storage. Tokens borrow this registry and
 * expire at its destruction; cross-registry tokens reject. No allocation/callback after
 * admission. Full or ID exhaustion => CAPACITY_EXCEEDED; no changed outputs.
 * FREE -> RESERVED; IDs monotonically increase and never recycle. */
gty_status gty_window_registry_reserve(gty_window_registry *registry, size_t count,
    gty_window_token *out);
/* Publish a non-NULL address-stable owner into its reserved token. Registry
 * borrows that owner, never destroys it. RESERVED -> BOUND, no new charge. */
gty_status gty_window_registry_publish(gty_window_registry *registry,
    gty_window_token token, void *owner);
/* After native teardown/verified joins, retire exactly the expected binding.
 * NULL expected cancels only a RESERVED token. BOUND cancellation is invalid.
 * Clears binding before caller frees storage. Stale/unknown => INVALID_STATE;
 * wrong owner => INVALID_ARGUMENT; failures leave reservation intact. */
gty_status gty_window_registry_retire(gty_window_registry *registry,
    gty_window_token token, void *expected);
/* Cancel all remaining RESERVED slots only after every BOUND owner was retired.
 * Process finish uses this after partial restore callbacks have returned. */
gty_status gty_window_registry_cancel_pending(gty_window_registry *registry);
/* Copies current facts, never retains slot views. A free slot has id0/ownerNULL;
 * reserved has id>0/ownerNULL. lookup requires a current token and may return a
 * reserved binding. Caller pins native owner separately through use. */
gty_status gty_window_registry_inspect(const gty_window_registry *registry,
    size_t slot, gty_window_binding *out);
gty_status gty_window_registry_lookup(const gty_window_registry *registry,
    gty_window_token token, gty_window_binding *out);
#endif
