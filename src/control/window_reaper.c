#include <cleartty/window_reaper.h>

static cleartty_status window_reap_inventory(cleartty_window_reap_backend *backend,
    cleartty_window_session_inventory *out) {
    cleartty_window_session_inventory view;
    cleartty_status status = cleartty_window_reap_backend_inspect(backend, &view);
    if (status != CLEARTTY_OK) return status;
    if (view.slots == 0u) return CLEARTTY_INVALID_DATA;
    if (view.tabs > SIZE_MAX / view.slots) return CLEARTTY_CAPACITY_EXCEEDED;
    if (view.sessions > view.tabs * view.slots || (view.tabs == 0u) != (view.sessions == 0u))
        return CLEARTTY_INVALID_DATA;
    *out = view;
    return CLEARTTY_OK;
}

static cleartty_status window_reap_run(cleartty_window_reap_backend *backend) {
    cleartty_window_session_inventory view;
    cleartty_status status = window_reap_inventory(backend, &view);
    if (status != CLEARTTY_OK) return status;
    for (;;) {
        bool removed = false;
        size_t observed = 0u;
        for (size_t tab = 0u; tab < view.tabs && !removed; ++tab) {
            for (size_t slot = 0u; slot < view.slots; ++slot) {
                cleartty_window_session_observation observation;
                status = cleartty_window_reap_backend_poll(backend, tab, slot, &observation);
                if (status != CLEARTTY_OK) return status;
                if (observation.phase == CLEARTTY_WINDOW_SESSION_EMPTY) continue;
                if (observation.phase != CLEARTTY_WINDOW_SESSION_RUNNING && observation.phase != CLEARTTY_WINDOW_SESSION_EXITED)
                    return CLEARTTY_INVALID_DATA;
                if (++observed > view.sessions) return CLEARTTY_INVALID_DATA;
                if (observation.phase == CLEARTTY_WINDOW_SESSION_RUNNING) continue;
                if (view.sessions == 1u) return cleartty_window_reap_backend_close(backend, observation.exit_code);
                const size_t previous_count = view.sessions;
                status = cleartty_window_reap_backend_remove(backend, tab, slot);
                if (status != CLEARTTY_OK) return status;
                status = window_reap_inventory(backend, &view);
                if (status != CLEARTTY_OK) return status;
                if (view.sessions >= previous_count) return CLEARTTY_INVALID_DATA;
                removed = true;
                break; /* No previous indices/views survive native compaction. */
            }
        }
        if (!removed) return observed == view.sessions ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
    }
}

cleartty_status cleartty_window_reap_exits(cleartty_window_reaper *state, cleartty_window_reap_backend backend) {
    if (state == NULL || !cleartty_window_reap_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    if (state->active) return CLEARTTY_INVALID_STATE;
    state->active = true;
    cleartty_status status = window_reap_run(&backend);
    state->active = false;
    return status;
}
