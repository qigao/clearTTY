#include <cleartty/render_pipeline.h>
#include "render_source_fixture.h"
#include <tinytest.h>

typedef struct pipeline_probe {
    cleartty_render_pipeline *pipeline;
    cleartty_render_scene *scene;
    size_t enters, exits, resizes, updates;
    cleartty_status enter_error, resize_error, update_error;
    bool cache_ready, sources_ready, exit_saw_old_cache, partial_entry_cleaned;
    uint32_t old_rows, old_cols;
    void *candidate;
} pipeline_probe;

static bool pipeline_frame_begin(void *context) { (void)context; return true; }
static void pipeline_frame_submit(void *context, const cleartty_pass *pass) { (void)context; (void)pass; }
static void pipeline_frame_present(void *context) { (void)context; }
static void pipeline_candidate_present(void *context) { (void)context; }

static void pipeline_observe(pipeline_probe *probe, uint32_t cols, uint32_t rows) {
    const cleartty_render_pipeline *p = probe->pipeline;
    const cleartty_render_scene *s = probe->scene;
    probe->cache_ready = p->state.rows == rows && p->state.cols == cols && !p->state.has_snapshot &&
        p->state.cells != NULL && p->state.dirty_words != NULL && p->state.graphemes != NULL &&
        p->row_instances != NULL && p->frame_instances != NULL && p->row_counts != NULL;
    probe->sources_ready = true;
    if (s->layout.count == 0u) {
        probe->sources_ready = s->source->terminal.screen.rows == rows && s->source->terminal.screen.cols == cols;
    } else for (uint32_t i = 0u; i < s->layout.count; ++i) {
        const cleartty_render_pane *pane = &s->layout.panes[i];
        if (pane->termio->terminal.screen.rows != pane->rows || pane->termio->terminal.screen.cols != pane->cols)
            probe->sources_ready = false;
    }
}
static cleartty_status pipeline_enter(void *context) {
    pipeline_probe *probe = context;
    ++probe->enters;
    pipeline_observe(probe, probe->pipeline->state.cols, probe->pipeline->state.rows);
    /* A failed enter owns and cleans its own partially prepared native state. */
    if (probe->enter_error != CLEARTTY_OK) probe->partial_entry_cleaned = true;
    return probe->enter_error;
}
static void pipeline_exit(void *context) {
    pipeline_probe *probe = context;
    ++probe->exits;
    probe->exit_saw_old_cache = probe->pipeline->state.rows == probe->old_rows &&
        probe->pipeline->state.cols == probe->old_cols &&
        probe->scene->source->terminal.screen.rows == probe->old_rows &&
        probe->scene->source->terminal.screen.cols == probe->old_cols;
}
static cleartty_status pipeline_resize(void *context, uint32_t cols, uint32_t rows) {
    pipeline_probe *probe = context;
    ++probe->resizes; pipeline_observe(probe, cols, rows);
    return probe->resize_error;
}
static cleartty_status pipeline_update(void *context, void *candidate, uint32_t cols, uint32_t rows) {
    pipeline_probe *probe = context;
    ++probe->updates; probe->candidate = candidate;
    pipeline_observe(probe, cols, rows);
    return probe->update_error;
}
static cleartty_status pipeline_prepare(cleartty_render_pipeline *p, const cleartty_render_thread_backend *backend) {
    cleartty_status status = cleartty_render_pipeline_init(cleartty_heap_allocator(), p, backend, 2u, 3u);
    return status == CLEARTTY_OK ? cleartty_render_pipeline_enter(p) : status;
}

suite("portable render reconfiguration") {
    static cleartty_termio left, right;
    static scene_probe io;
    static pipeline_probe probes[2];
    static cleartty_render_thread_backend backends[2];
    static cleartty_render_pipeline pipeline;
    static cleartty_render_scene scene;
    static cleartty_render_change change;
    before_each() {
        left = (cleartty_termio){0}; right = (cleartty_termio){0}; io = (scene_probe){0};
        pipeline = (cleartty_render_pipeline){0}; scene = (cleartty_render_scene){0};
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &left.terminal, 2u, 3u), CLEARTTY_OK);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &right.terminal, 2u, 3u), CLEARTTY_OK);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, cleartty_render_source_backend_bind(&io, &scene_io_vtable), &left), CLEARTTY_OK);
        for (size_t i = 0u; i < 2u; ++i) {
            probes[i] = (pipeline_probe){.pipeline = &pipeline, .scene = &scene, .old_rows = 2u, .old_cols = 3u};
            backends[i] = (cleartty_render_thread_backend){
                .frame = {&probes[i], pipeline_frame_begin, pipeline_frame_submit, pipeline_frame_present},
                .thread_enter = pipeline_enter, .thread_exit = pipeline_exit,
                .resize = pipeline_resize, .update = pipeline_update, .cell_width = 8u, .cell_height = 16u};
        }
        backends[1].frame.present = pipeline_candidate_present;
        backends[1].idle_frame_interval_ms = 7u;
        change = (cleartty_render_change){.kind = CLEARTTY_RENDER_CHANGE_SIZE, .cols = 4u, .rows = 3u};
    }
    after_each() {
        cleartty_render_pipeline_leave(&pipeline);
        cleartty_render_pipeline_destroy(&pipeline);
        cleartty_render_scene_destroy(&scene);
        cleartty_terminal_destroy(&right.terminal); cleartty_terminal_destroy(&left.terminal);
    }
    it("ends synchronization through the source port before retiring same-size caches") {
        check_equal(cleartty_render_pipeline_init(cleartty_heap_allocator(),&pipeline,&backends[0],2u,3u),CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_enter(&pipeline),CLEARTTY_OK);
        check_equal(scene_feed(&right,"\x1b[?2026hW"),CLEARTTY_OK);
        change = (cleartty_render_change){.kind = CLEARTTY_RENDER_CHANGE_SOURCE,.source = &right,.rows = 2u,.cols = 3u};
        check_equal(cleartty_render_pipeline_apply(&pipeline,&scene,&change),CLEARTTY_OK);
        check_equal(right.end_syncs,(size_t)1u); check_false(cleartty_screen_synchronized_output(&right.terminal.screen));
        check_equal(right.resizes,(size_t)0u); check_true(scene.source == &right);
    }
    it("fences a refused synchronization release before source or cache replacement") {
        check_equal(cleartty_render_pipeline_init(cleartty_heap_allocator(),&pipeline,&backends[0],2u,3u),CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_enter(&pipeline),CLEARTTY_OK);
        right.end_sync_error = CLEARTTY_IO_ERROR;
        change = (cleartty_render_change){.kind = CLEARTTY_RENDER_CHANGE_SOURCE,.source = &right,.rows = 2u,.cols = 3u};
        check_equal(cleartty_render_pipeline_apply(&pipeline,&scene,&change),CLEARTTY_IO_ERROR);
        check_true(pipeline.failed); check_true(scene.source == &left);
        check_equal(right.dimensions,(size_t)0u); check_equal(right.end_syncs,(size_t)1u);
    }

    it("admits backend and checked cache sizes before acquiring owners or invoking callbacks") {
        cleartty_render_thread_backend invalid = backends[0];
        invalid.frame.present = NULL;
        check_equal(cleartty_render_pipeline_init(cleartty_heap_allocator(), &pipeline, &invalid, 2u, 3u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_pipeline_init(cleartty_heap_allocator(), &pipeline, &backends[0], UINT32_MAX, UINT32_MAX), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(pipeline.state.cells); check_null(pipeline.row_counts);
        check_equal(probes[0].enters, (size_t)0u); check_equal(io.calls, (size_t)0u);
        check_equal(cleartty_render_pipeline_init(cleartty_heap_allocator(), &pipeline, &backends[0], 2u, 3u), CLEARTTY_OK);
        cleartty_cell *owner = pipeline.state.cells;
        check_equal(cleartty_render_pipeline_init(cleartty_heap_allocator(), &pipeline, &backends[1], 2u, 3u), CLEARTTY_INVALID_STATE);
        check_true(pipeline.state.cells == owner);
        check_true(pipeline.backend.frame.context == &probes[0]);
    }
    it("commits one theme to visible and hidden sources after resource preparation") {
        check_equal(pipeline_prepare(&pipeline,&backends[0]),CLEARTTY_OK);
        check_equal(scene_feed(&left,"\x1b]10;#ffffff\x07"),CLEARTTY_OK);
        cleartty_termio *sources[] = {&left,&right};
        change = (cleartty_render_change){.kind = CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES,.cols = 3u,.rows = 2u,
            .backend = backends[1], .layout = {.cols = 3u,.rows = 2u,.count = 1u},
            .theme = {.colors = cleartty_terminal_colors_defaults(),.sources = sources,.count = 2u}};
        change.layout.panes[0] = (cleartty_render_pane){&left,0u,0u,3u,2u};
        change.theme.colors.foreground = UINT32_C(0x112233ff);
        change.theme.colors.background = UINT32_C(0x223344ff);
        check_equal(cleartty_render_pipeline_apply(&pipeline,&scene,&change),CLEARTTY_OK);
        check_equal(probes[0].updates,(size_t)1u); check_false(pipeline.failed);
        check_equal(left.rebases,(size_t)1u); check_equal(right.rebases,(size_t)1u);
        check_equal(left.terminal.screen.colors.foreground,change.theme.colors.foreground);
        check_equal(left.terminal.screen.dynamic_colors.foreground,UINT32_C(0xffffffff));
        check_equal(right.terminal.screen.dynamic_colors.foreground,change.theme.colors.foreground);
        check_equal(right.terminal.screen.colors.background,change.theme.colors.background);
        check_equal(right.resizes,(size_t)0u); check_equal(right.syncs,(size_t)0u);
        check_equal(left.terminal.screen.cells[0].codepoint,(uint32_t)' ');
    }
    it("rejects incomplete and malformed theme admission before changing resources or baselines") {
        check_equal(pipeline_prepare(&pipeline,&backends[0]),CLEARTTY_OK);
        cleartty_termio *sources[] = {&left,&right};
        cleartty_render_change valid = {.kind = CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES,.cols = 3u,.rows = 2u,
            .backend = backends[1],.layout = {.cols = 3u,.rows = 2u,.count = 1u},
            .theme = {.colors = cleartty_terminal_colors_defaults(),.sources = sources,.count = 2u}};
        valid.layout.panes[0] = (cleartty_render_pane){&left,0u,0u,3u,2u};
        for (unsigned variant = 0u; variant < 7u; ++variant) {
            change = valid; sources[0] = &left; sources[1] = &right;
            if (variant == 0u) change.theme.colors.cursor_text = 0u;
            else if (variant == 1u) change.theme.sources = NULL;
            else if (variant == 2u) sources[1] = &left;
            else if (variant == 3u) sources[1] = NULL;
            else if (variant == 4u) { change.theme.sources = &sources[1]; change.theme.count = 1u; }
            else if (variant == 5u) change.theme.count = 0u;
            else change.theme.count = SIZE_MAX;
            check_equal(cleartty_render_pipeline_apply(&pipeline,&scene,&change),
                variant == 6u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_ARGUMENT);
            check_false(pipeline.failed); check_equal(probes[0].updates,(size_t)0u);
            check_equal(left.rebases+right.rebases,(size_t)0u); check_equal(io.calls,(size_t)0u);
        }
    }
    it("does not recolor any source when candidate resource preparation refuses") {
        check_equal(pipeline_prepare(&pipeline,&backends[0]),CLEARTTY_OK);
        probes[0].update_error = CLEARTTY_CAPACITY_EXCEEDED;
        cleartty_termio *sources[] = {&left,&right};
        change = (cleartty_render_change){.kind = CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES,.cols = 3u,.rows = 2u,
            .backend = backends[1],.layout = {.cols = 3u,.rows = 2u,.count = 1u},
            .theme = {.colors = cleartty_terminal_colors_defaults(),.sources = sources,.count = 2u}};
        change.layout.panes[0] = (cleartty_render_pane){&left,0u,0u,3u,2u};
        change.theme.colors.background = UINT32_C(0x112233ff);
        check_equal(cleartty_render_pipeline_apply(&pipeline,&scene,&change),CLEARTTY_CAPACITY_EXCEEDED);
        check_true(pipeline.failed); check_equal(left.rebases+right.rebases,(size_t)0u);
        check_equal(left.terminal.screen.colors.background,UINT32_C(0x000000ff));
        check_equal(right.terminal.screen.colors.background,UINT32_C(0x000000ff));
    }
    it("fences a source rebase failure without preparing or publishing a partial frame") {
        check_equal(pipeline_prepare(&pipeline,&backends[0]),CLEARTTY_OK);
        right.rebase_error = CLEARTTY_IO_ERROR;
        cleartty_termio *sources[] = {&left,&right};
        change = (cleartty_render_change){.kind = CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES,.cols = 3u,.rows = 2u,
            .backend = backends[1],.layout = {.cols = 3u,.rows = 2u,.count = 1u},
            .theme = {.colors = cleartty_terminal_colors_defaults(),.sources = sources,.count = 2u}};
        change.layout.panes[0] = (cleartty_render_pane){&left,0u,0u,3u,2u};
        change.theme.colors.background = UINT32_C(0x112233ff);
        check_equal(cleartty_render_pipeline_apply(&pipeline,&scene,&change),CLEARTTY_IO_ERROR);
        check_true(pipeline.failed);
        check_equal(left.terminal.screen.colors.background,change.theme.colors.background);
        check_equal(right.terminal.screen.colors.background,UINT32_C(0x000000ff));
        check_equal(cleartty_render_pipeline_prepare(&pipeline,&scene),CLEARTTY_INVALID_STATE);
    }
    it("enters and leaves once and cannot restart the retired backend") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_enter(&pipeline), CLEARTTY_INVALID_STATE);
        cleartty_render_pipeline_leave(&pipeline); cleartty_render_pipeline_leave(&pipeline);
        check_equal(probes[0].enters, (size_t)1u); check_equal(probes[0].exits, (size_t)1u);
        check_equal(cleartty_render_pipeline_enter(&pipeline), CLEARTTY_INVALID_STATE);
        cleartty_render_pipeline_destroy(&pipeline);
        check_null(pipeline.state.cells); check_null(pipeline.row_instances); check_null(pipeline.frame_instances);
        check_equal(probes[0].exits, (size_t)1u); check_not_null(left.terminal.screen.cells);
    }
    it("leaves partial entry cleanup to its provider and fences reentry") {
        probes[0].enter_error = CLEARTTY_IO_ERROR;
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_IO_ERROR);
        check_true(pipeline.failed); check_false(pipeline.entered); check_true(probes[0].partial_entry_cleaned);
        check_equal(cleartty_render_pipeline_enter(&pipeline), CLEARTTY_INVALID_STATE);
        cleartty_render_pipeline_leave(&pipeline);
        check_equal(probes[0].enters, (size_t)1u); check_equal(probes[0].exits, (size_t)0u);
    }
    it("rebuilds CPU snapshot storage after terminal sizing and before backend resize") {
        size_t copied;
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        check_equal(scene_feed(&left, "old"), CLEARTTY_OK);
        check_equal(cleartty_render_scene_sync(&scene, &pipeline.state, 0u, 0u, &copied), CLEARTTY_OK);
        check_true(pipeline.state.has_snapshot);
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_OK);
        check_equal(left.resizes, (size_t)1u); check_equal(probes[0].resizes, (size_t)1u);
        check_true(probes[0].sources_ready); check_true(probes[0].cache_ready);
        check_equal(pipeline.state.rows, 3u); check_equal(pipeline.state.cols, 4u);
        check_false(pipeline.state.has_snapshot); check_true(pipeline.entered); check_false(pipeline.failed);
        check_equal(probes[0].exits, (size_t)0u); check_equal(probes[0].enters, (size_t)1u);
    }
    it("publishes prepared callbacks on update while retaining the entered active context") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        change.kind = CLEARTTY_RENDER_CHANGE_RESOURCES; change.backend = backends[1];
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_OK);
        check_equal(probes[0].updates, (size_t)1u); check_true(probes[0].candidate == &probes[1]);
        check_true(probes[0].sources_ready); check_true(probes[0].cache_ready);
        check_true(pipeline.backend.frame.context == &probes[0]);
        check_true(pipeline.backend.frame.present == pipeline_candidate_present);
        check_equal(pipeline.backend.idle_frame_interval_ms, 7u);
        check_equal(probes[1].enters + probes[1].exits, (size_t)0u);
        cleartty_render_pipeline_leave(&pipeline);
        check_equal(probes[0].exits, (size_t)1u); check_equal(probes[1].exits, (size_t)0u);
    }
    it("exits the old backend before resizing and entering a full replacement") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        change.kind = CLEARTTY_RENDER_CHANGE_BACKEND; change.backend = backends[1];
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_OK);
        check_true(probes[0].exit_saw_old_cache); check_equal(probes[0].exits, (size_t)1u);
        check_true(probes[1].sources_ready); check_true(probes[1].cache_ready);
        check_equal(probes[1].enters, (size_t)1u); check_equal(probes[0].resizes, (size_t)0u);
        check_true(pipeline.backend.frame.context == &probes[1]);
        cleartty_render_pipeline_leave(&pipeline); cleartty_render_pipeline_leave(&pipeline);
        check_equal(probes[0].exits, (size_t)1u); check_equal(probes[1].exits, (size_t)1u);
    }
    it("keeps equal-size selected IO intact but creates a fresh cache and resizes the surface") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        change.kind = CLEARTTY_RENDER_CHANGE_SOURCE; change.source = &right; change.cols = 3u; change.rows = 2u;
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_OK);
        check_true(scene.source == &right); check_equal(right.resizes + left.resizes, (size_t)0u);
        check_equal(probes[0].resizes, (size_t)1u); check_true(probes[0].cache_ready);
        check_true(probes[0].sources_ready); check_false(pipeline.state.has_snapshot);
    }
    for (unsigned resources = 0u; resources < 2u; ++resources) {
    it("prepares every pane and the composite cache before updating the surface, resources=%u", resources) {
        if (resources != 0u) backends[0].resize = NULL;
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        change.kind = resources != 0u ? CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES : CLEARTTY_RENDER_CHANGE_LAYOUT;
        change.cols = 7u; change.rows = 3u; change.backend = backends[1];
        change.layout = (cleartty_render_layout){.cols = 7u, .rows = 3u, .count = 2u, .focused = 1u,
            .panes = {{&left, 0u, 0u, 3u, 2u}, {&right, 4u, 1u, 3u, 2u}}};
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_OK);
        check_true(scene.source == &right); check_equal(scene.layout.count, 2u);
        check_equal(left.resizes + right.resizes, (size_t)0u);
        check_true(probes[0].sources_ready); check_true(probes[0].cache_ready);
        check_equal(probes[0].updates, (size_t)resources);
        check_equal(probes[0].resizes, resources != 0u ? (size_t)0u : (size_t)1u);
        change.kind = CLEARTTY_RENDER_CHANGE_SIZE;
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_INVALID_STATE);
        check_false(pipeline.failed);
    }
    }
    it("rejects bad requests before changing any owner or calling a dependency") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        cleartty_cell *owner = pipeline.state.cells;
        for (unsigned invalid = 0u; invalid < 7u; ++invalid) {
            cleartty_render_change bad = change;
            switch (invalid) {
            case 0u: bad.cols = 0u; break;
            case 1u: bad.kind = (cleartty_render_change_kind)99; break;
            case 2u: bad.kind = CLEARTTY_RENDER_CHANGE_SOURCE; bad.source = &left; break;
            case 3u: bad.kind = CLEARTTY_RENDER_CHANGE_BACKEND; bad.backend = backends[1]; bad.backend.frame.present = NULL; break;
            case 4u: bad.kind = CLEARTTY_RENDER_CHANGE_RESOURCES; bad.backend = backends[0]; break;
            case 5u: bad.kind = CLEARTTY_RENDER_CHANGE_RESOURCES; bad.backend = backends[1]; bad.backend.update = NULL; break;
            default: bad.kind = CLEARTTY_RENDER_CHANGE_LAYOUT; break;
            }
            check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &bad), CLEARTTY_INVALID_ARGUMENT);
            check_true(pipeline.state.cells == owner); check_true(scene.source == &left);
            check_false(pipeline.failed); check_false(scene.failed);
        }
        check_equal(io.calls, (size_t)0u); check_equal(probes[0].resizes + probes[0].updates + probes[0].exits, (size_t)0u);
    }
    it("retains old CPU and active-backend cleanup duties when source resize fails") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        cleartty_cell *owner = pipeline.state.cells;
        left.resize_error = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_DEPENDENCY_ERROR);
        check_true(pipeline.failed); check_true(pipeline.entered); check_true(pipeline.state.cells == owner);
        check_equal(probes[0].resizes, (size_t)0u);
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_INVALID_STATE);
        check_equal(left.resizes, (size_t)1u);
        cleartty_render_pipeline_leave(&pipeline); check_equal(probes[0].exits, (size_t)1u);
    }
    it("fences failed surface resize after terminal and CPU cache preparation") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        probes[0].resize_error = CLEARTTY_IO_ERROR;
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_IO_ERROR);
        check_true(probes[0].cache_ready); check_true(probes[0].sources_ready);
        check_true(pipeline.entered); check_true(pipeline.failed); check_false(scene.failed);
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_INVALID_STATE);
        check_equal(probes[0].resizes, (size_t)1u);
        cleartty_render_pipeline_leave(&pipeline); check_equal(probes[0].exits, (size_t)1u);
    }
    it("does not admit a failed resource candidate or retry its transfer") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        probes[0].update_error = CLEARTTY_OUT_OF_MEMORY;
        change.kind = CLEARTTY_RENDER_CHANGE_RESOURCES; change.backend = backends[1];
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_OUT_OF_MEMORY);
        check_true(pipeline.backend.frame.context == &probes[0]);
        check_true(pipeline.backend.frame.present == pipeline_frame_present);
        check_equal(pipeline.backend.idle_frame_interval_ms, 0u);
        check_true(pipeline.entered); check_true(pipeline.failed); check_true(probes[0].cache_ready);
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_INVALID_STATE);
        check_equal(probes[0].updates, (size_t)1u);
        cleartty_render_pipeline_leave(&pipeline);
        check_equal(probes[0].exits, (size_t)1u); check_equal(probes[1].enters + probes[1].exits, (size_t)0u);
    }
    it("never re-exits the replaced backend when later source preparation fails") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        left.resize_error = CLEARTTY_IO_ERROR;
        change.kind = CLEARTTY_RENDER_CHANGE_BACKEND; change.backend = backends[1];
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_IO_ERROR);
        check_true(probes[0].exit_saw_old_cache); check_true(pipeline.failed); check_false(pipeline.entered);
        check_equal(probes[0].exits, (size_t)1u); check_equal(probes[1].enters, (size_t)0u);
        cleartty_render_pipeline_leave(&pipeline); check_equal(probes[0].exits, (size_t)1u);
    }
    it("does not exit a replacement whose entry failed and cleaned its partial state") {
        check_equal(pipeline_prepare(&pipeline, &backends[0]), CLEARTTY_OK);
        probes[1].enter_error = CLEARTTY_DEPENDENCY_ERROR;
        change.kind = CLEARTTY_RENDER_CHANGE_BACKEND; change.backend = backends[1];
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &change), CLEARTTY_DEPENDENCY_ERROR);
        check_true(probes[1].cache_ready); check_true(probes[1].sources_ready); check_true(probes[1].partial_entry_cleaned);
        check_true(pipeline.failed); check_false(pipeline.entered);
        check_equal(probes[0].exits, (size_t)1u); check_equal(probes[1].enters, (size_t)1u);
        cleartty_render_pipeline_leave(&pipeline); check_equal(probes[1].exits, (size_t)0u);
    }
}
