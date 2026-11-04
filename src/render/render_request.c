#include <cleartty/render_request.h>

static gty_status gty_render_request_run(gty_render_requests *state,
    gty_render_request_backend *backend, const gty_render_change *change,
    uint64_t *out_after_frame) {
    gty_status status = gty_render_request_backend_publish(backend, change);
    if (status != GTY_OK) return status;
    status = gty_render_request_backend_wake(backend);
    if (status != GTY_OK) {
        if (!gty_render_request_backend_cancel(backend))
            gty_render_request_backend_quiesce(backend, change);
        return status;
    }
    gty_render_ack ack = {GTY_INVALID_STATE, 0u};
    status = gty_render_request_backend_wait(backend, &ack);
    if (status == GTY_OK) status = ack.status;
    if (status != GTY_OK) {
        gty_render_request_backend_quiesce(backend, change);
        return status;
    }
    state->layout = change->kind == GTY_RENDER_CHANGE_LAYOUT ||
        change->kind == GTY_RENDER_CHANGE_LAYOUT_RESOURCES;
    if (state->layout) state->source = change->layout.panes[change->layout.focused].termio;
    else if (change->kind == GTY_RENDER_CHANGE_SOURCE) state->source = change->source;
    *out_after_frame = ack.after_frame;
    return GTY_OK;
}

gty_status gty_render_request_execute(gty_render_requests *state,
    gty_render_request_backend backend, const gty_render_thread_backend *active,
    const gty_render_change *change, uint64_t *out_after_frame) {
    if (state == NULL || change == NULL || out_after_frame == NULL ||
        !gty_render_request_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    if (state->active) return GTY_INVALID_STATE;
    const gty_render_change request = *change;
    gty_status status = gty_render_change_validate(active, state->layout, state->source, &request);
    if (status != GTY_OK) return status;
    state->active = true;
    status = gty_render_request_run(state, &backend, &request, out_after_frame);
    state->active = false;
    return status;
}
