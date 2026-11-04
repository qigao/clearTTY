#include <cleartty/render_worker.h>

static gty_status gty_render_worker_ready(gty_render_worker *worker,
    gty_render_worker_backend *backend, gty_status operation) {
    gty_status notification = gty_render_worker_backend_ready(backend, operation);
    worker->ready = operation == GTY_OK && notification == GTY_OK;
    return operation == GTY_OK ? notification : operation;
}

static gty_status gty_render_worker_frames(gty_render_worker *worker,
    gty_render_pipeline *pipeline, gty_render_scene *scene, uint32_t clear_rgba,
    gty_render_worker_backend *backend) {
    while (gty_render_worker_backend_running(backend)) {
        gty_render_worker_change request;
        if (gty_render_worker_backend_take(backend, &request)) {
            gty_status operation = gty_render_pipeline_apply(pipeline, scene, &request.change);
            gty_render_worker_backend_redraw(backend);
            gty_status notification = gty_render_worker_backend_ack(backend, operation, request.after_frame);
            if (operation != GTY_OK) return operation;
            if (notification != GTY_OK) return notification;
            if (request.change.theme.count != 0u) clear_rgba = request.change.theme.colors.background;
        }
        gty_status status = gty_render_pipeline_prepare(pipeline, scene);
        if (status != GTY_OK) return status;
        bool force = gty_render_worker_backend_take_redraw(backend);
        gty_render_frame_result frame;
        status = gty_render_pipeline_present(pipeline, force, clear_rgba, &frame);
        if (status != GTY_OK) return status;
        if (frame.presented) {
            status = gty_render_worker_backend_presented(backend, &frame);
            if (status != GTY_OK) return status;
            if (!worker->ready) {
                status = gty_render_worker_ready(worker, backend, GTY_OK);
                if (status != GTY_OK) return status;
            }
        }
        uint32_t wait_ms;
        status = gty_render_pipeline_next_delay(pipeline, &wait_ms);
        if (status != GTY_OK) return status;
        status = gty_render_worker_backend_wait(backend, wait_ms);
        if (status == GTY_TIMEOUT && wait_ms != UINT32_MAX)
            gty_render_worker_backend_redraw(backend);
        else if (status != GTY_OK) return status == GTY_TIMEOUT ? GTY_INVALID_STATE : status;
    }
    return GTY_OK;
}

gty_status gty_render_worker_run(gty_render_worker *worker,
    gty_render_pipeline *pipeline, gty_render_scene *scene,
    const gty_render_layout *initial_layout, uint32_t clear_rgba,
    gty_render_worker_backend backend) {
    if (worker == NULL || pipeline == NULL || scene == NULL ||
        !gty_render_worker_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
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
    gty_status status = initial_layout != NULL ? gty_render_scene_set_layout(scene, &layout) : GTY_OK;
    if (status == GTY_OK) status = gty_render_pipeline_enter(pipeline);
    if (initial_layout == NULL || status != GTY_OK)
        status = gty_render_worker_ready(worker, &backend, status);
    if (status == GTY_OK)
        status = gty_render_worker_frames(worker, pipeline, scene, clear_rgba, &backend);
    if (status != GTY_OK) gty_render_worker_backend_fail(&backend, status);
    gty_render_pipeline_leave(pipeline);
    gty_status terminal = status == GTY_OK ? GTY_INVALID_STATE : status;
    gty_render_worker_backend_finish(&backend, worker->ready ? GTY_OK : terminal, terminal);
    return status;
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
