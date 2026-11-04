#include <cleartty/render_barrier.h>

static gty_status gty_render_observation_admit(const gty_render_observation *observation,
    bool redraw) {
    if (observation->failure != GTY_OK) return observation->failure;
    switch (observation->phase) {
    case GTY_RENDER_WORKER_RUNNING: return GTY_OK;
    case GTY_RENDER_WORKER_STOPPING: return redraw ? GTY_INVALID_STATE : GTY_OK;
    case GTY_RENDER_WORKER_NEW: case GTY_RENDER_WORKER_STOPPED: return GTY_INVALID_STATE;
    default: return GTY_INVALID_DATA;
    }
}

gty_status gty_render_barrier_wait(gty_render_barrier_backend backend,
    uint64_t after_frame, uint32_t timeout_ms) {
    if (!gty_render_barrier_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    uint64_t deadline = 0u, previous = 0u;
    if (timeout_ms != UINT32_MAX) {
        gty_status status = gty_render_barrier_backend_clock(&backend, &previous);
        if (status != GTY_OK) return status;
        if (previous > UINT64_MAX - timeout_ms) return GTY_CAPACITY_EXCEEDED;
        deadline = previous + timeout_ms;
    }
    for (;;) {
        gty_render_observation observation;
        gty_status status = gty_render_barrier_backend_observe(&backend, &observation);
        if (status != GTY_OK) return status;
        if (observation.frames > after_frame) return GTY_OK;
        status = gty_render_observation_admit(&observation, false);
        if (status != GTY_OK) return status;
        uint32_t wait_ms = UINT32_MAX;
        if (timeout_ms != UINT32_MAX) {
            uint64_t now;
            status = gty_render_barrier_backend_clock(&backend, &now);
            if (status != GTY_OK) return status;
            if (now < previous) return GTY_INVALID_DATA;
            previous = now;
            if (now >= deadline) return GTY_TIMEOUT;
            wait_ms = (uint32_t)(deadline - now); /* <= original finite timeout. */
        }
        status = gty_render_barrier_backend_wait(&backend, wait_ms);
        if (status != GTY_OK)
            return status == GTY_TIMEOUT && timeout_ms == UINT32_MAX ? GTY_INVALID_STATE : status;
    }
}

gty_status gty_render_redraw_request(gty_render_redraw_backend backend,
    uint64_t *out_after_frame) {
    if (out_after_frame == NULL || !gty_render_redraw_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    gty_render_observation observation;
    gty_status status = gty_render_redraw_backend_observe(&backend, &observation);
    if (status != GTY_OK) return status;
    status = gty_render_observation_admit(&observation, true);
    if (status != GTY_OK) return status;
    gty_render_redraw_backend_publish(&backend);
    status = gty_render_redraw_backend_wake(&backend);
    if (status == GTY_OK) *out_after_frame = observation.frames;
    return status;
}
