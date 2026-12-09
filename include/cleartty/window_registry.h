#ifndef CLEARTTY_WINDOW_REGISTRY_H
#define CLEARTTY_WINDOW_REGISTRY_H
#include <cleartty/status.h>
#include <cstl/allocator.h>
#include <stdint.h>

typedef struct cleartty_window_registry cleartty_window_registry;
typedef struct cleartty_window_token { size_t slot; uint64_t id; const cleartty_window_registry *registry; } cleartty_window_token;
typedef struct cleartty_window_binding { cleartty_window_token token; void *owner; } cleartty_window_binding;

/* One GUI owner; no live copies/concurrent/reentrant mutation. Allocator context
 * and code outlive destroy; every owner/Vec/backing byte uses that allocator.
 * Explicit positive uint64 quota, checked against size/alignment domains. Slot
 * capacity is allocated once and never grows; native owner addresses are external
 * and stable. Empty output required. Failed create retains nothing and leaves
 * output NULL. No quota default, alternate allocator or automatic expansion. */
cleartty_status cleartty_window_registry_create(uint64_t limit, const stl_allocator *allocator,
    cleartty_window_registry **out);
/* NULL is empty; nonempty reservations/bindings terminate instead of discarding
 * ownership obligations. Call only after native callback/worker borrows end. */
void cleartty_window_registry_destroy(cleartty_window_registry *registry);
size_t cleartty_window_registry_capacity(const cleartty_window_registry *registry);
size_t cleartty_window_registry_used(const cleartty_window_registry *registry);

/* Reserve count>0 slots atomically, in ascending free-slot order. out has count
 * elements and cannot alias registry storage. Tokens borrow this registry and
 * expire at its destruction; cross-registry tokens reject. No allocation/callback after
 * admission. Full or ID exhaustion => CAPACITY_EXCEEDED; no changed outputs.
 * FREE -> RESERVED; IDs monotonically increase and never recycle. */
cleartty_status cleartty_window_registry_reserve(cleartty_window_registry *registry, size_t count,
    cleartty_window_token *out);
/* Publish a non-NULL address-stable owner into its reserved token. Registry
 * borrows that owner, never destroys it. RESERVED -> BOUND, no new charge. */
cleartty_status cleartty_window_registry_publish(cleartty_window_registry *registry,
    cleartty_window_token token, void *owner);
/* After native teardown/verified joins, retire exactly the expected binding.
 * NULL expected cancels only a RESERVED token. BOUND cancellation is invalid.
 * Clears binding before caller frees storage. Stale/unknown => INVALID_STATE;
 * wrong owner => INVALID_ARGUMENT; failures leave reservation intact. */
cleartty_status cleartty_window_registry_retire(cleartty_window_registry *registry,
    cleartty_window_token token, void *expected);
/* Cancel all remaining RESERVED slots only after every BOUND owner was retired.
 * Process finish uses this after partial restore callbacks have returned. */
cleartty_status cleartty_window_registry_cancel_pending(cleartty_window_registry *registry);
/* Copies current facts, never retains slot views. A free slot has id0/ownerNULL;
 * reserved has id>0/ownerNULL. lookup requires a current token and may return a
 * reserved binding. Caller pins native owner separately through use. */
cleartty_status cleartty_window_registry_inspect(const cleartty_window_registry *registry,
    size_t slot, cleartty_window_binding *out);
cleartty_status cleartty_window_registry_lookup(const cleartty_window_registry *registry,
    cleartty_window_token token, cleartty_window_binding *out);
#endif
