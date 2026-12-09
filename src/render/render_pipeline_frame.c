#include <cleartty/render_pipeline.h>
#include <string.h>

static cleartty_status render_pipeline_rebuild(cleartty_render_pipeline *pipeline,
                                            size_t *out_rows_rebuilt,
                                            uint32_t *out_glyph_count) {
    uint32_t row;
    size_t rebuilt = 0u;
    size_t glyph_count = 0u;
    for (row = 0u; row < pipeline->state.rows; ++row) {
        if (cleartty_render_state_row_dirty(&pipeline->state, row)) {
            size_t count = 0u;
            cleartty_cell_text *output = pipeline->row_instances +
                (size_t)row * pipeline->state.cols;
            cleartty_status status = pipeline->backend.build_row != NULL ?
                pipeline->backend.build_row(pipeline->backend.frame.context,
                    &pipeline->state, row, output, (size_t)pipeline->state.cols, &count) :
                cleartty_cell_builder_build_row(&pipeline->state, row, output,
                    (size_t)pipeline->state.cols, &count);
            if (status != CLEARTTY_OK) return status;
            if (count > (size_t)pipeline->state.cols) return CLEARTTY_CAPACITY_EXCEEDED;
            pipeline->row_counts[row] = count;
            cleartty_render_state_mark_row_clean(&pipeline->state, row);
            ++rebuilt;
        }
        if (pipeline->row_counts[row] > (size_t)UINT32_MAX - glyph_count)
            return CLEARTTY_CAPACITY_EXCEEDED;
        glyph_count += pipeline->row_counts[row];
    }
    *out_rows_rebuilt = rebuilt;
    *out_glyph_count = (uint32_t)glyph_count;
    return CLEARTTY_OK;
}

static void render_pipeline_flatten(cleartty_render_pipeline *pipeline) {
    uint32_t row;
    size_t offset = 0u;
    for (row = 0u; row < pipeline->state.rows; ++row) {
        size_t count = pipeline->row_counts[row];
        if (count != 0u) {
            memcpy(pipeline->frame_instances + offset,
                   pipeline->row_instances + (size_t)row * pipeline->state.cols,
                   count * sizeof(*pipeline->frame_instances));
            offset += count;
        }
    }
}

static bool render_pipeline_active(const cleartty_render_pipeline *pipeline) {
    return pipeline != NULL && pipeline->state.cells != NULL && pipeline->entered && !pipeline->failed;
}

cleartty_status cleartty_render_pipeline_prepare(cleartty_render_pipeline *pipeline, cleartty_render_scene *scene) {
    if (!render_pipeline_active(pipeline) || pipeline->frame_prepared) return CLEARTTY_INVALID_STATE;
    if (scene == NULL) return CLEARTTY_INVALID_ARGUMENT;
    const uint32_t row = pipeline->state.cursor_row, col = pipeline->state.cursor_col;
    const bool visible = pipeline->state.cursor_visible;
    const cleartty_cursor_style style = pipeline->state.cursor_style;
    cleartty_render_frame_work work = {0};
    pipeline->failed = true;
    cleartty_status status = cleartty_render_scene_sync(scene, &pipeline->state,
        pipeline->backend.cell_width, pipeline->backend.cell_height, &work.copied_rows);
    if (status != CLEARTTY_OK) return status;
    work.cursor_changed = row != pipeline->state.cursor_row || col != pipeline->state.cursor_col ||
        visible != pipeline->state.cursor_visible || style != pipeline->state.cursor_style;
    status = render_pipeline_rebuild(pipeline, &work.rows_rebuilt, &work.glyph_count);
    if (status != CLEARTTY_OK) return status;
    pipeline->frame_work = work;
    pipeline->frame_prepared = true;
    pipeline->failed = false;
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_pipeline_present(cleartty_render_pipeline *pipeline, bool force,
    uint32_t clear_rgba, cleartty_render_frame_result *out_result) {
    if (!render_pipeline_active(pipeline) || !pipeline->frame_prepared) return CLEARTTY_INVALID_STATE;
    if (out_result == NULL) return CLEARTTY_INVALID_ARGUMENT;
    const cleartty_render_frame_work work = pipeline->frame_work;
    cleartty_render_frame_result result = {.rows_rebuilt = work.rows_rebuilt};
    pipeline->frame_prepared = false;
    pipeline->frame_work = (cleartty_render_frame_work){0};
    pipeline->failed = true;
    if (work.copied_rows != 0u || force || work.cursor_changed) {
        cleartty_pass pass;
        cleartty_status status = cleartty_frame_build(&pass, clear_rgba, work.glyph_count);
        if (status == CLEARTTY_OK && (work.copied_rows != 0u || work.cursor_changed) && pipeline->backend.upload_snapshot != NULL)
            status = pipeline->backend.upload_snapshot(pipeline->backend.frame.context, &pipeline->state);
        if (status == CLEARTTY_OK && work.copied_rows != 0u && pipeline->backend.upload_cells != NULL) {
            render_pipeline_flatten(pipeline);
            status = pipeline->backend.upload_cells(pipeline->backend.frame.context,
                pipeline->frame_instances, (size_t)work.glyph_count);
        }
        if (status != CLEARTTY_OK) return status;
        status = cleartty_render_frame(&pipeline->backend.frame, &pass);
        if (pipeline->backend.frame_status != NULL) {
            cleartty_status backend_status = pipeline->backend.frame_status(pipeline->backend.frame.context);
            if (backend_status != CLEARTTY_OK) status = backend_status;
        }
        if (status != CLEARTTY_OK) return status;
        result.presented = true;
    }
    pipeline->failed = false;
    *out_result = result;
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_pipeline_next_delay(cleartty_render_pipeline *pipeline, uint32_t *out_ms) {
    if (!render_pipeline_active(pipeline) || pipeline->frame_prepared) return CLEARTTY_INVALID_STATE;
    if (out_ms == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t delay = pipeline->backend.idle_frame_interval_ms != 0u ?
        pipeline->backend.idle_frame_interval_ms : UINT32_MAX;
    if (pipeline->state.frame_delay_ms < delay) delay = pipeline->state.frame_delay_ms;
    pipeline->failed = true;
    if (pipeline->backend.next_frame_delay != NULL) {
        uint32_t dynamic = pipeline->backend.next_frame_delay(pipeline->backend.frame.context);
        if (dynamic == 0u) return CLEARTTY_INVALID_STATE;
        if (dynamic < delay) delay = dynamic;
    }
    pipeline->failed = false;
    *out_ms = delay;
    return CLEARTTY_OK;
}
