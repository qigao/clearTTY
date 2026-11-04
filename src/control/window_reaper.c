#include <cleartty/window_reaper.h>

static gty_status gty_window_reap_inventory(gty_window_reap_backend *backend,
    gty_window_session_inventory *out) {
    gty_window_session_inventory view;
    gty_status status = gty_window_reap_backend_inspect(backend, &view);
    if (status != GTY_OK) return status;
    if (view.slots == 0u) return GTY_INVALID_DATA;
    if (view.tabs > SIZE_MAX / view.slots) return GTY_CAPACITY_EXCEEDED;
    if (view.sessions > view.tabs * view.slots || (view.tabs == 0u) != (view.sessions == 0u))
        return GTY_INVALID_DATA;
    *out = view;
    return GTY_OK;
}

static gty_status gty_window_reap_run(gty_window_reap_backend *backend) {
    gty_window_session_inventory view;
    gty_status status = gty_window_reap_inventory(backend, &view);
    if (status != GTY_OK) return status;
    for (;;) {
        bool removed = false;
        size_t observed = 0u;
        for (size_t tab = 0u; tab < view.tabs && !removed; ++tab) {
            for (size_t slot = 0u; slot < view.slots; ++slot) {
                gty_window_session_observation observation;
                status = gty_window_reap_backend_poll(backend, tab, slot, &observation);
                if (status != GTY_OK) return status;
                if (observation.phase == GTY_WINDOW_SESSION_EMPTY) continue;
                if (observation.phase != GTY_WINDOW_SESSION_RUNNING && observation.phase != GTY_WINDOW_SESSION_EXITED)
                    return GTY_INVALID_DATA;
                if (++observed > view.sessions) return GTY_INVALID_DATA;
                if (observation.phase == GTY_WINDOW_SESSION_RUNNING) continue;
                if (view.sessions == 1u) return gty_window_reap_backend_close(backend, observation.exit_code);
                const size_t previous_count = view.sessions;
                status = gty_window_reap_backend_remove(backend, tab, slot);
                if (status != GTY_OK) return status;
                status = gty_window_reap_inventory(backend, &view);
                if (status != GTY_OK) return status;
                if (view.sessions >= previous_count) return GTY_INVALID_DATA;
                removed = true;
                break; /* No previous indices/views survive native compaction. */
            }
        }
        if (!removed) return observed == view.sessions ? GTY_OK : GTY_INVALID_DATA;
    }
}

gty_status gty_window_reap_exits(gty_window_reaper *state, gty_window_reap_backend backend) {
    if (state == NULL || !gty_window_reap_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    if (state->active) return GTY_INVALID_STATE;
    state->active = true;
    gty_status status = gty_window_reap_run(&backend);
    state->active = false;
    return status;
}
