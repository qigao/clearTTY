#ifndef CLEARTTY_SESSION_REGISTRY_INTERNAL_H
#define CLEARTTY_SESSION_REGISTRY_INTERNAL_H
#include <cleartty/session_registry.h>

/* Only Session's constructor/destructor mutate registrations. These are
 * synchronous GUI operations; no entry pointer survives a backend callback. */
bool gty_session_registry_matches(const gty_session_registry *registry, const gty_count_budget *budget);
gty_status gty_session_registry_reserve(gty_session_registry *registry, gty_session_token *out);
void gty_session_registry_publish(gty_session_registry *registry, gty_session_token token, gty_session *owner);
void gty_session_registry_unpublish(gty_session_registry *registry, gty_session_token token, gty_session *expected);
void gty_session_registry_remove(gty_session_registry *registry, gty_session_token token);
#endif
