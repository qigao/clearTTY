#include <cleartty/process.h>

void cleartty_process_record_error(cleartty_process_state *state, cleartty_status status) {
    if (state->failure == CLEARTTY_OK && status != CLEARTTY_OK) state->failure = status;
}
void cleartty_process_note_exit(cleartty_process_state *state, int code) { state->exit_code = code; }
int cleartty_process_exit_status(const cleartty_process_state *state) { return state->failure == CLEARTTY_OK ? state->exit_code : 1; }
bool cleartty_process_stopping(const cleartty_process_state *state) {
    return state->phase != CLEARTTY_PROCESS_NEW && state->phase != CLEARTTY_PROCESS_ACTIVE;
}
static bool process_admitted(cleartty_process_state *state, const cleartty_process_backend *backend, size_t capacity) {
    return state != NULL && capacity != 0u && cleartty_process_backend_valid(backend);
}
static cleartty_status process_inspect(cleartty_process_state *state, cleartty_process_backend *backend,
    size_t index, cleartty_process_window_state *out) {
    cleartty_process_window_state window = cleartty_process_backend_inspect(backend, index);
    if (window < CLEARTTY_PROCESS_WINDOW_ABSENT || window > CLEARTTY_PROCESS_WINDOW_RETIRED) {
        cleartty_process_record_error(state, CLEARTTY_INVALID_DATA); state->phase = CLEARTTY_PROCESS_BROKEN;
        return CLEARTTY_INVALID_DATA;
    }
    *out = window; return CLEARTTY_OK;
}
cleartty_status cleartty_process_collect(cleartty_process_state *state, cleartty_process_backend backend, size_t capacity) {
    if (!process_admitted(state, &backend, capacity)) return CLEARTTY_INVALID_ARGUMENT;
    if (state->phase == CLEARTTY_PROCESS_CLOSED) return CLEARTTY_OK;
    if (state->phase != CLEARTTY_PROCESS_ACTIVE || state->in_backend) return CLEARTTY_INVALID_STATE;
    for (size_t i = 0u; i < capacity; ++i) {
        cleartty_process_window_state window;
        cleartty_status status = process_inspect(state, &backend, i, &window);
        if (status != CLEARTTY_OK) return status;
        if (window == CLEARTTY_PROCESS_WINDOW_RETIRED) cleartty_process_backend_release(&backend, i);
    }
    return CLEARTTY_OK;
}
cleartty_status cleartty_process_shutdown(cleartty_process_state *state, cleartty_process_backend backend, size_t capacity) {
    if (!process_admitted(state, &backend, capacity)) return CLEARTTY_INVALID_ARGUMENT;
    if (state->phase == CLEARTTY_PROCESS_CLOSED) return state->failure;
    if (state->phase == CLEARTTY_PROCESS_CLOSING || state->phase == CLEARTTY_PROCESS_BROKEN) return CLEARTTY_INVALID_STATE;
    if (state->phase != CLEARTTY_PROCESS_FENCED) {
        state->phase = CLEARTTY_PROCESS_FENCED;
        for (size_t i = 0u; i < capacity; ++i) {
            cleartty_process_window_state window;
            cleartty_status status = process_inspect(state, &backend, i, &window);
            if (status != CLEARTTY_OK) return status;
            if (window != CLEARTTY_PROCESS_WINDOW_ABSENT) cleartty_process_backend_fence(&backend, i);
        }
    }
    if (state->in_backend) return CLEARTTY_OK;
    state->phase = CLEARTTY_PROCESS_CLOSING;
    for (size_t i = 0u; i < capacity; ++i) {
        cleartty_process_window_state window;
        cleartty_status status = process_inspect(state, &backend, i, &window);
        if (status != CLEARTTY_OK) return status;
        if (window == CLEARTTY_PROCESS_WINDOW_ABSENT) continue;
        cleartty_process_backend_close(&backend, i);
        cleartty_process_backend_release(&backend, i);
    }
    cleartty_process_record_error(state, cleartty_process_backend_finish(&backend));
    state->phase = CLEARTTY_PROCESS_CLOSED;
    return state->failure;
}
cleartty_status cleartty_process_open(cleartty_process_state *state, cleartty_process_backend backend, size_t capacity) {
    if (!process_admitted(state, &backend, capacity)) return CLEARTTY_INVALID_ARGUMENT;
    if (state->phase != CLEARTTY_PROCESS_NEW || state->in_backend || state->running) return CLEARTTY_INVALID_STATE;
    state->phase = CLEARTTY_PROCESS_ACTIVE; state->in_backend = true;
    cleartty_status status = cleartty_process_backend_open(&backend);
    state->in_backend = false;
    cleartty_process_record_error(state, status);
    if (state->phase == CLEARTTY_PROCESS_FENCED) {
        cleartty_process_record_error(state, CLEARTTY_CLOSED);
        (void)cleartty_process_shutdown(state, backend, capacity);
    }
    return state->failure;
}
int cleartty_process_run(cleartty_process_state *state, cleartty_process_backend backend, size_t capacity) {
    if (!process_admitted(state, &backend, capacity)) {
        if (state != NULL) cleartty_process_record_error(state, CLEARTTY_INVALID_ARGUMENT);
        return 1;
    }
    if (state->running || state->in_backend ||
        (state->phase != CLEARTTY_PROCESS_ACTIVE && state->phase != CLEARTTY_PROCESS_CLOSED)) {
        cleartty_process_record_error(state, CLEARTTY_INVALID_STATE); return 1;
    }
    state->running = true;
    while (state->phase == CLEARTTY_PROCESS_ACTIVE && state->failure == CLEARTTY_OK) {
        cleartty_status status = cleartty_process_collect(state, backend, capacity);
        if (status != CLEARTTY_OK) { cleartty_process_record_error(state, status); break; }
        bool more;
        state->in_backend = true;
        status = cleartty_process_backend_next(&backend, &more);
        state->in_backend = false;
        cleartty_process_record_error(state, status);
        if (state->phase == CLEARTTY_PROCESS_FENCED) (void)cleartty_process_shutdown(state, backend, capacity);
        if (status != CLEARTTY_OK || !more) break;
    }
    state->running = false;
    return cleartty_process_exit_status(state);
}
