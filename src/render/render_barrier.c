#include <cleartty/render_barrier.h>

static cleartty_status render_observation_admit(const cleartty_render_observation *observation,
    bool redraw) {
    if (observation->failure != CLEARTTY_OK) return observation->failure;
    switch (observation->phase) {
    case CLEARTTY_RENDER_WORKER_RUNNING: return CLEARTTY_OK;
    case CLEARTTY_RENDER_WORKER_STOPPING: return redraw ? CLEARTTY_INVALID_STATE : CLEARTTY_OK;
    case CLEARTTY_RENDER_WORKER_NEW: case CLEARTTY_RENDER_WORKER_STOPPED: return CLEARTTY_INVALID_STATE;
    default: return CLEARTTY_INVALID_DATA;
    }
}

cleartty_status cleartty_render_barrier_wait(cleartty_render_barrier_backend backend,
    uint64_t after_frame, uint32_t timeout_ms) {
    if (!cleartty_render_barrier_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    uint64_t deadline = 0u, previous = 0u;
    if (timeout_ms != UINT32_MAX) {
        cleartty_status status = cleartty_render_barrier_backend_clock(&backend, &previous);
        if (status != CLEARTTY_OK) return status;
        if (previous > UINT64_MAX - timeout_ms) return CLEARTTY_CAPACITY_EXCEEDED;
        deadline = previous + timeout_ms;
    }
    for (;;) {
        cleartty_render_observation observation;
        cleartty_status status = cleartty_render_barrier_backend_observe(&backend, &observation);
        if (status != CLEARTTY_OK) return status;
        if (observation.frames > after_frame) return CLEARTTY_OK;
        status = render_observation_admit(&observation, false);
        if (status != CLEARTTY_OK) return status;
        uint32_t wait_ms = UINT32_MAX;
        if (timeout_ms != UINT32_MAX) {
            uint64_t now;
            status = cleartty_render_barrier_backend_clock(&backend, &now);
            if (status != CLEARTTY_OK) return status;
            if (now < previous) return CLEARTTY_INVALID_DATA;
            previous = now;
            if (now >= deadline) return CLEARTTY_TIMEOUT;
            wait_ms = (uint32_t)(deadline - now); /* <= original finite timeout. */
        }
        status = cleartty_render_barrier_backend_wait(&backend, wait_ms);
        if (status != CLEARTTY_OK)
            return status == CLEARTTY_TIMEOUT && timeout_ms == UINT32_MAX ? CLEARTTY_INVALID_STATE : status;
    }
}

cleartty_status cleartty_render_redraw_request(cleartty_render_redraw_backend backend,
    uint64_t *out_after_frame) {
    if (out_after_frame == NULL || !cleartty_render_redraw_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_render_observation observation;
    cleartty_status status = cleartty_render_redraw_backend_observe(&backend, &observation);
    if (status != CLEARTTY_OK) return status;
    status = render_observation_admit(&observation, true);
    if (status != CLEARTTY_OK) return status;
    cleartty_render_redraw_backend_publish(&backend);
    status = cleartty_render_redraw_backend_wake(&backend);
    if (status == CLEARTTY_OK) *out_after_frame = observation.frames;
    return status;
}
