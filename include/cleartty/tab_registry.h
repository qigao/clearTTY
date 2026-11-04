#ifndef CLEARTTY_TAB_REGISTRY_H
#define CLEARTTY_TAB_REGISTRY_H
#include <cleartty/count_budget.h>
#include <cleartty/window_registry.h>

typedef struct gty_tab_registry gty_tab_registry;
typedef struct gty_tab_registration gty_tab_registration;
typedef struct gty_tab_token { uint64_t id; const gty_tab_registry *registry; } gty_tab_token;
typedef struct gty_tab_location { gty_window_token window; uint32_t local_id; } gty_tab_location;

/* Exclusive GUI owner; no concurrent/reentrant registry/allocator operations.
 * Budget, process window registry and allocator survive destroy; budget limit is immutable. Actual-count
 * CSTL storage is bounded by this positive tab quota and checked byte domains.
 * Allocator charges registry/registrations/Vec backing/staging, not Session data.
 * out initially NULL. Invalid input => INVALID_ARGUMENT, nonempty => INVALID_STATE;
 * allocation errors propagate without publication/retry/replacement. Example:
 * registry_create(&tabs,windows,&allocator,&index); registration_create(index,&group,&tab). */
gty_status gty_tab_registry_create(gty_count_budget *budget, const gty_window_registry *windows,
    const stl_allocator *allocator, gty_tab_registry **out);
/* NULL accepted; nonempty registrations are a fatal ownership violation. */
void gty_tab_registry_destroy(gty_tab_registry *registry);
size_t gty_tab_registry_used(const gty_tab_registry *registry); /* Non-NULL owner. */
/* Copies a location, never retains a window/tab. Validate the window token and
 * current local binding before use; re-resolve after callbacks. Tokens expire
 * at registry destroy, never serialize or recycle. Pointer errors => INVALID_ARGUMENT;
 * stale/foreign/zero/pending/closing => INVALID_STATE. Error preserves output;
 * no allocation/callback. Example: lookup(index,token,&where), then resolve window. */
gty_status gty_tab_registry_lookup(const gty_tab_registry *registry, gty_tab_token token, gty_tab_location *out);

/* Unique address-stable owner; takes ONE unit from a reservation of the same
 * budget after all metadata admits. Failure preserves group/output. Registry/
 * budget survive destroy. Pending identity is not lookup-visible. Errors as
 * create above; empty/exhausted group => INVALID_STATE. No native resource is
 * constructed here. Example: create(index,&group,&tab); create_child(); bind(...).
 * Candidate native record copies BORROW this owner until their ACK commit. */
gty_status gty_tab_registration_create(gty_tab_registry *registry, gty_count_reservation *reservation,
    gty_tab_registration **out);
gty_tab_token gty_tab_registration_identity(const gty_tab_registration *registration); /* NULL => empty. */
/* Publish pending identity or relocate a published one, allocation/callback-free.
 * window must currently resolve to a bound owner; local_id positive. Invalid
 * pointers/ID => INVALID_ARGUMENT; closing/foreign/stale/unbound window or an
 * already bound window/local-ID pair => INVALID_STATE.
 * Error preserves binding. Owner performs this at ACK before native callbacks;
 * same registry/identity survives whole-tab detach. Example: bind(tab,window,1). */
gty_status gty_tab_registration_bind(gty_tab_registration *registration, gty_window_token window, uint32_t local_id);
/* NULL accepted, idempotent. Hide lookup BEFORE destroying Sessions; lease stays
 * charged. No allocation/callback. Closing registration cannot bind again. */
void gty_tab_registration_close(gty_tab_registration *registration);
/* NULL accepted. Caller first ends render/native borrows and destroys this
 * tab's Sessions, then destroys registration. Removes identity and releases its
 * count unit/storage once; pending failure uses the same destructor. */
void gty_tab_registration_destroy(gty_tab_registration *registration);
#endif
