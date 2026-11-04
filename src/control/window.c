#include <cleartty/window.h>

void gty_window_fence(gty_window_state *state) { state->stopping = true; }
void gty_window_note_exit(gty_window_state *state, int code) { state->exit_code = code; }
int gty_window_exit_status(const gty_window_state *state) { return state->failure == GTY_OK ? state->exit_code : 1; }
bool gty_window_accept_work(const gty_window_state *state) {
    return !state->stopping && state->failure == GTY_OK && state->close_phase == GTY_WINDOW_CLOSE_READY;
}
static void gty_window_record_error(gty_window_state *state, gty_window_backend *backend, gty_status status) {
    if (status == GTY_OK || state->failure != GTY_OK) return;
    state->failure = status;
    state->exit_code = 1;
    gty_window_backend_report_error(backend, status);
}

gty_status gty_window_fail(gty_window_state *state, gty_window_backend backend, gty_status status) {
    if (state == NULL || !gty_window_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    if (status == GTY_OK) return GTY_OK;
    if (state->failure != GTY_OK) return state->failure;
    gty_window_record_error(state, &backend, status);
    if (state->close_phase == GTY_WINDOW_CLOSE_READY) {
        gty_status posted = gty_window_backend_request_close(&backend);
        if (posted != GTY_OK) return posted;
    }
    return state->failure;
}

gty_status gty_window_close(gty_window_state *state, gty_window_backend backend) {
    if (state == NULL || !gty_window_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    if (state->close_phase == GTY_WINDOW_CLOSE_DONE) return GTY_OK;
    if (state->close_phase != GTY_WINDOW_CLOSE_READY || state->opening) return GTY_INVALID_STATE;
    gty_window_fence(state);
    state->close_phase = GTY_WINDOW_CLOSE_ACTIVE;
    gty_status status = gty_window_backend_quiesce_ui(&backend);
    if (status == GTY_OK) status = gty_window_backend_join_render(&backend);
    if (status == GTY_OK) status = gty_window_backend_release_sessions(&backend);
    if (status == GTY_OK) status = gty_window_backend_release_graphics(&backend);
    if (status == GTY_OK) status = gty_window_backend_destroy_surface(&backend);
    if (status != GTY_OK) {
        state->close_phase = GTY_WINDOW_CLOSE_FAILED;
        gty_window_record_error(state, &backend, status);
        return status;
    }
    state->close_phase = GTY_WINDOW_CLOSE_DONE;
    return GTY_OK;
}
