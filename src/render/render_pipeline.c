#include <cleartty/render_pipeline.h>
#include <stdlib.h>
#include "../common/allocation_internal.h"

cleartty_status cleartty_render_thread_backend_validate(const cleartty_render_thread_backend *backend) {
    if (backend == NULL || backend->frame.context == NULL || backend->frame.begin_frame == NULL ||
        backend->frame.submit == NULL || backend->frame.present == NULL ||
        backend->idle_frame_interval_ms == UINT32_MAX) return CLEARTTY_INVALID_ARGUMENT;
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_change_validate(const cleartty_render_thread_backend *active,
    bool layout_mode, cleartty_termio *source, const cleartty_render_change *change) {
    if (active == NULL || source == NULL || change == NULL || change->cols == 0u || change->rows == 0u ||
        change->cols > 4096u || change->rows > 4096u) return CLEARTTY_INVALID_ARGUMENT;
    const bool layout = change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT || change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES;
    const bool update = change->kind == CLEARTTY_RENDER_CHANGE_RESOURCES || change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES;
    switch (change->kind) {
    case CLEARTTY_RENDER_CHANGE_BACKEND: case CLEARTTY_RENDER_CHANGE_SIZE: case CLEARTTY_RENDER_CHANGE_RESOURCES:
    case CLEARTTY_RENDER_CHANGE_SOURCE: case CLEARTTY_RENDER_CHANGE_LAYOUT: case CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES: break;
    default: return CLEARTTY_INVALID_ARGUMENT;
    }
    if ((update || change->kind == CLEARTTY_RENDER_CHANGE_BACKEND) &&
        cleartty_render_thread_backend_validate(&change->backend) != CLEARTTY_OK) return CLEARTTY_INVALID_ARGUMENT;
    if (layout) {
        cleartty_status status = cleartty_render_layout_validate(&change->layout);
        if (status != CLEARTTY_OK) return status;
        if (change->cols != change->layout.cols || change->rows != change->layout.rows) return CLEARTTY_INVALID_ARGUMENT;
    } else if (change->kind == CLEARTTY_RENDER_CHANGE_SOURCE) {
        if (change->source == NULL || (!layout_mode && change->source == source)) return CLEARTTY_INVALID_ARGUMENT;
    } else if (layout_mode) return CLEARTTY_INVALID_STATE;
    if (update) {
        if (active->update == NULL) return CLEARTTY_INVALID_STATE;
        if (change->backend.update != active->update || change->backend.frame.context == active->frame.context)
            return CLEARTTY_INVALID_ARGUMENT;
    } else if (change->kind != CLEARTTY_RENDER_CHANGE_BACKEND && active->resize == NULL) return CLEARTTY_INVALID_STATE;
    const cleartty_render_theme *theme = &change->theme;
    if (theme->count == 0u) {
        if (theme->sources != NULL) return CLEARTTY_INVALID_ARGUMENT;
    } else {
        if (change->kind != CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES || theme->sources == NULL ||
            !cleartty_terminal_colors_valid(theme->colors)) return CLEARTTY_INVALID_ARGUMENT;
        if (theme->count > SIZE_MAX/sizeof(*theme->sources)) return CLEARTTY_CAPACITY_EXCEEDED;
        for (size_t i = 0u; i < theme->count; ++i) {
            if (theme->sources[i] == NULL) return CLEARTTY_INVALID_ARGUMENT;
            for (size_t j = 0u; j < i; ++j)
                if (theme->sources[j] == theme->sources[i]) return CLEARTTY_INVALID_ARGUMENT;
        }
        for (uint32_t i = 0u; i < change->layout.count; ++i) {
            bool found = false;
            for (size_t j = 0u; j < theme->count; ++j)
                if (change->layout.panes[i].termio == theme->sources[j]) { found = true; break; }
            if (!found) return CLEARTTY_INVALID_ARGUMENT;
        }
    }
    return CLEARTTY_OK;
}

static cleartty_status render_pipeline_cache(cleartty_render_pipeline *pipeline, stl_allocator allocator, uint32_t rows, uint32_t cols) {
    cleartty_render_state state = {0};
    void *arrays[3] = {0}; size_t bytes[3] = {0};
    size_t capacity;
    cleartty_status status;
    if (cols == 0u || rows == 0u || (size_t)rows > SIZE_MAX / cols)
        return CLEARTTY_CAPACITY_EXCEEDED;
    capacity = (size_t)rows * cols;
    if (capacity > SIZE_MAX / sizeof(cleartty_cell_text)) return CLEARTTY_CAPACITY_EXCEEDED;
    status = cleartty_render_state_init(allocator, &state, rows, cols);
    if (status != CLEARTTY_OK) return status;
    const size_t counts[3] = {capacity, capacity, rows};
    const size_t sizes[3] = {sizeof(cleartty_cell_text), sizeof(cleartty_cell_text), sizeof(size_t)};
    for (size_t i = 0u; i < 3u && status == CLEARTTY_OK; ++i)
        status = array_allocate(allocator, counts[i], sizes[i], &arrays[i], &bytes[i]);
    if (status != CLEARTTY_OK) {
        for (size_t i = 0u; i < 3u; ++i) if (arrays[i] != NULL) allocator.deallocate(allocator.context, arrays[i], bytes[i]);
        cleartty_render_state_destroy(&state);
        return status;
    }
    void *old[3] = {pipeline->row_instances, pipeline->frame_instances, pipeline->row_counts};
    for (size_t i = 0u; i < 3u; ++i) if (old[i] != NULL)
        pipeline->_allocator.deallocate(pipeline->_allocator.context, old[i], pipeline->_cache_bytes[i]);
    cleartty_render_state_destroy(&pipeline->state);
    pipeline->state = state;
    pipeline->row_instances = arrays[0]; pipeline->frame_instances = arrays[1]; pipeline->row_counts = arrays[2];
    pipeline->_allocator = allocator;
    for (size_t i = 0u; i < 3u; ++i) pipeline->_cache_bytes[i] = bytes[i];
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_pipeline_init(stl_allocator allocator, cleartty_render_pipeline *pipeline,
    const cleartty_render_thread_backend *backend, uint32_t rows, uint32_t cols) {
    if (pipeline == NULL || !allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = cleartty_render_thread_backend_validate(backend);
    if (status != CLEARTTY_OK) return status;
    if (pipeline->state.cells != NULL) return CLEARTTY_INVALID_STATE;
    status = render_pipeline_cache(pipeline, allocator, rows, cols);
    if (status == CLEARTTY_OK) pipeline->backend = *backend;
    return status;
}

cleartty_status cleartty_render_pipeline_enter(cleartty_render_pipeline *pipeline) {
    if (pipeline == NULL || pipeline->state.cells == NULL || pipeline->started || pipeline->failed)
        return CLEARTTY_INVALID_STATE;
    pipeline->started = true;
    cleartty_status status = pipeline->backend.thread_enter != NULL ?
        pipeline->backend.thread_enter(pipeline->backend.frame.context) : CLEARTTY_OK;
    if (status == CLEARTTY_OK) pipeline->entered = true;
    else pipeline->failed = true;
    return status;
}

void cleartty_render_pipeline_leave(cleartty_render_pipeline *pipeline) {
    if (pipeline == NULL || !pipeline->entered) return;
    pipeline->entered = false;
    pipeline->frame_prepared = false;
    pipeline->frame_work = (cleartty_render_frame_work){0};
    if (pipeline->backend.thread_exit != NULL) pipeline->backend.thread_exit(pipeline->backend.frame.context);
}

void cleartty_render_pipeline_destroy(cleartty_render_pipeline *pipeline) {
    if (pipeline == NULL) return;
    if (pipeline->entered) abort();
    void *arrays[3] = {pipeline->row_instances, pipeline->frame_instances, pipeline->row_counts};
    for (size_t i = 0u; i < 3u; ++i) if (arrays[i] != NULL)
        pipeline->_allocator.deallocate(pipeline->_allocator.context, arrays[i], pipeline->_cache_bytes[i]);
    cleartty_render_state_destroy(&pipeline->state);
    *pipeline = (cleartty_render_pipeline){0};
}

static cleartty_status render_pipeline_end_sync(cleartty_render_scene *scene, const cleartty_render_change *change) {
    if (change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT || change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES) {
        for (uint32_t i = 0u; i < change->layout.count; ++i) {
            cleartty_status status = cleartty_render_source_backend_end_synchronized_output(&scene->backend,change->layout.panes[i].termio);
            if (status != CLEARTTY_OK) return status;
        }
        return CLEARTTY_OK;
    }
    return cleartty_render_source_backend_end_synchronized_output(&scene->backend,
        change->kind == CLEARTTY_RENDER_CHANGE_SOURCE ? change->source : scene->source);
}

cleartty_status cleartty_render_pipeline_apply(cleartty_render_pipeline *pipeline,
    cleartty_render_scene *scene, const cleartty_render_change *change) {
    if (pipeline == NULL || pipeline->state.cells == NULL || !pipeline->entered || pipeline->failed || pipeline->frame_prepared ||
        scene == NULL || scene->source == NULL || scene->failed) return CLEARTTY_INVALID_STATE;
    cleartty_status status = cleartty_render_change_validate(&pipeline->backend, scene->layout.count != 0u,
        scene->source, change);
    if (status != CLEARTTY_OK) return status;
    /* Callbacks cannot reenter this owner. A partial execution is disposable. */
    pipeline->failed = true;
    status = render_pipeline_end_sync(scene,change);
    if (status != CLEARTTY_OK) return status;
    if (change->kind == CLEARTTY_RENDER_CHANGE_BACKEND) cleartty_render_pipeline_leave(pipeline);
    if (change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT || change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES)
        status = cleartty_render_scene_set_layout(scene, &change->layout);
    else if (change->kind == CLEARTTY_RENDER_CHANGE_SOURCE)
        status = cleartty_render_scene_select(scene, change->source, change->cols, change->rows);
    else status = cleartty_render_scene_resize(scene, change->cols, change->rows);
    if (status == CLEARTTY_OK) status = render_pipeline_cache(pipeline, pipeline->_allocator, change->rows, change->cols);
    if (status != CLEARTTY_OK) return status;
    if (change->kind == CLEARTTY_RENDER_CHANGE_RESOURCES || change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES) {
        void *active = pipeline->backend.frame.context;
        status = pipeline->backend.update(active, change->backend.frame.context, change->cols, change->rows);
        if (status == CLEARTTY_OK) {
            pipeline->backend = change->backend;
            pipeline->backend.frame.context = active;
        }
    } else if (change->kind == CLEARTTY_RENDER_CHANGE_BACKEND) {
        pipeline->backend = change->backend;
        status = pipeline->backend.thread_enter != NULL ? pipeline->backend.thread_enter(pipeline->backend.frame.context) : CLEARTTY_OK;
        pipeline->entered = status == CLEARTTY_OK;
    } else status = pipeline->backend.resize(pipeline->backend.frame.context, change->cols, change->rows);
    if (status == CLEARTTY_OK) for (size_t i = 0u; i < change->theme.count; ++i) {
        status = cleartty_render_source_backend_rebase_colors(&scene->backend,
            change->theme.sources[i],&change->theme.colors);
        if (status != CLEARTTY_OK) break;
    }
    if (status == CLEARTTY_OK) pipeline->failed = false;
    return status;
}
