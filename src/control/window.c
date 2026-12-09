#include <cleartty/window.h>

void cleartty_window_fence(cleartty_window_state *state) { state->stopping = true; }
void cleartty_window_note_exit(cleartty_window_state *state, int code) { state->exit_code = code; }
int cleartty_window_exit_status(const cleartty_window_state *state) { return state->failure == CLEARTTY_OK ? state->exit_code : 1; }
bool cleartty_window_accept_work(const cleartty_window_state *state) {
    return !state->stopping && state->failure == CLEARTTY_OK && state->close_phase == CLEARTTY_WINDOW_CLOSE_READY;
}
static void window_record_error(cleartty_window_state *state, cleartty_window_backend *backend, cleartty_status status) {
    if (status == CLEARTTY_OK || state->failure != CLEARTTY_OK) return;
    state->failure = status;
    state->exit_code = 1;
    cleartty_window_backend_report_error(backend, status);
}

cleartty_status cleartty_window_fail(cleartty_window_state *state, cleartty_window_backend backend, cleartty_status status) {
    if (state == NULL || !cleartty_window_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    if (status == CLEARTTY_OK) return CLEARTTY_OK;
    if (state->failure != CLEARTTY_OK) return state->failure;
    window_record_error(state, &backend, status);
    if (state->close_phase == CLEARTTY_WINDOW_CLOSE_READY) {
        cleartty_status posted = cleartty_window_backend_request_close(&backend);
        if (posted != CLEARTTY_OK) return posted;
    }
    return state->failure;
}

cleartty_status cleartty_window_close(cleartty_window_state *state, cleartty_window_backend backend) {
    if (state == NULL || !cleartty_window_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    if (state->close_phase == CLEARTTY_WINDOW_CLOSE_DONE) return CLEARTTY_OK;
    if (state->close_phase != CLEARTTY_WINDOW_CLOSE_READY || state->opening) return CLEARTTY_INVALID_STATE;
    cleartty_window_fence(state);
    state->close_phase = CLEARTTY_WINDOW_CLOSE_ACTIVE;
    cleartty_status status = cleartty_window_backend_quiesce_ui(&backend);
    if (status == CLEARTTY_OK) status = cleartty_window_backend_join_render(&backend);
    if (status == CLEARTTY_OK) status = cleartty_window_backend_release_sessions(&backend);
    if (status == CLEARTTY_OK) status = cleartty_window_backend_release_graphics(&backend);
    if (status == CLEARTTY_OK) status = cleartty_window_backend_destroy_surface(&backend);
    if (status != CLEARTTY_OK) {
        state->close_phase = CLEARTTY_WINDOW_CLOSE_FAILED;
        window_record_error(state, &backend, status);
        return status;
    }
    state->close_phase = CLEARTTY_WINDOW_CLOSE_DONE;
    return CLEARTTY_OK;
}
