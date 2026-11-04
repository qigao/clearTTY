#include <cleartty/render_pipeline.h>
#include <stdlib.h>
#include "../common/allocation_internal.h"

gty_status gty_render_thread_backend_validate(const gty_render_thread_backend *backend) {
    if (backend == NULL || backend->frame.context == NULL || backend->frame.begin_frame == NULL ||
        backend->frame.submit == NULL || backend->frame.present == NULL ||
        backend->idle_frame_interval_ms == UINT32_MAX) return GTY_INVALID_ARGUMENT;
    return GTY_OK;
}

gty_status gty_render_change_validate(const gty_render_thread_backend *active,
    bool layout_mode, gty_termio *source, const gty_render_change *change) {
    if (active == NULL || source == NULL || change == NULL || change->cols == 0u || change->rows == 0u ||
        change->cols > 4096u || change->rows > 4096u) return GTY_INVALID_ARGUMENT;
    const bool layout = change->kind == GTY_RENDER_CHANGE_LAYOUT || change->kind == GTY_RENDER_CHANGE_LAYOUT_RESOURCES;
    const bool update = change->kind == GTY_RENDER_CHANGE_RESOURCES || change->kind == GTY_RENDER_CHANGE_LAYOUT_RESOURCES;
    switch (change->kind) {
    case GTY_RENDER_CHANGE_BACKEND: case GTY_RENDER_CHANGE_SIZE: case GTY_RENDER_CHANGE_RESOURCES:
    case GTY_RENDER_CHANGE_SOURCE: case GTY_RENDER_CHANGE_LAYOUT: case GTY_RENDER_CHANGE_LAYOUT_RESOURCES: break;
    default: return GTY_INVALID_ARGUMENT;
    }
    if ((update || change->kind == GTY_RENDER_CHANGE_BACKEND) &&
        gty_render_thread_backend_validate(&change->backend) != GTY_OK) return GTY_INVALID_ARGUMENT;
    if (layout) {
        gty_status status = gty_render_layout_validate(&change->layout);
        if (status != GTY_OK) return status;
        if (change->cols != change->layout.cols || change->rows != change->layout.rows) return GTY_INVALID_ARGUMENT;
    } else if (change->kind == GTY_RENDER_CHANGE_SOURCE) {
        if (change->source == NULL || (!layout_mode && change->source == source)) return GTY_INVALID_ARGUMENT;
    } else if (layout_mode) return GTY_INVALID_STATE;
    if (update) {
        if (active->update == NULL) return GTY_INVALID_STATE;
        if (change->backend.update != active->update || change->backend.frame.context == active->frame.context)
            return GTY_INVALID_ARGUMENT;
    } else if (change->kind != GTY_RENDER_CHANGE_BACKEND && active->resize == NULL) return GTY_INVALID_STATE;
    const gty_render_theme *theme = &change->theme;
    if (theme->count == 0u) {
        if (theme->sources != NULL) return GTY_INVALID_ARGUMENT;
    } else {
        if (change->kind != GTY_RENDER_CHANGE_LAYOUT_RESOURCES || theme->sources == NULL ||
            !gty_terminal_colors_valid(theme->colors)) return GTY_INVALID_ARGUMENT;
        if (theme->count > SIZE_MAX/sizeof(*theme->sources)) return GTY_CAPACITY_EXCEEDED;
        for (size_t i = 0u; i < theme->count; ++i) {
            if (theme->sources[i] == NULL) return GTY_INVALID_ARGUMENT;
            for (size_t j = 0u; j < i; ++j)
                if (theme->sources[j] == theme->sources[i]) return GTY_INVALID_ARGUMENT;
        }
        for (uint32_t i = 0u; i < change->layout.count; ++i) {
            bool found = false;
            for (size_t j = 0u; j < theme->count; ++j)
                if (change->layout.panes[i].termio == theme->sources[j]) { found = true; break; }
            if (!found) return GTY_INVALID_ARGUMENT;
        }
    }
    return GTY_OK;
}

static gty_status gty_render_pipeline_cache(gty_render_pipeline *pipeline, stl_allocator allocator, uint32_t rows, uint32_t cols) {
    gty_render_state state = {0};
    void *arrays[3] = {0}; size_t bytes[3] = {0};
    size_t capacity;
    gty_status status;
    if (cols == 0u || rows == 0u || (size_t)rows > SIZE_MAX / cols)
        return GTY_CAPACITY_EXCEEDED;
    capacity = (size_t)rows * cols;
    if (capacity > SIZE_MAX / sizeof(gty_cell_text)) return GTY_CAPACITY_EXCEEDED;
    status = gty_render_state_init(allocator, &state, rows, cols);
    if (status != GTY_OK) return status;
    const size_t counts[3] = {capacity, capacity, rows};
    const size_t sizes[3] = {sizeof(gty_cell_text), sizeof(gty_cell_text), sizeof(size_t)};
    for (size_t i = 0u; i < 3u && status == GTY_OK; ++i)
        status = gty_array_allocate(allocator, counts[i], sizes[i], &arrays[i], &bytes[i]);
    if (status != GTY_OK) {
        for (size_t i = 0u; i < 3u; ++i) if (arrays[i] != NULL) allocator.deallocate(allocator.context, arrays[i], bytes[i]);
        gty_render_state_destroy(&state);
        return status;
    }
    void *old[3] = {pipeline->row_instances, pipeline->frame_instances, pipeline->row_counts};
    for (size_t i = 0u; i < 3u; ++i) if (old[i] != NULL)
        pipeline->_allocator.deallocate(pipeline->_allocator.context, old[i], pipeline->_cache_bytes[i]);
    gty_render_state_destroy(&pipeline->state);
    pipeline->state = state;
    pipeline->row_instances = arrays[0]; pipeline->frame_instances = arrays[1]; pipeline->row_counts = arrays[2];
    pipeline->_allocator = allocator;
    for (size_t i = 0u; i < 3u; ++i) pipeline->_cache_bytes[i] = bytes[i];
    return GTY_OK;
}

gty_status gty_render_pipeline_init(stl_allocator allocator, gty_render_pipeline *pipeline,
    const gty_render_thread_backend *backend, uint32_t rows, uint32_t cols) {
    if (pipeline == NULL || !gty_allocator_valid(allocator)) return GTY_INVALID_ARGUMENT;
    gty_status status = gty_render_thread_backend_validate(backend);
    if (status != GTY_OK) return status;
    if (pipeline->state.cells != NULL) return GTY_INVALID_STATE;
    status = gty_render_pipeline_cache(pipeline, allocator, rows, cols);
    if (status == GTY_OK) pipeline->backend = *backend;
    return status;
}

gty_status gty_render_pipeline_enter(gty_render_pipeline *pipeline) {
    if (pipeline == NULL || pipeline->state.cells == NULL || pipeline->started || pipeline->failed)
        return GTY_INVALID_STATE;
    pipeline->started = true;
    gty_status status = pipeline->backend.thread_enter != NULL ?
        pipeline->backend.thread_enter(pipeline->backend.frame.context) : GTY_OK;
    if (status == GTY_OK) pipeline->entered = true;
    else pipeline->failed = true;
    return status;
}

void gty_render_pipeline_leave(gty_render_pipeline *pipeline) {
    if (pipeline == NULL || !pipeline->entered) return;
    pipeline->entered = false;
    pipeline->frame_prepared = false;
    pipeline->frame_work = (gty_render_frame_work){0};
    if (pipeline->backend.thread_exit != NULL) pipeline->backend.thread_exit(pipeline->backend.frame.context);
}

void gty_render_pipeline_destroy(gty_render_pipeline *pipeline) {
    if (pipeline == NULL) return;
    if (pipeline->entered) abort();
    void *arrays[3] = {pipeline->row_instances, pipeline->frame_instances, pipeline->row_counts};
    for (size_t i = 0u; i < 3u; ++i) if (arrays[i] != NULL)
        pipeline->_allocator.deallocate(pipeline->_allocator.context, arrays[i], pipeline->_cache_bytes[i]);
    gty_render_state_destroy(&pipeline->state);
    *pipeline = (gty_render_pipeline){0};
}

static gty_status gty_render_pipeline_end_sync(gty_render_scene *scene, const gty_render_change *change) {
    if (change->kind == GTY_RENDER_CHANGE_LAYOUT || change->kind == GTY_RENDER_CHANGE_LAYOUT_RESOURCES) {
        for (uint32_t i = 0u; i < change->layout.count; ++i) {
            gty_status status = gty_render_source_backend_end_synchronized_output(&scene->backend,change->layout.panes[i].termio);
            if (status != GTY_OK) return status;
        }
        return GTY_OK;
    }
    return gty_render_source_backend_end_synchronized_output(&scene->backend,
        change->kind == GTY_RENDER_CHANGE_SOURCE ? change->source : scene->source);
}

gty_status gty_render_pipeline_apply(gty_render_pipeline *pipeline,
    gty_render_scene *scene, const gty_render_change *change) {
    if (pipeline == NULL || pipeline->state.cells == NULL || !pipeline->entered || pipeline->failed || pipeline->frame_prepared ||
        scene == NULL || scene->source == NULL || scene->failed) return GTY_INVALID_STATE;
    gty_status status = gty_render_change_validate(&pipeline->backend, scene->layout.count != 0u,
        scene->source, change);
    if (status != GTY_OK) return status;
    /* Callbacks cannot reenter this owner. A partial execution is disposable. */
    pipeline->failed = true;
    status = gty_render_pipeline_end_sync(scene,change);
    if (status != GTY_OK) return status;
    if (change->kind == GTY_RENDER_CHANGE_BACKEND) gty_render_pipeline_leave(pipeline);
    if (change->kind == GTY_RENDER_CHANGE_LAYOUT || change->kind == GTY_RENDER_CHANGE_LAYOUT_RESOURCES)
        status = gty_render_scene_set_layout(scene, &change->layout);
    else if (change->kind == GTY_RENDER_CHANGE_SOURCE)
        status = gty_render_scene_select(scene, change->source, change->cols, change->rows);
    else status = gty_render_scene_resize(scene, change->cols, change->rows);
    if (status == GTY_OK) status = gty_render_pipeline_cache(pipeline, pipeline->_allocator, change->rows, change->cols);
    if (status != GTY_OK) return status;
    if (change->kind == GTY_RENDER_CHANGE_RESOURCES || change->kind == GTY_RENDER_CHANGE_LAYOUT_RESOURCES) {
        void *active = pipeline->backend.frame.context;
        status = pipeline->backend.update(active, change->backend.frame.context, change->cols, change->rows);
        if (status == GTY_OK) {
            pipeline->backend = change->backend;
            pipeline->backend.frame.context = active;
        }
    } else if (change->kind == GTY_RENDER_CHANGE_BACKEND) {
        pipeline->backend = change->backend;
        status = pipeline->backend.thread_enter != NULL ? pipeline->backend.thread_enter(pipeline->backend.frame.context) : GTY_OK;
        pipeline->entered = status == GTY_OK;
    } else status = pipeline->backend.resize(pipeline->backend.frame.context, change->cols, change->rows);
    if (status == GTY_OK) for (size_t i = 0u; i < change->theme.count; ++i) {
        status = gty_render_source_backend_rebase_colors(&scene->backend,
            change->theme.sources[i],&change->theme.colors);
        if (status != GTY_OK) break;
    }
    if (status == GTY_OK) pipeline->failed = false;
    return status;
}
