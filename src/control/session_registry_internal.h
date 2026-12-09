#ifndef CLEARTTY_SESSION_REGISTRY_INTERNAL_H
#define CLEARTTY_SESSION_REGISTRY_INTERNAL_H
#include <cleartty/session_registry.h>

/* Only Session's constructor/destructor mutate registrations. These are
 * synchronous GUI operations; no entry pointer survives a backend callback. */
bool session_registry_matches(const cleartty_session_registry *registry, const cleartty_count_budget *budget);
cleartty_status session_registry_reserve(cleartty_session_registry *registry, cleartty_session_token *out);
void session_registry_publish(cleartty_session_registry *registry, cleartty_session_token token, cleartty_session *owner);
void session_registry_unpublish(cleartty_session_registry *registry, cleartty_session_token token, cleartty_session *expected);
void session_registry_remove(cleartty_session_registry *registry, cleartty_session_token token);
#endif
