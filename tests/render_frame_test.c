#include <cleartty/render_pipeline.h>
#include "render_source_fixture.h"
#include <tinytest.h>
#include <stdlib.h>

enum frame_event {
    FRAME_ROW0 = 1, FRAME_ROW1, FRAME_SNAPSHOT, FRAME_CELLS,
    FRAME_BEGIN, FRAME_SUBMIT, FRAME_PRESENT, FRAME_STATUS, FRAME_DELAY
};
enum { FRAME_TRACE_CAPACITY = 64, FRAME_CELL_CAPACITY = 8 };
typedef struct frame_probe {
    unsigned events[FRAME_TRACE_CAPACITY];
    size_t event_count, builds[2], snapshots, uploads, begins, submits, presents, statuses, delays, exits;
    cleartty_status build_error, snapshot_error, upload_error, status_error;
    bool oversized, begin_ok;
    uint32_t dynamic_delay, cursor_col;
    bool cursor_visible;
    cleartty_cursor_style cursor_style;
    size_t image_count, cell_count;
    cleartty_cell_text cells[FRAME_CELL_CAPACITY];
    cleartty_pass pass;
} frame_probe;

static void frame_trace(frame_probe *p, unsigned event) {
    if (p->event_count == FRAME_TRACE_CAPACITY) abort();
    p->events[p->event_count++] = event;
}
static cleartty_status frame_build_row(void *context, const cleartty_render_state *state, uint32_t row,
    cleartty_cell_text *cells, size_t capacity, size_t *out_count) {
    frame_probe *p = context;
    if (row >= 2u) abort();
    ++p->builds[row]; frame_trace(p, row == 0u ? FRAME_ROW0 : FRAME_ROW1);
    if (p->build_error != CLEARTTY_OK) { *out_count = capacity; return p->build_error; }
    if (p->oversized) { *out_count = capacity + 1u; return CLEARTTY_OK; }
    return cleartty_cell_builder_build_row(state, row, cells, capacity, out_count);
}
static cleartty_status frame_snapshot(void *context, const cleartty_render_state *state) {
    frame_probe *p = context;
    ++p->snapshots; frame_trace(p, FRAME_SNAPSHOT);
    p->cursor_col = state->cursor_col; p->cursor_visible = state->cursor_visible;
    p->cursor_style = state->cursor_style; p->image_count = state->images.count;
    return p->snapshot_error;
}
static cleartty_status frame_cells(void *context, const cleartty_cell_text *cells, size_t count) {
    frame_probe *p = context;
    ++p->uploads; frame_trace(p, FRAME_CELLS);
    if (count > FRAME_CELL_CAPACITY) return CLEARTTY_CAPACITY_EXCEEDED;
    p->cell_count = count;
    if (count != 0u) memcpy(p->cells, cells, count * sizeof(*cells));
    return p->upload_error;
}
static bool frame_begin(void *context) {
    frame_probe *p = context; ++p->begins; frame_trace(p, FRAME_BEGIN); return p->begin_ok;
}
static void frame_submit(void *context, const cleartty_pass *pass) {
    frame_probe *p = context; ++p->submits; p->pass = *pass; frame_trace(p, FRAME_SUBMIT);
}
static void frame_present(void *context) {
    frame_probe *p = context; ++p->presents; frame_trace(p, FRAME_PRESENT);
}
static cleartty_status frame_status(void *context) {
    frame_probe *p = context; ++p->statuses; frame_trace(p, FRAME_STATUS); return p->status_error;
}
static uint32_t frame_delay(void *context) {
    frame_probe *p = context; ++p->delays; frame_trace(p, FRAME_DELAY); return p->dynamic_delay;
}
static void frame_exit(void *context) { ++((frame_probe *)context)->exits; }

static cleartty_status frame_start(cleartty_render_pipeline *p, const cleartty_render_thread_backend *backend) {
    cleartty_status status = cleartty_render_pipeline_init(cleartty_heap_allocator(), p, backend, 2u, 4u);
    return status == CLEARTTY_OK ? cleartty_render_pipeline_enter(p) : status;
}
static cleartty_status frame_paint(cleartty_render_pipeline *p, cleartty_render_scene *scene, cleartty_render_frame_result *result) {
    cleartty_status status = cleartty_render_pipeline_prepare(p, scene);
    return status == CLEARTTY_OK ? cleartty_render_pipeline_present(p, false, UINT32_C(0x102030ff), result) : status;
}

suite("portable frame execution and deadlines") {
    static cleartty_termio source;
    static scene_probe io;
    static frame_probe probe;
    static cleartty_render_pipeline pipeline;
    static cleartty_render_scene scene;
    static cleartty_render_thread_backend backend;
    static cleartty_render_frame_result result;
    before_each() {
        source = (cleartty_termio){0}; io = (scene_probe){0};
        probe = (frame_probe){.begin_ok = true, .dynamic_delay = UINT32_MAX};
        pipeline = (cleartty_render_pipeline){0}; scene = (cleartty_render_scene){0};
        result = (cleartty_render_frame_result){.presented = true, .rows_rebuilt = 77u};
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &source.terminal, 2u, 4u), CLEARTTY_OK);
        source.terminal.screen.cell_width = 8u; source.terminal.screen.cell_height = 16u;
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, cleartty_render_source_backend_bind(&io, &scene_io_vtable), &source), CLEARTTY_OK);
        backend = (cleartty_render_thread_backend){
            .frame = {&probe, frame_begin, frame_submit, frame_present}, .thread_exit = frame_exit,
            .build_row = frame_build_row, .upload_snapshot = frame_snapshot, .upload_cells = frame_cells,
            .frame_status = frame_status, .next_frame_delay = frame_delay, .cell_width = 8u, .cell_height = 16u};
    }
    after_each() {
        cleartty_render_pipeline_leave(&pipeline);
        cleartty_render_pipeline_destroy(&pipeline);
        cleartty_render_scene_destroy(&scene);
        cleartty_terminal_destroy(&source.terminal);
    }
    it("builds dirty rows then uploads an ordered complete frame before querying a deadline") {
        const unsigned expected[] = {FRAME_ROW0, FRAME_ROW1, FRAME_SNAPSHOT, FRAME_CELLS,
            FRAME_BEGIN, FRAME_SUBMIT, FRAME_PRESENT, FRAME_STATUS};
        check_equal(scene_feed(&source, "A\x1b[2;1HB"), CLEARTTY_OK);
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        check_true(result.presented); check_equal(result.rows_rebuilt, (size_t)2u);
        check_equal(probe.event_count, sizeof(expected) / sizeof(expected[0]));
        check_equal(probe.events, expected, sizeof(expected));
        check_equal(probe.cell_count, (size_t)2u);
        check_equal(probe.cells[0].glyph_x, (uint32_t)'A'); check_equal(probe.cells[1].glyph_x, (uint32_t)'B');
        check_equal(probe.pass.clear_rgba, UINT32_C(0x102030ff));
        check_equal(probe.pass.steps[2].count, 2u); check_equal(probe.delays, (size_t)0u);
        uint32_t delay = 77u;
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_OK);
        check_equal(delay, UINT32_MAX); check_equal(probe.events[probe.event_count - 1u], (unsigned)FRAME_DELAY);
    }
    it("rebuilds only a changed row and flattens it with the retained clean row") {
        check_equal(scene_feed(&source, "A\x1b[2;1HB"), CLEARTTY_OK);
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        probe.event_count = 0u;
        check_equal(scene_feed(&source, "\x1b[1;2HX"), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        check_equal(result.rows_rebuilt, (size_t)1u); check_equal(probe.builds[0], (size_t)2u);
        check_equal(probe.builds[1], (size_t)1u); check_equal(probe.cell_count, (size_t)3u);
        check_equal(probe.cells[0].glyph_x, (uint32_t)'A'); check_equal(probe.cells[1].glyph_x, (uint32_t)'X');
        check_equal(probe.cells[2].glyph_x, (uint32_t)'B'); check_equal(probe.cells[2].grid_y, (uint16_t)1u);
        check_equal(probe.pass.steps[2].count, 3u);
    }
    it("skips a clean frame without uploads or presentation while retaining deadline progress") {
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        probe.event_count = 0u;
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        check_false(result.presented); check_equal(result.rows_rebuilt, (size_t)0u);
        check_equal(probe.event_count, (size_t)0u); check_equal(probe.presents, (size_t)1u);
        uint32_t delay;
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_OK);
        check_equal(probe.delays, (size_t)1u); check_equal(delay, UINT32_MAX);
    }
    it("forces a cached redraw without rebuilding or reuploading rows") {
        const unsigned expected[] = {FRAME_BEGIN, FRAME_SUBMIT, FRAME_PRESENT, FRAME_STATUS};
        check_equal(scene_feed(&source, "A"), CLEARTTY_OK);
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        probe.event_count = 0u;
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_present(&pipeline, true, 0u, &result), CLEARTTY_OK);
        check_true(result.presented); check_equal(result.rows_rebuilt, (size_t)0u);
        check_equal(probe.events, expected, sizeof(expected)); check_equal(probe.event_count, (size_t)4u);
        check_equal(probe.snapshots, (size_t)1u); check_equal(probe.uploads, (size_t)1u);
        check_equal(probe.pass.steps[2].count, 1u);
    }
    for (unsigned change = 0u; change < 3u; ++change) {
    it("uploads cursor-only metadata without rebuilding or uploading glyphs, change=%u", change) {
        const unsigned expected[] = {FRAME_SNAPSHOT, FRAME_BEGIN, FRAME_SUBMIT, FRAME_PRESENT, FRAME_STATUS};
        const char *commands[] = {"\x1b[1;3H", "\x1b[?25l", "\x1b[2 q"};
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        probe.event_count = 0u;
        check_equal(scene_feed(&source, commands[change]), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        check_true(result.presented); check_equal(result.rows_rebuilt, (size_t)0u);
        check_equal(probe.event_count, (size_t)5u); check_equal(probe.events, expected, sizeof(expected));
        check_equal(probe.uploads, (size_t)1u); check_equal(probe.cursor_col, source.terminal.screen.cursor_col);
        check_equal(probe.cursor_visible, source.terminal.screen.cursor_visible);
        check_equal(probe.cursor_style, source.terminal.screen.cursor_style);
    }
    }
    it("uses the explicit headless builder when no shaping hook is selected") {
        backend.build_row = NULL; backend.frame_status = NULL; backend.next_frame_delay = NULL;
        check_equal(scene_feed(&source, "H"), CLEARTTY_OK);
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        check_equal(probe.builds[0] + probe.builds[1], (size_t)0u);
        check_equal(probe.cells[0].glyph_x, (uint32_t)'H'); check_equal(probe.statuses, (size_t)0u);
        uint32_t delay = 77u;
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_OK);
        check_equal(delay, UINT32_MAX); check_equal(probe.delays, (size_t)0u);
    }
    it("requires one prepare and one consume before another frame or reconfiguration") {
        uint32_t delay = 77u;
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_present(&pipeline, false, 0u, &result), CLEARTTY_INVALID_STATE);
        check_equal(result.rows_rebuilt, (size_t)77u);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_OK);
        size_t calls = io.calls;
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_INVALID_STATE);
        check_equal(io.calls, calls);
        cleartty_render_change resize = {.kind = CLEARTTY_RENDER_CHANGE_SIZE, .cols = 4u, .rows = 2u};
        check_equal(cleartty_render_pipeline_apply(&pipeline, &scene, &resize), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_INVALID_STATE);
        check_equal(delay, 77u); check_equal(probe.delays, (size_t)0u);
        check_equal(cleartty_render_pipeline_present(&pipeline, false, 0u, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_true(pipeline.frame_prepared); check_false(pipeline.failed);
        check_equal(cleartty_render_pipeline_present(&pipeline, false, 0u, &result), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_present(&pipeline, false, 0u, &result), CLEARTTY_INVALID_STATE);
        cleartty_render_pipeline_leave(&pipeline);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_INVALID_STATE);
    }
    it("rejects an oversized successful row count before copying, upload or dirty-bit retirement") {
        probe.oversized = true;
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_CAPACITY_EXCEEDED);
        check_true(pipeline.failed); check_false(pipeline.frame_prepared);
        check_equal(pipeline.row_counts[0], (size_t)0u); check_true(cleartty_render_state_row_dirty(&pipeline.state, 0u));
        check_equal(probe.builds[1], (size_t)0u); check_equal(probe.uploads + probe.snapshots, (size_t)0u);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_pipeline_present(&pipeline, true, 0u, &result), CLEARTTY_INVALID_STATE);
        check_equal(probe.builds[0], (size_t)1u);
    }
    it("propagates a row-builder error without selecting another builder or retrying") {
        probe.build_error = CLEARTTY_IO_ERROR;
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_IO_ERROR);
        check_true(pipeline.failed); check_equal(probe.builds[0], (size_t)1u);
        check_equal(probe.builds[1], (size_t)0u); check_equal(probe.uploads + probe.snapshots, (size_t)0u);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_INVALID_STATE);
        cleartty_render_pipeline_leave(&pipeline); check_equal(probe.exits, (size_t)1u);
    }
    for (unsigned sync = 0u; sync < 2u; ++sync) {
    it("stops before row building when metrics or source sync fails, sync=%u", sync) {
        if (sync != 0u) source.sync_error = CLEARTTY_INVALID_DATA;
        else source.metrics_error = CLEARTTY_INVALID_DATA;
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_INVALID_DATA);
        check_true(pipeline.failed); check_true(scene.failed);
        check_equal(probe.builds[0] + probe.builds[1], (size_t)0u);
        check_equal(probe.uploads + probe.snapshots + probe.begins, (size_t)0u);
        check_equal(source.syncs, (size_t)sync);
    }
    }
    for (unsigned cells = 0u; cells < 2u; ++cells) {
    it("fences upload failure before frame and status callbacks and preserves outputs, cells=%u", cells) {
        if (cells != 0u) probe.upload_error = CLEARTTY_OUT_OF_MEMORY;
        else probe.snapshot_error = CLEARTTY_OUT_OF_MEMORY;
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_present(&pipeline, false, 0u, &result), CLEARTTY_OUT_OF_MEMORY);
        check_true(result.presented); check_equal(result.rows_rebuilt, (size_t)77u);
        check_true(pipeline.failed); check_equal(probe.snapshots, (size_t)1u);
        check_equal(probe.uploads, (size_t)cells); check_equal(probe.begins + probe.statuses, (size_t)0u);
        check_equal(cleartty_render_pipeline_present(&pipeline, true, 0u, &result), CLEARTTY_INVALID_STATE);
        check_equal(probe.snapshots, (size_t)1u);
    }
    }
    for (unsigned specific = 0u; specific < 2u; ++specific) {
    it("queries frame status after begin rejection and preserves backend error priority, specific=%u", specific) {
        probe.begin_ok = false;
        if (specific != 0u) probe.status_error = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_present(&pipeline, false, 0u, &result),
            specific != 0u ? CLEARTTY_DEPENDENCY_ERROR : CLEARTTY_INVALID_STATE);
        check_equal(probe.begins, (size_t)1u); check_equal(probe.statuses, (size_t)1u);
        check_equal(probe.submits + probe.presents, (size_t)0u);
        check_equal(result.rows_rebuilt, (size_t)77u); check_true(pipeline.failed);
    }
    }
    it("does not confirm a frame whose post-presentation status query failed") {
        probe.status_error = CLEARTTY_IO_ERROR;
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_present(&pipeline, false, 0u, &result), CLEARTTY_IO_ERROR);
        check_equal(probe.submits, (size_t)1u); check_equal(probe.presents, (size_t)1u);
        check_equal(probe.statuses, (size_t)1u); check_equal(result.rows_rebuilt, (size_t)77u);
        check_true(pipeline.failed);
    }
    it("merges idle and dynamic deadlines while a clean frame can remain skipped") {
        backend.idle_frame_interval_ms = 10u; probe.dynamic_delay = 30u;
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        uint32_t delay = 77u;
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_OK); check_equal(delay, 10u);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK); check_false(result.presented);
        probe.dynamic_delay = 3u;
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_OK); check_equal(delay, 3u);
        check_equal(probe.presents, (size_t)1u); check_equal(probe.delays, (size_t)2u);
    }
    it("carries the actual Kitty playback deadline and image snapshot through frame execution") {
        uint32_t delay;
        backend.idle_frame_interval_ms = 50u; probe.dynamic_delay = 30u;
        check_equal(cleartty_terminal_advance_time(&source.terminal, 100u, &delay), CLEARTTY_OK);
        check_equal(scene_feed(&source, "\x1b_Ga=T,i=1,C=1,q=2,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=f,i=1,q=2,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=a,i=1,r=1,z=10,s=3,v=3,q=2\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&source.terminal, 103u, &delay), CLEARTTY_OK);
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK);
        check_true(result.presented); check_equal(probe.image_count, (size_t)1u);
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_OK); check_equal(delay, 7u);
    }
    it("preserves a successful frame result when a later dynamic deadline fails") {
        uint32_t delay = 77u;
        check_equal(frame_start(&pipeline, &backend), CLEARTTY_OK);
        check_equal(frame_paint(&pipeline, &scene, &result), CLEARTTY_OK); check_true(result.presented);
        probe.dynamic_delay = 0u;
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_INVALID_STATE);
        check_equal(delay, 77u); check_true(result.presented); check_equal(probe.presents, (size_t)1u);
        check_true(pipeline.failed); check_equal(probe.delays, (size_t)1u);
        check_equal(cleartty_render_pipeline_prepare(&pipeline, &scene), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_pipeline_next_delay(&pipeline, &delay), CLEARTTY_INVALID_STATE);
        check_equal(probe.delays, (size_t)1u);
        cleartty_render_pipeline_leave(&pipeline); check_equal(probe.exits, (size_t)1u);
    }
}
