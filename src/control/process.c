#include <cleartty/process.h>

void gty_process_record_error(gty_process_state *state, gty_status status) {
    if (state->failure == GTY_OK && status != GTY_OK) state->failure = status;
}
void gty_process_note_exit(gty_process_state *state, int code) { state->exit_code = code; }
int gty_process_exit_status(const gty_process_state *state) { return state->failure == GTY_OK ? state->exit_code : 1; }
bool gty_process_stopping(const gty_process_state *state) {
    return state->phase != GTY_PROCESS_NEW && state->phase != GTY_PROCESS_ACTIVE;
}
static bool gty_process_admitted(gty_process_state *state, const gty_process_backend *backend, size_t capacity) {
    return state != NULL && capacity != 0u && gty_process_backend_valid(backend);
}
static gty_status gty_process_inspect(gty_process_state *state, gty_process_backend *backend,
    size_t index, gty_process_window_state *out) {
    gty_process_window_state window = gty_process_backend_inspect(backend, index);
    if (window < GTY_PROCESS_WINDOW_ABSENT || window > GTY_PROCESS_WINDOW_RETIRED) {
        gty_process_record_error(state, GTY_INVALID_DATA); state->phase = GTY_PROCESS_BROKEN;
        return GTY_INVALID_DATA;
    }
    *out = window; return GTY_OK;
}
gty_status gty_process_collect(gty_process_state *state, gty_process_backend backend, size_t capacity) {
    if (!gty_process_admitted(state, &backend, capacity)) return GTY_INVALID_ARGUMENT;
    if (state->phase == GTY_PROCESS_CLOSED) return GTY_OK;
    if (state->phase != GTY_PROCESS_ACTIVE || state->in_backend) return GTY_INVALID_STATE;
    for (size_t i = 0u; i < capacity; ++i) {
        gty_process_window_state window;
        gty_status status = gty_process_inspect(state, &backend, i, &window);
        if (status != GTY_OK) return status;
        if (window == GTY_PROCESS_WINDOW_RETIRED) gty_process_backend_release(&backend, i);
    }
    return GTY_OK;
}
gty_status gty_process_shutdown(gty_process_state *state, gty_process_backend backend, size_t capacity) {
    if (!gty_process_admitted(state, &backend, capacity)) return GTY_INVALID_ARGUMENT;
    if (state->phase == GTY_PROCESS_CLOSED) return state->failure;
    if (state->phase == GTY_PROCESS_CLOSING || state->phase == GTY_PROCESS_BROKEN) return GTY_INVALID_STATE;
    if (state->phase != GTY_PROCESS_FENCED) {
        state->phase = GTY_PROCESS_FENCED;
        for (size_t i = 0u; i < capacity; ++i) {
            gty_process_window_state window;
            gty_status status = gty_process_inspect(state, &backend, i, &window);
            if (status != GTY_OK) return status;
            if (window != GTY_PROCESS_WINDOW_ABSENT) gty_process_backend_fence(&backend, i);
        }
    }
    if (state->in_backend) return GTY_OK;
    state->phase = GTY_PROCESS_CLOSING;
    for (size_t i = 0u; i < capacity; ++i) {
        gty_process_window_state window;
        gty_status status = gty_process_inspect(state, &backend, i, &window);
        if (status != GTY_OK) return status;
        if (window == GTY_PROCESS_WINDOW_ABSENT) continue;
        gty_process_backend_close(&backend, i);
        gty_process_backend_release(&backend, i);
    }
    gty_process_record_error(state, gty_process_backend_finish(&backend));
    state->phase = GTY_PROCESS_CLOSED;
    return state->failure;
}
gty_status gty_process_open(gty_process_state *state, gty_process_backend backend, size_t capacity) {
    if (!gty_process_admitted(state, &backend, capacity)) return GTY_INVALID_ARGUMENT;
    if (state->phase != GTY_PROCESS_NEW || state->in_backend || state->running) return GTY_INVALID_STATE;
    state->phase = GTY_PROCESS_ACTIVE; state->in_backend = true;
    gty_status status = gty_process_backend_open(&backend);
    state->in_backend = false;
    gty_process_record_error(state, status);
    if (state->phase == GTY_PROCESS_FENCED) {
        gty_process_record_error(state, GTY_CLOSED);
        (void)gty_process_shutdown(state, backend, capacity);
    }
    return state->failure;
}
int gty_process_run(gty_process_state *state, gty_process_backend backend, size_t capacity) {
    if (!gty_process_admitted(state, &backend, capacity)) {
        if (state != NULL) gty_process_record_error(state, GTY_INVALID_ARGUMENT);
        return 1;
    }
    if (state->running || state->in_backend ||
        (state->phase != GTY_PROCESS_ACTIVE && state->phase != GTY_PROCESS_CLOSED)) {
        gty_process_record_error(state, GTY_INVALID_STATE); return 1;
    }
    state->running = true;
    while (state->phase == GTY_PROCESS_ACTIVE && state->failure == GTY_OK) {
        gty_status status = gty_process_collect(state, backend, capacity);
        if (status != GTY_OK) { gty_process_record_error(state, status); break; }
        bool more;
        state->in_backend = true;
        status = gty_process_backend_next(&backend, &more);
        state->in_backend = false;
        gty_process_record_error(state, status);
        if (state->phase == GTY_PROCESS_FENCED) (void)gty_process_shutdown(state, backend, capacity);
        if (status != GTY_OK || !more) break;
    }
    state->running = false;
    return gty_process_exit_status(state);
}
