#include <cleartty/render_pipeline.h>
#include "render_source_fixture.h"
#include "allocation_fixture.h"
#include <tinytest.h>

static bool allocation_frame_begin(void *self) { (void)self; return true; }
static void allocation_frame_submit(void *self, const gty_pass *pass) { (void)self; (void)pass; }
static void allocation_frame_present(void *self) { (void)self; }
static gty_status allocation_frame_resize(void *self, uint32_t cols, uint32_t rows) {
    (void)self; (void)cols; (void)rows; return GTY_OK;
}
/* Requested arrays plus the measured opaque grapheme block; images separate. */
static size_t allocation_cache_bytes(uint32_t rows, uint32_t cols, size_t grapheme_bytes) {
    return (size_t)rows*cols*(sizeof(gty_cell)+2u*sizeof(gty_cell_text))+
        (((size_t)rows+63u)/64u)*sizeof(uint64_t)+(size_t)rows*sizeof(size_t)+grapheme_bytes;
}
suite("explicit render storage ownership") {
    static allocation_probe probe;
    static stl_allocator allocator;
    static gty_render_state snapshot;
    static gty_render_pipeline pipeline;
    static gty_render_scene scene;
    static gty_termio left, right;
    static scene_probe source;
    static gty_render_thread_backend backend;
    static gty_grapheme_store *measured;
    static size_t grapheme_bytes;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        allocator = allocation_probe_allocator(&probe);
        check_equal(gty_grapheme_store_create(allocator, &measured), GTY_OK);
        grapheme_bytes = probe.used;
        gty_grapheme_store_destroy(measured); measured = NULL;
        probe.calls = probe.peak = 0u;
        snapshot = (gty_render_state){0}; pipeline = (gty_render_pipeline){0}; scene = (gty_render_scene){0};
        left = (gty_termio){0}; right = (gty_termio){0}; source = (scene_probe){0};
        check_equal(gty_terminal_init(gty_heap_allocator(), &left.terminal, 2u, 3u), GTY_OK);
        check_equal(gty_terminal_init(gty_heap_allocator(), &right.terminal, 2u, 3u), GTY_OK);
        backend = (gty_render_thread_backend){.frame = {&probe, allocation_frame_begin, allocation_frame_submit, allocation_frame_present},
            .resize = allocation_frame_resize};
    }
    after_each() {
        gty_grapheme_store_destroy(measured); measured = NULL;
        gty_render_pipeline_leave(&pipeline); gty_render_pipeline_destroy(&pipeline);
        gty_render_scene_destroy(&scene); gty_render_state_destroy(&snapshot);
        gty_terminal_destroy(&right.terminal); gty_terminal_destroy(&left.terminal);
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
    }
    it("requires an explicit complete allocator without selecting another one") {
        stl_allocator invalid = {0};
        check_equal(gty_render_state_init(invalid, &snapshot, 2u, 3u), GTY_INVALID_ARGUMENT);
        check_equal(gty_render_pipeline_init(invalid, &pipeline, &backend, 2u, 3u), GTY_INVALID_ARGUMENT);
        check_equal(gty_render_scene_init(invalid, &scene, gty_render_source_backend_bind(&source, &scene_io_vtable), &left), GTY_INVALID_ARGUMENT);
        check_equal(probe.calls, (size_t)0u); check_null(snapshot.cells); check_null(scene.source);
    }
    it("charges snapshot arrays and frees their allocated extents despite malformed public dimensions") {
        check_equal(gty_render_state_init(allocator, &snapshot, 2u, 3u), GTY_OK);
        check_equal(probe.calls, (size_t)3u);
        check_equal(probe.used, 6u*sizeof(gty_cell)+sizeof(uint64_t)+grapheme_bytes);
        snapshot.rows = snapshot.cols = UINT32_MAX; snapshot.dirty_word_count = SIZE_MAX;
        gty_render_state_destroy(&snapshot); check_equal(probe.used, (size_t)0u);
    }
    for (size_t failure = 1u; failure <= 3u; ++failure) {
    it("cleans partial snapshot storage after allocation failure point=%zu", failure) {
        probe.fail_at = failure;
        check_equal(gty_render_state_init(allocator, &snapshot, 2u, 3u), GTY_OUT_OF_MEMORY);
        check_equal(probe.calls, failure); check_null(snapshot.cells); check_null(snapshot.graphemes);
        check_equal(probe.used, (size_t)0u);
    }
    }
    it("propagates grapheme capacity rejection after admitting snapshot arrays") {
        probe.fail_at = 3u; probe.failure = STL_CAPACITY_EXCEEDED;
        check_equal(gty_render_state_init(allocator, &snapshot, 2u, 3u), GTY_CAPACITY_EXCEEDED);
        check_equal(probe.calls, (size_t)3u); check_equal(probe.used, (size_t)0u);
        check_null(snapshot.cells); check_null(snapshot.graphemes);
    }
    for (size_t failure = 1u; failure <= 6u; ++failure) {
    it("cleans every admitted pipeline array after constructor failure point=%zu", failure) {
        probe.fail_at = failure;
        check_equal(gty_render_pipeline_init(allocator, &pipeline, &backend, 2u, 3u), GTY_OUT_OF_MEMORY);
        check_equal(probe.calls, failure); check_equal(probe.used, (size_t)0u);
        check_null(pipeline.state.cells); check_null(pipeline.row_instances); check_null(pipeline.row_counts);
    }
    }
    for (size_t failure = 1u; failure <= 6u; ++failure) {
    it("retains old cache ownership but fences execution after replacement failure point=%zu", failure) {
        check_equal(gty_render_scene_init(gty_heap_allocator(), &scene,
            gty_render_source_backend_bind(&source, &scene_io_vtable), &left), GTY_OK);
        check_equal(gty_render_pipeline_init(allocator, &pipeline, &backend, 2u, 3u), GTY_OK);
        check_equal(gty_render_pipeline_enter(&pipeline), GTY_OK);
        gty_cell *cells = pipeline.state.cells; gty_cell_text *row = pipeline.row_instances, *frame = pipeline.frame_instances;
        size_t *counts = pipeline.row_counts; size_t before = probe.used, calls = probe.calls;
        probe.fail_at = calls+failure;
        const gty_render_change resize = {.kind = GTY_RENDER_CHANGE_SIZE, .cols = 4u, .rows = 3u};
        check_equal(gty_render_pipeline_apply(&pipeline, &scene, &resize), GTY_OUT_OF_MEMORY);
        check_true(pipeline.failed); check_true(pipeline.state.cells == cells);
        check_true(pipeline.row_instances == row); check_true(pipeline.frame_instances == frame); check_true(pipeline.row_counts == counts);
        check_equal(probe.used, before); check_equal(probe.calls, calls+failure);
        check_equal(gty_render_pipeline_apply(&pipeline, &scene, &resize), GTY_INVALID_STATE);
    }
    }
    it("charges old and candidate caches until successful replacement commits") {
        check_equal(gty_render_scene_init(gty_heap_allocator(), &scene,
            gty_render_source_backend_bind(&source, &scene_io_vtable), &left), GTY_OK);
        check_equal(gty_render_pipeline_init(allocator, &pipeline, &backend, 2u, 3u), GTY_OK);
        check_equal(gty_render_pipeline_enter(&pipeline), GTY_OK);
        size_t old = allocation_cache_bytes(2u, 3u, grapheme_bytes), next = allocation_cache_bytes(3u, 4u, grapheme_bytes);
        check_equal(probe.used, old);
        const gty_render_change resize = {.kind = GTY_RENDER_CHANGE_SIZE, .cols = 4u, .rows = 3u};
        check_equal(gty_render_pipeline_apply(&pipeline, &scene, &resize), GTY_OK);
        check_equal(probe.used, next); check_equal(probe.peak, old+next);
        check_equal(probe.calls, (size_t)12u); check_equal(probe.live, (size_t)6u);
    }
    it("propagates capacity for old plus candidate instead of freeing old storage or retrying") {
        check_equal(gty_render_scene_init(gty_heap_allocator(), &scene,
            gty_render_source_backend_bind(&source, &scene_io_vtable), &left), GTY_OK);
        check_equal(gty_render_pipeline_init(allocator, &pipeline, &backend, 2u, 3u), GTY_OK);
        check_equal(gty_render_pipeline_enter(&pipeline), GTY_OK);
        size_t old = probe.used; gty_cell *cells = pipeline.state.cells;
        probe.limit = old+allocation_cache_bytes(3u, 4u, grapheme_bytes)-1u;
        const gty_render_change resize = {.kind = GTY_RENDER_CHANGE_SIZE, .cols = 4u, .rows = 3u};
        check_equal(gty_render_pipeline_apply(&pipeline, &scene, &resize), GTY_CAPACITY_EXCEEDED);
        check_true(pipeline.failed); check_true(pipeline.state.cells == cells);
        check_equal(probe.used, old); check_equal(probe.calls, (size_t)12u);
    }
    for (size_t failure = 1u; failure <= 6u; ++failure) {
    it("uses the selected allocator for every pane snapshot and releases partial layout point=%zu", failure) {
        check_equal(gty_render_scene_init(allocator, &scene,
            gty_render_source_backend_bind(&source, &scene_io_vtable), &left), GTY_OK);
        const gty_render_layout layout = {.cols = 6u, .rows = 2u, .count = 2u,
            .panes = {{&left, 0u, 0u, 3u, 2u}, {&right, 3u, 0u, 3u, 2u}}};
        probe.fail_at = failure;
        check_equal(gty_render_scene_set_layout(&scene, &layout), GTY_OUT_OF_MEMORY);
        check_true(scene.failed); check_equal(probe.calls, failure);
        gty_render_scene_destroy(&scene); check_equal(probe.used, (size_t)0u);
    }
    }
}
