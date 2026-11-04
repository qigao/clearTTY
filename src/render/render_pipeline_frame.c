#include <cleartty/render_pipeline.h>
#include <string.h>

static gty_status gty_render_pipeline_rebuild(gty_render_pipeline *pipeline,
                                            size_t *out_rows_rebuilt,
                                            uint32_t *out_glyph_count) {
    uint32_t row;
    size_t rebuilt = 0u;
    size_t glyph_count = 0u;
    for (row = 0u; row < pipeline->state.rows; ++row) {
        if (gty_render_state_row_dirty(&pipeline->state, row)) {
            size_t count = 0u;
            gty_cell_text *output = pipeline->row_instances +
                (size_t)row * pipeline->state.cols;
            gty_status status = pipeline->backend.build_row != NULL ?
                pipeline->backend.build_row(pipeline->backend.frame.context,
                    &pipeline->state, row, output, (size_t)pipeline->state.cols, &count) :
                gty_cell_builder_build_row(&pipeline->state, row, output,
                    (size_t)pipeline->state.cols, &count);
            if (status != GTY_OK) return status;
            if (count > (size_t)pipeline->state.cols) return GTY_CAPACITY_EXCEEDED;
            pipeline->row_counts[row] = count;
            gty_render_state_mark_row_clean(&pipeline->state, row);
            ++rebuilt;
        }
        if (pipeline->row_counts[row] > (size_t)UINT32_MAX - glyph_count)
            return GTY_CAPACITY_EXCEEDED;
        glyph_count += pipeline->row_counts[row];
    }
    *out_rows_rebuilt = rebuilt;
    *out_glyph_count = (uint32_t)glyph_count;
    return GTY_OK;
}

static void gty_render_pipeline_flatten(gty_render_pipeline *pipeline) {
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

static bool gty_render_pipeline_active(const gty_render_pipeline *pipeline) {
    return pipeline != NULL && pipeline->state.cells != NULL && pipeline->entered && !pipeline->failed;
}

gty_status gty_render_pipeline_prepare(gty_render_pipeline *pipeline, gty_render_scene *scene) {
    if (!gty_render_pipeline_active(pipeline) || pipeline->frame_prepared) return GTY_INVALID_STATE;
    if (scene == NULL) return GTY_INVALID_ARGUMENT;
    const uint32_t row = pipeline->state.cursor_row, col = pipeline->state.cursor_col;
    const bool visible = pipeline->state.cursor_visible;
    const gty_cursor_style style = pipeline->state.cursor_style;
    gty_render_frame_work work = {0};
    pipeline->failed = true;
    gty_status status = gty_render_scene_sync(scene, &pipeline->state,
        pipeline->backend.cell_width, pipeline->backend.cell_height, &work.copied_rows);
    if (status != GTY_OK) return status;
    work.cursor_changed = row != pipeline->state.cursor_row || col != pipeline->state.cursor_col ||
        visible != pipeline->state.cursor_visible || style != pipeline->state.cursor_style;
    status = gty_render_pipeline_rebuild(pipeline, &work.rows_rebuilt, &work.glyph_count);
    if (status != GTY_OK) return status;
    pipeline->frame_work = work;
    pipeline->frame_prepared = true;
    pipeline->failed = false;
    return GTY_OK;
}

gty_status gty_render_pipeline_present(gty_render_pipeline *pipeline, bool force,
    uint32_t clear_rgba, gty_render_frame_result *out_result) {
    if (!gty_render_pipeline_active(pipeline) || !pipeline->frame_prepared) return GTY_INVALID_STATE;
    if (out_result == NULL) return GTY_INVALID_ARGUMENT;
    const gty_render_frame_work work = pipeline->frame_work;
    gty_render_frame_result result = {.rows_rebuilt = work.rows_rebuilt};
    pipeline->frame_prepared = false;
    pipeline->frame_work = (gty_render_frame_work){0};
    pipeline->failed = true;
    if (work.copied_rows != 0u || force || work.cursor_changed) {
        gty_pass pass;
        gty_status status = gty_frame_build(&pass, clear_rgba, work.glyph_count);
        if (status == GTY_OK && (work.copied_rows != 0u || work.cursor_changed) && pipeline->backend.upload_snapshot != NULL)
            status = pipeline->backend.upload_snapshot(pipeline->backend.frame.context, &pipeline->state);
        if (status == GTY_OK && work.copied_rows != 0u && pipeline->backend.upload_cells != NULL) {
            gty_render_pipeline_flatten(pipeline);
            status = pipeline->backend.upload_cells(pipeline->backend.frame.context,
                pipeline->frame_instances, (size_t)work.glyph_count);
        }
        if (status != GTY_OK) return status;
        status = gty_render_frame(&pipeline->backend.frame, &pass);
        if (pipeline->backend.frame_status != NULL) {
            gty_status backend_status = pipeline->backend.frame_status(pipeline->backend.frame.context);
            if (backend_status != GTY_OK) status = backend_status;
        }
        if (status != GTY_OK) return status;
        result.presented = true;
    }
    pipeline->failed = false;
    *out_result = result;
    return GTY_OK;
}

gty_status gty_render_pipeline_next_delay(gty_render_pipeline *pipeline, uint32_t *out_ms) {
    if (!gty_render_pipeline_active(pipeline) || pipeline->frame_prepared) return GTY_INVALID_STATE;
    if (out_ms == NULL) return GTY_INVALID_ARGUMENT;
    uint32_t delay = pipeline->backend.idle_frame_interval_ms != 0u ?
        pipeline->backend.idle_frame_interval_ms : UINT32_MAX;
    if (pipeline->state.frame_delay_ms < delay) delay = pipeline->state.frame_delay_ms;
    pipeline->failed = true;
    if (pipeline->backend.next_frame_delay != NULL) {
        uint32_t dynamic = pipeline->backend.next_frame_delay(pipeline->backend.frame.context);
        if (dynamic == 0u) return GTY_INVALID_STATE;
        if (dynamic < delay) delay = dynamic;
    }
    pipeline->failed = false;
    *out_ms = delay;
    return GTY_OK;
}
