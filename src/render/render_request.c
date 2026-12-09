#include <cleartty/render_request.h>

static cleartty_status render_request_run(cleartty_render_requests *state,
    cleartty_render_request_backend *backend, const cleartty_render_change *change,
    uint64_t *out_after_frame) {
    cleartty_status status = cleartty_render_request_backend_publish(backend, change);
    if (status != CLEARTTY_OK) return status;
    status = cleartty_render_request_backend_wake(backend);
    if (status != CLEARTTY_OK) {
        if (!cleartty_render_request_backend_cancel(backend))
            cleartty_render_request_backend_quiesce(backend, change);
        return status;
    }
    cleartty_render_ack ack = {CLEARTTY_INVALID_STATE, 0u};
    status = cleartty_render_request_backend_wait(backend, &ack);
    if (status == CLEARTTY_OK) status = ack.status;
    if (status != CLEARTTY_OK) {
        cleartty_render_request_backend_quiesce(backend, change);
        return status;
    }
    state->layout = change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT ||
        change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES;
    if (state->layout) state->source = change->layout.panes[change->layout.focused].termio;
    else if (change->kind == CLEARTTY_RENDER_CHANGE_SOURCE) state->source = change->source;
    *out_after_frame = ack.after_frame;
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_request_execute(cleartty_render_requests *state,
    cleartty_render_request_backend backend, const cleartty_render_thread_backend *active,
    const cleartty_render_change *change, uint64_t *out_after_frame) {
    if (state == NULL || change == NULL || out_after_frame == NULL ||
        !cleartty_render_request_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    if (state->active) return CLEARTTY_INVALID_STATE;
    const cleartty_render_change request = *change;
    cleartty_status status = cleartty_render_change_validate(active, state->layout, state->source, &request);
    if (status != CLEARTTY_OK) return status;
    state->active = true;
    status = render_request_run(state, &backend, &request, out_after_frame);
    state->active = false;
    return status;
}
