#include <cleartty/render_worker.h>

static bool render_worker_port_valid(const cleartty_render_worker_backend *backend) {
    /* The nonblocking owner has no wait callback. The blocking adapter
     * separately requires the complete CMeta interface. */
    return backend->self != NULL && backend->vtable != NULL &&
        backend->vtable->running != NULL && backend->vtable->take != NULL &&
        backend->vtable->ack != NULL && backend->vtable->redraw != NULL &&
        backend->vtable->take_redraw != NULL && backend->vtable->presented != NULL &&
        backend->vtable->ready != NULL && backend->vtable->fail != NULL &&
        backend->vtable->finish != NULL;
}

static cleartty_status render_worker_ready(cleartty_render_worker *worker, cleartty_status operation) {
    cleartty_status notification = cleartty_render_worker_backend_ready(&worker->backend, operation);
    worker->ready = operation == CLEARTTY_OK && notification == CLEARTTY_OK;
    return operation == CLEARTTY_OK ? notification : operation;
}

/* Called only during an admitted dispatch, including after partial entry.
 * Disable admission before callbacks and retire the original borrows last. */
static cleartty_status render_worker_finish(cleartty_render_worker *worker, cleartty_status status) {
    worker->active = false;
    if (status != CLEARTTY_OK) cleartty_render_worker_backend_fail(&worker->backend, status);
    cleartty_render_pipeline_leave(worker->pipeline);
    cleartty_status terminal = status == CLEARTTY_OK ? CLEARTTY_INVALID_STATE : status;
    cleartty_render_worker_backend_finish(&worker->backend, worker->ready ? CLEARTTY_OK : terminal, terminal);
    worker->pipeline = NULL;
    worker->scene = NULL;
    worker->backend = (cleartty_render_worker_backend){0};
    worker->busy = false;
    return status;
}

cleartty_status cleartty_render_worker_start(cleartty_render_worker *worker,
    cleartty_render_pipeline *pipeline, cleartty_render_scene *scene,
    const cleartty_render_layout *initial_layout, uint32_t clear_rgba,
    cleartty_render_worker_backend backend) {
    if (worker == NULL || pipeline == NULL || scene == NULL ||
        !render_worker_port_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    if (worker->started || worker->ready || pipeline->started || pipeline->entered ||
        pipeline->failed || pipeline->frame_prepared || pipeline->state.cells == NULL ||
        scene->failed || scene->source == NULL || scene->layout.count != 0u ||
        !cleartty_render_source_backend_valid(&scene->backend)) return CLEARTTY_INVALID_STATE;
    cleartty_render_layout layout;
    if (initial_layout != NULL) {
        layout = *initial_layout;
        cleartty_status status = cleartty_render_layout_validate(&layout);
        if (status != CLEARTTY_OK) return status;
        if (layout.rows != pipeline->state.rows || layout.cols != pipeline->state.cols)
            return CLEARTTY_INVALID_ARGUMENT;
    }
    worker->started = true;
    worker->active = true;
    worker->busy = true;
    worker->pipeline = pipeline;
    worker->scene = scene;
    worker->backend = backend;
    worker->clear_rgba = clear_rgba;
    cleartty_status status = initial_layout != NULL ? cleartty_render_scene_set_layout(scene, &layout) : CLEARTTY_OK;
    if (status == CLEARTTY_OK) status = cleartty_render_pipeline_enter(pipeline);
    if (initial_layout == NULL || status != CLEARTTY_OK)
        status = render_worker_ready(worker, status);
    if (status != CLEARTTY_OK) return render_worker_finish(worker, status);
    worker->busy = false;
    return CLEARTTY_OK;
}

static cleartty_status render_worker_frame(cleartty_render_worker *worker, uint32_t *out_ms) {
    cleartty_render_worker_backend *backend = &worker->backend;
    cleartty_render_worker_change request;
    if (cleartty_render_worker_backend_take(backend, &request)) {
        cleartty_status operation = cleartty_render_pipeline_apply(worker->pipeline, worker->scene, &request.change);
        cleartty_render_worker_backend_redraw(backend);
        cleartty_status notification = cleartty_render_worker_backend_ack(backend, operation, request.after_frame);
        if (operation != CLEARTTY_OK) return operation;
        if (notification != CLEARTTY_OK) return notification;
        if (request.change.theme.count != 0u) worker->clear_rgba = request.change.theme.colors.background;
    }
    cleartty_status status = cleartty_render_pipeline_prepare(worker->pipeline, worker->scene);
    if (status != CLEARTTY_OK) return status;
    bool force = cleartty_render_worker_backend_take_redraw(backend);
    cleartty_render_frame_result frame;
    status = cleartty_render_pipeline_present(worker->pipeline, force, worker->clear_rgba, &frame);
    if (status != CLEARTTY_OK) return status;
    if (frame.presented) {
        status = cleartty_render_worker_backend_presented(backend, &frame);
        if (status != CLEARTTY_OK) return status;
        if (!worker->ready) {
            status = render_worker_ready(worker, CLEARTTY_OK);
            if (status != CLEARTTY_OK) return status;
        }
    }
    return cleartty_render_pipeline_next_delay(worker->pipeline, out_ms);
}

cleartty_status cleartty_render_worker_tick(cleartty_render_worker *worker, cleartty_render_tick_result *out_result) {
    if (worker == NULL || out_result == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!worker->active || worker->busy) return CLEARTTY_INVALID_STATE;
    worker->busy = true;
    cleartty_render_tick_result result = {false, UINT32_MAX};
    if (!cleartty_render_worker_backend_running(&worker->backend)) {
        render_worker_finish(worker, CLEARTTY_OK);
        *out_result = result;
        return CLEARTTY_OK;
    }
    cleartty_status status = render_worker_frame(worker, &result.delay_ms);
    if (status != CLEARTTY_OK) return render_worker_finish(worker, status);
    result.active = true;
    worker->busy = false;
    *out_result = result;
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_worker_end(cleartty_render_worker *worker, cleartty_status status) {
    if (worker == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!worker->active || worker->busy) return CLEARTTY_INVALID_STATE;
    worker->busy = true;
    return render_worker_finish(worker, status);
}

cleartty_status cleartty_render_worker_run(cleartty_render_worker *worker,
    cleartty_render_pipeline *pipeline, cleartty_render_scene *scene,
    const cleartty_render_layout *initial_layout, uint32_t clear_rgba,
    cleartty_render_worker_backend backend) {
    if (!cleartty_render_worker_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = cleartty_render_worker_start(worker, pipeline, scene, initial_layout, clear_rgba, backend);
    if (status != CLEARTTY_OK) return status;
    for (;;) {
        cleartty_render_tick_result tick;
        status = cleartty_render_worker_tick(worker, &tick);
        if (status != CLEARTTY_OK || !tick.active) return status;
        worker->busy = true;
        status = cleartty_render_worker_backend_wait(&worker->backend, tick.delay_ms);
        if (status == CLEARTTY_TIMEOUT && tick.delay_ms != UINT32_MAX) {
            cleartty_render_worker_backend_redraw(&worker->backend);
            status = CLEARTTY_OK;
        } else if (status == CLEARTTY_TIMEOUT) status = CLEARTTY_INVALID_STATE;
        if (status != CLEARTTY_OK) return render_worker_finish(worker, status);
        worker->busy = false;
    }
}

cleartty_status cleartty_render_worker_stop(cleartty_render_stop_backend backend) {
    if (!cleartty_render_stop_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_render_worker_phase previous = CLEARTTY_RENDER_WORKER_NEW;
    cleartty_status status = cleartty_render_stop_backend_fence(&backend, &previous);
    if (status != CLEARTTY_OK) return status;
    switch (previous) {
    case CLEARTTY_RENDER_WORKER_RUNNING:
        status = cleartty_render_stop_backend_wake(&backend);
        if (status != CLEARTTY_OK) return status;
        break;
    case CLEARTTY_RENDER_WORKER_STOPPED: break;
    case CLEARTTY_RENDER_WORKER_NEW: case CLEARTTY_RENDER_WORKER_STOPPING: return CLEARTTY_INVALID_STATE;
    default: return CLEARTTY_INVALID_DATA;
    }
    status = cleartty_render_stop_backend_join(&backend);
    if (status == CLEARTTY_OK) cleartty_render_stop_backend_retire(&backend);
    return status;
}
