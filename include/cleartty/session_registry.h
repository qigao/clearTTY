#ifndef CLEARTTY_SESSION_REGISTRY_H
#define CLEARTTY_SESSION_REGISTRY_H
#include <cleartty/count_budget.h>
#include <cstl/allocator.h>
#include <stddef.h>

typedef struct gty_session gty_session;
typedef struct gty_session_registry gty_session_registry;
typedef struct gty_session_token {
    uint64_t id;
    const gty_session_registry *registry;
} gty_session_token;

/* Exclusive GUI owner; no concurrent/reentrant access or live copies. The
 * initialized Session budget and allocator callbacks/context outlive destroy.
 * Storage grows with actual registrations, bounded by budget.limit and checked
 * byte domains; unused reservation units do not allocate entries. Every metadata
 * byte uses this allocator. No allocator replacement, ID recycling or retry.
 * out must initially be NULL; invalid input => INVALID_ARGUMENT, occupied output
 * => INVALID_STATE; allocation/capacity failures preserve it. Example:
 * registry_create(&sessions,&allocator,&index); create(index,&group,...). */
gty_status gty_session_registry_create(gty_count_budget *budget, const stl_allocator *allocator,
    gty_session_registry **out);
/* NULL accepted. All Sessions/constructors must have ended; nonempty is a fatal
 * ownership violation. Tokens expire here, even if storage is later reused. */
void gty_session_registry_destroy(gty_session_registry *registry);
/* Actual pending/live/closing registrations, not unused budget reservations.
 * NULL is an ownership violation. No storage view escapes. */
size_t gty_session_registry_used(const gty_session_registry *registry);
/* Copies a GUI borrow valid until Session destroy. Re-resolve after callbacks
 * that can close/move owners; a token does not retain a Session. Invalid pointers
 * => INVALID_ARGUMENT; zero/stale/foreign/pending/closing token => INVALID_STATE.
 * Error preserves output; no allocation/callback. Registry must still be alive.
 * Example: lookup(index,saved_token,&session), then poll_exit(session,&code). */
gty_status gty_session_registry_lookup(const gty_session_registry *registry,
    gty_session_token token, gty_session **out);
#endif
