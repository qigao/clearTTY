#include <cleartty/render_worker.h>

static bool gty_render_worker_port_valid(const gty_render_worker_backend *backend) {
    /* The nonblocking owner has no wait callback. The blocking adapter
     * separately requires the complete CMeta interface. */
    return backend->self != NULL && backend->vtable != NULL &&
        backend->vtable->running != NULL && backend->vtable->take != NULL &&
        backend->vtable->ack != NULL && backend->vtable->redraw != NULL &&
        backend->vtable->take_redraw != NULL && backend->vtable->presented != NULL &&
        backend->vtable->ready != NULL && backend->vtable->fail != NULL &&
        backend->vtable->finish != NULL;
}

static gty_status gty_render_worker_ready(gty_render_worker *worker, gty_status operation) {
    gty_status notification = gty_render_worker_backend_ready(&worker->backend, operation);
    worker->ready = operation == GTY_OK && notification == GTY_OK;
    return operation == GTY_OK ? notification : operation;
}

/* Called only during an admitted dispatch, including after partial entry.
 * Disable admission before callbacks and retire the original borrows last. */
static gty_status gty_render_worker_finish(gty_render_worker *worker, gty_status status) {
    worker->active = false;
    if (status != GTY_OK) gty_render_worker_backend_fail(&worker->backend, status);
    gty_render_pipeline_leave(worker->pipeline);
    gty_status terminal = status == GTY_OK ? GTY_INVALID_STATE : status;
    gty_render_worker_backend_finish(&worker->backend, worker->ready ? GTY_OK : terminal, terminal);
    worker->pipeline = NULL;
    worker->scene = NULL;
    worker->backend = (gty_render_worker_backend){0};
    worker->busy = false;
    return status;
}

gty_status gty_render_worker_start(gty_render_worker *worker,
    gty_render_pipeline *pipeline, gty_render_scene *scene,
    const gty_render_layout *initial_layout, uint32_t clear_rgba,
    gty_render_worker_backend backend) {
    if (worker == NULL || pipeline == NULL || scene == NULL ||
        !gty_render_worker_port_valid(&backend)) return GTY_INVALID_ARGUMENT;
    if (worker->started || worker->ready || pipeline->started || pipeline->entered ||
        pipeline->failed || pipeline->frame_prepared || pipeline->state.cells == NULL ||
        scene->failed || scene->source == NULL || scene->layout.count != 0u ||
        !gty_render_source_backend_valid(&scene->backend)) return GTY_INVALID_STATE;
    gty_render_layout layout;
    if (initial_layout != NULL) {
        layout = *initial_layout;
        gty_status status = gty_render_layout_validate(&layout);
        if (status != GTY_OK) return status;
        if (layout.rows != pipeline->state.rows || layout.cols != pipeline->state.cols)
            return GTY_INVALID_ARGUMENT;
    }
    worker->started = true;
    worker->active = true;
    worker->busy = true;
    worker->pipeline = pipeline;
    worker->scene = scene;
    worker->backend = backend;
    worker->clear_rgba = clear_rgba;
    gty_status status = initial_layout != NULL ? gty_render_scene_set_layout(scene, &layout) : GTY_OK;
    if (status == GTY_OK) status = gty_render_pipeline_enter(pipeline);
    if (initial_layout == NULL || status != GTY_OK)
        status = gty_render_worker_ready(worker, status);
    if (status != GTY_OK) return gty_render_worker_finish(worker, status);
    worker->busy = false;
    return GTY_OK;
}

static gty_status gty_render_worker_frame(gty_render_worker *worker, uint32_t *out_ms) {
    gty_render_worker_backend *backend = &worker->backend;
    gty_render_worker_change request;
    if (gty_render_worker_backend_take(backend, &request)) {
        gty_status operation = gty_render_pipeline_apply(worker->pipeline, worker->scene, &request.change);
        gty_render_worker_backend_redraw(backend);
        gty_status notification = gty_render_worker_backend_ack(backend, operation, request.after_frame);
        if (operation != GTY_OK) return operation;
        if (notification != GTY_OK) return notification;
        if (request.change.theme.count != 0u) worker->clear_rgba = request.change.theme.colors.background;
    }
    gty_status status = gty_render_pipeline_prepare(worker->pipeline, worker->scene);
    if (status != GTY_OK) return status;
    bool force = gty_render_worker_backend_take_redraw(backend);
    gty_render_frame_result frame;
    status = gty_render_pipeline_present(worker->pipeline, force, worker->clear_rgba, &frame);
    if (status != GTY_OK) return status;
    if (frame.presented) {
        status = gty_render_worker_backend_presented(backend, &frame);
        if (status != GTY_OK) return status;
        if (!worker->ready) {
            status = gty_render_worker_ready(worker, GTY_OK);
            if (status != GTY_OK) return status;
        }
    }
    return gty_render_pipeline_next_delay(worker->pipeline, out_ms);
}

gty_status gty_render_worker_tick(gty_render_worker *worker, gty_render_tick_result *out_result) {
    if (worker == NULL || out_result == NULL) return GTY_INVALID_ARGUMENT;
    if (!worker->active || worker->busy) return GTY_INVALID_STATE;
    worker->busy = true;
    gty_render_tick_result result = {false, UINT32_MAX};
    if (!gty_render_worker_backend_running(&worker->backend)) {
        gty_render_worker_finish(worker, GTY_OK);
        *out_result = result;
        return GTY_OK;
    }
    gty_status status = gty_render_worker_frame(worker, &result.delay_ms);
    if (status != GTY_OK) return gty_render_worker_finish(worker, status);
    result.active = true;
    worker->busy = false;
    *out_result = result;
    return GTY_OK;
}

gty_status gty_render_worker_end(gty_render_worker *worker, gty_status status) {
    if (worker == NULL) return GTY_INVALID_ARGUMENT;
    if (!worker->active || worker->busy) return GTY_INVALID_STATE;
    worker->busy = true;
    return gty_render_worker_finish(worker, status);
}

gty_status gty_render_worker_run(gty_render_worker *worker,
    gty_render_pipeline *pipeline, gty_render_scene *scene,
    const gty_render_layout *initial_layout, uint32_t clear_rgba,
    gty_render_worker_backend backend) {
    if (!gty_render_worker_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    gty_status status = gty_render_worker_start(worker, pipeline, scene, initial_layout, clear_rgba, backend);
    if (status != GTY_OK) return status;
    for (;;) {
        gty_render_tick_result tick;
        status = gty_render_worker_tick(worker, &tick);
        if (status != GTY_OK || !tick.active) return status;
        worker->busy = true;
        status = gty_render_worker_backend_wait(&worker->backend, tick.delay_ms);
        if (status == GTY_TIMEOUT && tick.delay_ms != UINT32_MAX) {
            gty_render_worker_backend_redraw(&worker->backend);
            status = GTY_OK;
        } else if (status == GTY_TIMEOUT) status = GTY_INVALID_STATE;
        if (status != GTY_OK) return gty_render_worker_finish(worker, status);
        worker->busy = false;
    }
}

gty_status gty_render_worker_stop(gty_render_stop_backend backend) {
    if (!gty_render_stop_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    gty_render_worker_phase previous = GTY_RENDER_WORKER_NEW;
    gty_status status = gty_render_stop_backend_fence(&backend, &previous);
    if (status != GTY_OK) return status;
    switch (previous) {
    case GTY_RENDER_WORKER_RUNNING:
        status = gty_render_stop_backend_wake(&backend);
        if (status != GTY_OK) return status;
        break;
    case GTY_RENDER_WORKER_STOPPED: break;
    case GTY_RENDER_WORKER_NEW: case GTY_RENDER_WORKER_STOPPING: return GTY_INVALID_STATE;
    default: return GTY_INVALID_DATA;
    }
    status = gty_render_stop_backend_join(&backend);
    if (status == GTY_OK) gty_render_stop_backend_retire(&backend);
    return status;
}
