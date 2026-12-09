#ifndef CLEARTTY_TAB_REGISTRY_H
#define CLEARTTY_TAB_REGISTRY_H
#include <cleartty/count_budget.h>
#include <cleartty/window_registry.h>

typedef struct cleartty_tab_registry cleartty_tab_registry;
typedef struct cleartty_tab_registration cleartty_tab_registration;
typedef struct cleartty_tab_token { uint64_t id; const cleartty_tab_registry *registry; } cleartty_tab_token;
typedef struct cleartty_tab_location { cleartty_window_token window; uint32_t local_id; } cleartty_tab_location;

/* Exclusive GUI owner; no concurrent/reentrant registry/allocator operations.
 * Budget, process window registry and allocator survive destroy; budget limit is immutable. Actual-count
 * CSTL storage is bounded by this positive tab quota and checked byte domains.
 * Allocator charges registry/registrations/Vec backing/staging, not Session data.
 * out initially NULL. Invalid input => INVALID_ARGUMENT, nonempty => INVALID_STATE;
 * allocation errors propagate without publication/retry/replacement. Example:
 * registry_create(&tabs,windows,&allocator,&index); registration_create(index,&group,&tab). */
cleartty_status cleartty_tab_registry_create(cleartty_count_budget *budget, const cleartty_window_registry *windows,
    const stl_allocator *allocator, cleartty_tab_registry **out);
/* NULL accepted; nonempty registrations are a fatal ownership violation. */
void cleartty_tab_registry_destroy(cleartty_tab_registry *registry);
size_t cleartty_tab_registry_used(const cleartty_tab_registry *registry); /* Non-NULL owner. */
/* Copies a location, never retains a window/tab. Validate the window token and
 * current local binding before use; re-resolve after callbacks. Tokens expire
 * at registry destroy, never serialize or recycle. Pointer errors => INVALID_ARGUMENT;
 * stale/foreign/zero/pending/closing => INVALID_STATE. Error preserves output;
 * no allocation/callback. Example: lookup(index,token,&where), then resolve window. */
cleartty_status cleartty_tab_registry_lookup(const cleartty_tab_registry *registry, cleartty_tab_token token, cleartty_tab_location *out);

/* Unique address-stable owner; takes ONE unit from a reservation of the same
 * budget after all metadata admits. Failure preserves group/output. Registry/
 * budget survive destroy. Pending identity is not lookup-visible. Errors as
 * create above; empty/exhausted group => INVALID_STATE. No native resource is
 * constructed here. Example: create(index,&group,&tab); create_child(); bind(...).
 * Candidate native record copies BORROW this owner until their ACK commit. */
cleartty_status cleartty_tab_registration_create(cleartty_tab_registry *registry, cleartty_count_reservation *reservation,
    cleartty_tab_registration **out);
cleartty_tab_token cleartty_tab_registration_identity(const cleartty_tab_registration *registration); /* NULL => empty. */
/* Publish pending identity or relocate a published one, allocation/callback-free.
 * window must currently resolve to a bound owner; local_id positive. Invalid
 * pointers/ID => INVALID_ARGUMENT; closing/foreign/stale/unbound window or an
 * already bound window/local-ID pair => INVALID_STATE.
 * Error preserves binding. Owner performs this at ACK before native callbacks;
 * same registry/identity survives whole-tab detach. Example: bind(tab,window,1). */
cleartty_status cleartty_tab_registration_bind(cleartty_tab_registration *registration, cleartty_window_token window, uint32_t local_id);
/* NULL accepted, idempotent. Hide lookup BEFORE destroying Sessions; lease stays
 * charged. No allocation/callback. Closing registration cannot bind again. */
void cleartty_tab_registration_close(cleartty_tab_registration *registration);
/* NULL accepted. Caller first ends render/native borrows and destroys this
 * tab's Sessions, then destroys registration. Removes identity and releases its
 * count unit/storage once; pending failure uses the same destructor. */
void cleartty_tab_registration_destroy(cleartty_tab_registration *registration);
#endif
