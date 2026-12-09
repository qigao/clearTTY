#include <cleartty/render_worker.h>
#include "render_source_fixture.h"
#include <tinytest.h>

enum worker_event {
    WORK_ENTER = 1, WORK_READY, WORK_TAKE, WORK_ACK, WORK_REDRAW, WORK_CONSUME,
    WORK_FRAME, WORK_PUBLISH, WORK_DELAY, WORK_WAIT, WORK_FAIL, WORK_LEAVE, WORK_FINISH,
    STOP_FENCE, STOP_WAKE, STOP_JOIN, STOP_RETIRE
};
enum { WORK_TRACE_CAPACITY = 96 };
typedef struct worker_fixture {
    cleartty_termio source;
    scene_probe io;
    cleartty_render_scene scene;
    cleartty_render_pipeline pipeline;
    cleartty_render_worker worker;
    cleartty_render_worker_backend port;
    cleartty_render_thread_backend renderer;
    cleartty_render_layout layout;
    cleartty_render_worker_change request;
    cleartty_render_stop_backend stop;
    unsigned events[WORK_TRACE_CAPACITY];
    size_t count, enters, exits, frames, ready_calls, ready_at_frame, waits, acks, finishes, fails;
    unsigned iterations;
    bool pending, claimed, force, nested, exit_saw_failure, finish_saw_entered, entered_with_layout, retired;
    cleartty_status enter_error, ready_error, publish_error, resize_error, ack_error, frame_error, wait_error;
    cleartty_status failure, announced, startup, cancelled, ack_status, nested_status;
    cleartty_status nested_tick_status, nested_end_status;
    cleartty_render_worker_phase stop_phase;
    cleartty_status fence_error, wake_error, join_error;
    uint32_t delay, waited, observed_clear;
    bool advance_clock;
    uint64_t ack_frame;
} worker_fixture;

static void worker_trace(worker_fixture *f, unsigned event) {
    check_less(f->count, (size_t)WORK_TRACE_CAPACITY); f->events[f->count++] = event;
}
static cleartty_status work_enter(void *self) {
    worker_fixture *f = self; worker_trace(f, WORK_ENTER); ++f->enters;
    f->entered_with_layout = f->scene.layout.count != 0u;
    if (f->nested) {
        cleartty_render_tick_result tick = {true, 123u};
        f->nested_status = cleartty_render_worker_run(&f->worker, &f->pipeline, &f->scene, NULL, 0u, f->port);
        f->nested_tick_status = cleartty_render_worker_tick(&f->worker, &tick);
        f->nested_end_status = cleartty_render_worker_end(&f->worker, CLEARTTY_IO_ERROR);
        check_true(tick.active); check_equal(tick.delay_ms, UINT32_C(123));
    }
    return f->enter_error;
}
static void work_leave(void *self) {
    worker_fixture *f = self; worker_trace(f, WORK_LEAVE); ++f->exits;
    f->exit_saw_failure = f->failure != CLEARTTY_OK;
}
static bool work_begin(void *self) { worker_trace(self, WORK_FRAME); return true; }
static void work_submit(void *self, const cleartty_pass *pass) { ((worker_fixture *)self)->observed_clear = pass->clear_rgba; }
static void work_present(void *self) { (void)self; }
static cleartty_status work_status(void *self) { return ((worker_fixture *)self)->frame_error; }
static cleartty_status work_resize(void *self, uint32_t cols, uint32_t rows) {
    (void)cols; (void)rows; return ((worker_fixture *)self)->resize_error;
}
static cleartty_status work_update(void *self, void *candidate, uint32_t cols, uint32_t rows) {
    (void)candidate; return work_resize(self,cols,rows);
}
static uint32_t work_delay(void *self) {
    worker_fixture *f = self; worker_trace(f, WORK_DELAY); return f->delay;
}
static bool work_running(void *self) {
    worker_fixture *f = self; return f->waits < f->iterations;
}
static bool work_take(void *self, cleartty_render_worker_change *out) {
    worker_fixture *f = self; worker_trace(f, WORK_TAKE);
    if (!f->pending) return false;
    f->pending = false; f->claimed = true; *out = f->request; return true;
}
static cleartty_status work_ack(void *self, cleartty_status status, uint64_t after_frame) {
    worker_fixture *f = self; worker_trace(f, WORK_ACK); ++f->acks;
    f->claimed = false; f->ack_status = status; f->ack_frame = after_frame;
    return f->ack_error;
}
static void work_redraw(void *self) {
    worker_fixture *f = self; worker_trace(f, WORK_REDRAW); f->force = true;
}
static bool work_consume(void *self) {
    worker_fixture *f = self; worker_trace(f, WORK_CONSUME);
    bool force = f->force; f->force = false; return force;
}
static cleartty_status work_published(void *self, const cleartty_render_frame_result *frame) {
    worker_fixture *f = self; worker_trace(f, WORK_PUBLISH);
    check_true(frame->presented); ++f->frames; return f->publish_error;
}
static cleartty_status work_ready(void *self, cleartty_status status) {
    worker_fixture *f = self; worker_trace(f, WORK_READY);
    ++f->ready_calls; f->ready_at_frame = f->frames; f->announced = status; return f->ready_error;
}
static cleartty_status work_wait(void *self, uint32_t timeout_ms) {
    worker_fixture *f = self; worker_trace(f, WORK_WAIT);
    ++f->waits; f->waited = timeout_ms;
    if (f->advance_clock && timeout_ms != UINT32_MAX) {
        uint32_t delay;
        cleartty_status status = cleartty_terminal_advance_time(&f->source.terminal,f->source.terminal.screen.clock_ms+timeout_ms,&delay);
        return status == CLEARTTY_OK ? CLEARTTY_TIMEOUT : status;
    }
    return f->wait_error;
}
static void work_fail(void *self, cleartty_status status) {
    worker_fixture *f = self; worker_trace(f, WORK_FAIL); ++f->fails;
    if (f->failure == CLEARTTY_OK) f->failure = status;
}
static void work_finish(void *self, cleartty_status startup, cleartty_status cancelled) {
    worker_fixture *f = self; worker_trace(f, WORK_FINISH); ++f->finishes;
    f->startup = startup; f->cancelled = cancelled; f->finish_saw_entered = f->pipeline.entered;
    f->pending = false; f->claimed = false;
}
CMETA_IMPLEMENTS(cleartty_render_worker_backend, work_port, 0u,
    .running = work_running, .take = work_take, .ack = work_ack, .redraw = work_redraw,
    .take_redraw = work_consume, .presented = work_published, .ready = work_ready,
    .wait = work_wait, .fail = work_fail, .finish = work_finish);
static cleartty_status stop_fence(void *self, cleartty_render_worker_phase *previous) {
    worker_fixture *f = self; worker_trace(f, STOP_FENCE);
    if (f->fence_error != CLEARTTY_OK) return f->fence_error;
    *previous = f->stop_phase;
    if (f->stop_phase == CLEARTTY_RENDER_WORKER_RUNNING) f->stop_phase = CLEARTTY_RENDER_WORKER_STOPPING;
    return CLEARTTY_OK;
}
static cleartty_status stop_wake(void *self) {
    worker_fixture *f = self; worker_trace(f, STOP_WAKE); return f->wake_error;
}
static cleartty_status stop_join(void *self) {
    worker_fixture *f = self; worker_trace(f, STOP_JOIN);
    if (f->join_error == CLEARTTY_OK) f->stop_phase = CLEARTTY_RENDER_WORKER_STOPPED;
    return f->join_error;
}
static void stop_retire(void *self) {
    worker_fixture *f = self; worker_trace(f, STOP_RETIRE); f->retired = true;
}
CMETA_IMPLEMENTS(cleartty_render_stop_backend, stop_port, 0u,
    .fence = stop_fence, .wake = stop_wake, .join = stop_join, .retire = stop_retire);
static cleartty_status worker_run(worker_fixture *f, bool layout) {
    return cleartty_render_worker_run(&f->worker, &f->pipeline, &f->scene,
        layout ? &f->layout : NULL, UINT32_C(0x123456ff), f->port);
}
static void worker_finished(worker_fixture *f, cleartty_status failure) {
    check_true(f->worker.started); check_equal(f->failure, failure);
    check_equal(f->finishes, (size_t)1u); check_false(f->finish_saw_entered);
    check_false(f->pipeline.entered); check_false(f->claimed);
    check_equal(f->events[f->count - 1u], (unsigned)WORK_FINISH);
}

suite("portable render worker lifecycle") {
    static worker_fixture f;
    before_each() {
        f = (worker_fixture){.iterations = 1u, .delay = UINT32_MAX, .force = true,
            .stop_phase = CLEARTTY_RENDER_WORKER_RUNNING};
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &f.source.terminal, 2u, 3u), CLEARTTY_OK);
        check_equal(scene_feed(&f.source, "X"), CLEARTTY_OK);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &f.scene,
            cleartty_render_source_backend_bind(&f.io, &scene_io_vtable), &f.source), CLEARTTY_OK);
        f.renderer = (cleartty_render_thread_backend){
            .frame = {&f, work_begin, work_submit, work_present}, .thread_enter = work_enter,
            .thread_exit = work_leave, .frame_status = work_status, .resize = work_resize,
            .next_frame_delay = work_delay};
        check_equal(cleartty_render_pipeline_init(cleartty_heap_allocator(), &f.pipeline, &f.renderer, 2u, 3u), CLEARTTY_OK);
        f.port = work_port_as_cleartty_render_worker_backend(&f);
        f.stop = stop_port_as_cleartty_render_stop_backend(&f);
        f.layout = (cleartty_render_layout){.cols = 3u, .rows = 2u, .count = 1u};
        f.layout.panes[0] = (cleartty_render_pane){&f.source, 0u, 0u, 3u, 2u};
        f.request = (cleartty_render_worker_change){
            .change = {.kind = CLEARTTY_RENDER_CHANGE_SIZE, .cols = 3u, .rows = 2u}, .after_frame = UINT64_C(41)};
    }
    after_each() {
        cleartty_render_pipeline_leave(&f.pipeline); cleartty_render_pipeline_destroy(&f.pipeline);
        cleartty_render_scene_destroy(&f.scene); cleartty_terminal_destroy(&f.source.terminal);
    }
    it("publishes a changed theme clear color in the first frame after the resource ACK") {
        cleartty_termio *sources[] = {&f.source};
        worker_fixture candidate = {0};
        f.renderer.update = work_update;
        f.pipeline.backend.update = work_update;
        f.request.change = (cleartty_render_change){.kind = CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES,.cols = 3u,.rows = 2u,
            .layout = f.layout,.backend = f.renderer,
            .theme = {.colors = cleartty_terminal_colors_defaults(),.sources = sources,.count = 1u}};
        f.request.change.backend.frame.context = &candidate;
        f.request.change.theme.colors.background = UINT32_C(0x789abcff);
        f.pending = true;
        check_equal(worker_run(&f,true),CLEARTTY_OK);
        check_equal(f.acks,(size_t)1u); check_equal(f.ack_status,CLEARTTY_OK);
        check_equal(f.observed_clear,UINT32_C(0x789abcff));
        check_equal(f.source.terminal.screen.colors.background,f.observed_clear);
        check_equal(f.source.rebases,(size_t)1u); check_equal(f.frames,(size_t)1u);
        worker_finished(&f,CLEARTTY_OK);
    }
    it("admits all ten worker methods before callbacks or resource mutation") {
        for (unsigned missing = 0u; missing < 12u; ++missing) {
            cleartty_render_worker_backend_vtable table = work_port_vtable;
            f.port = cleartty_render_worker_backend_bind(&f, &table);
            switch (missing) {
            case 0u: f.port.self = NULL; break;
            case 1u: f.port.vtable = NULL; break;
            case 2u: table.running = NULL; break;
            case 3u: table.take = NULL; break;
            case 4u: table.ack = NULL; break;
            case 5u: table.redraw = NULL; break;
            case 6u: table.take_redraw = NULL; break;
            case 7u: table.presented = NULL; break;
            case 8u: table.ready = NULL; break;
            case 9u: table.wait = NULL; break;
            case 10u: table.fail = NULL; break;
            default: table.finish = NULL; break;
            }
            check_equal(worker_run(&f, false), CLEARTTY_INVALID_ARGUMENT);
            check_false(f.worker.started); check_false(f.pipeline.started); check_equal(f.count, (size_t)0u);
        }
    }
    it("rejects missing or invalid owners and startup layout before effects") {
        check_equal(cleartty_render_worker_run(NULL, &f.pipeline, &f.scene, NULL, 0u, f.port), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_worker_run(&f.worker, NULL, &f.scene, NULL, 0u, f.port), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_worker_run(&f.worker, &f.pipeline, NULL, NULL, 0u, f.port), CLEARTTY_INVALID_ARGUMENT);
        f.scene.failed = true; check_equal(worker_run(&f, false), CLEARTTY_INVALID_STATE); f.scene.failed = false;
        f.pipeline.failed = true; check_equal(worker_run(&f, false), CLEARTTY_INVALID_STATE); f.pipeline.failed = false;
        f.layout.count = 0u; check_equal(worker_run(&f, true), CLEARTTY_INVALID_ARGUMENT);
        f.layout.count = 1u; f.layout.cols = 4u; check_equal(worker_run(&f, true), CLEARTTY_INVALID_ARGUMENT);
        check_false(f.worker.started); check_false(f.pipeline.started); check_equal(f.count, (size_t)0u);
    }
    it("announces single-source entry before frames and finishes after leave") {
        const unsigned expected[] = {WORK_ENTER, WORK_READY, WORK_TAKE, WORK_CONSUME, WORK_FRAME,
            WORK_PUBLISH, WORK_DELAY, WORK_WAIT, WORK_LEAVE, WORK_FINISH};
        check_equal(worker_run(&f, false), CLEARTTY_OK); worker_finished(&f, CLEARTTY_OK);
        check_equal(f.count, sizeof(expected) / sizeof(expected[0])); check_equal(f.events, expected, sizeof(expected));
        check_true(f.worker.ready); check_equal(f.ready_at_frame, (size_t)0u); check_equal(f.ready_calls, (size_t)1u);
        check_equal(f.startup, CLEARTTY_OK); check_equal(f.cancelled, CLEARTTY_INVALID_STATE); check_equal(f.exits, (size_t)1u);
    }
    it("applies a cold layout before entry and announces only its published first frame") {
        check_equal(worker_run(&f, true), CLEARTTY_OK); worker_finished(&f, CLEARTTY_OK);
        check_true(f.entered_with_layout); check_true(f.worker.ready);
        check_equal(f.ready_at_frame, (size_t)1u); check_equal(f.ready_calls, (size_t)1u);
        check_equal(f.events[3], (unsigned)WORK_FRAME); check_equal(f.events[4], (unsigned)WORK_PUBLISH);
        check_equal(f.events[5], (unsigned)WORK_READY); check_equal(f.events[6], (unsigned)WORK_DELAY);
    }
    it("publishes an unfulfilled cold startup without fabricating failure on orderly stop") {
        f.iterations = 0u; f.pending = true;
        check_equal(worker_run(&f, true), CLEARTTY_OK); worker_finished(&f, CLEARTTY_OK);
        check_false(f.worker.ready); check_equal(f.ready_calls, (size_t)0u); check_false(f.pending);
        check_equal(f.startup, CLEARTTY_INVALID_STATE); check_equal(f.cancelled, CLEARTTY_INVALID_STATE);
    }
    it("preserves entry error over failed ready notification without retry or leave") {
        f.enter_error = CLEARTTY_IO_ERROR; f.ready_error = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(worker_run(&f, false), CLEARTTY_IO_ERROR); worker_finished(&f, CLEARTTY_IO_ERROR);
        check_equal(f.ready_calls, (size_t)1u); check_equal(f.announced, CLEARTTY_IO_ERROR);
        check_equal(f.startup, CLEARTTY_IO_ERROR); check_equal(f.exits, (size_t)0u); check_equal(f.frames, (size_t)0u);
    }
    it("stops and leaves after successful entry but failed ready publication") {
        f.ready_error = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(worker_run(&f, false), CLEARTTY_DEPENDENCY_ERROR); worker_finished(&f, CLEARTTY_DEPENDENCY_ERROR);
        check_equal(f.ready_calls, (size_t)1u); check_equal(f.frames, (size_t)0u);
        check_true(f.exit_saw_failure); check_equal(f.exits, (size_t)1u); check_false(f.worker.ready);
    }
    it("does not announce cold ready after failed frame notification") {
        f.publish_error = CLEARTTY_IO_ERROR;
        check_equal(worker_run(&f, true), CLEARTTY_IO_ERROR); worker_finished(&f, CLEARTTY_IO_ERROR);
        check_equal(f.frames, (size_t)1u); check_equal(f.ready_calls, (size_t)0u);
        check_true(f.exit_saw_failure); check_equal(f.startup, CLEARTTY_IO_ERROR); check_equal(f.waits, (size_t)0u);
    }
    it("keeps successful warm startup despite a later frame error") {
        f.frame_error = CLEARTTY_IO_ERROR;
        check_equal(worker_run(&f, false), CLEARTTY_IO_ERROR); worker_finished(&f, CLEARTTY_IO_ERROR);
        check_true(f.worker.ready); check_equal(f.startup, CLEARTTY_OK); check_equal(f.frames, (size_t)0u);
        check_equal(f.cancelled, CLEARTTY_IO_ERROR); check_true(f.exit_saw_failure);
    }
    it("fails cold source setup before backend entry") {
        f.source.dimensions_error = CLEARTTY_IO_ERROR;
        check_equal(worker_run(&f, true), CLEARTTY_IO_ERROR); worker_finished(&f, CLEARTTY_IO_ERROR);
        check_equal(f.enters, (size_t)0u); check_equal(f.exits, (size_t)0u);
        check_equal(f.announced, CLEARTTY_IO_ERROR); check_equal(f.ready_calls, (size_t)1u);
    }
    it("stops on source sync failure without frame publication") {
        f.source.sync_error = CLEARTTY_IO_ERROR;
        check_equal(worker_run(&f, false), CLEARTTY_IO_ERROR); worker_finished(&f, CLEARTTY_IO_ERROR);
        check_equal(f.frames, (size_t)0u); check_equal(f.exits, (size_t)1u); check_true(f.exit_saw_failure);
    }
    it("waits the synchronization deadline and publishes held text without new pipe output") {
        f.iterations = 2u; f.advance_clock = true;
        check_equal(scene_feed(&f.source,"\x1b[?2026h\x1b[HW"),CLEARTTY_OK);
        check_equal(worker_run(&f,true),CLEARTTY_OK); worker_finished(&f,CLEARTTY_OK);
        check_equal(f.frames,(size_t)2u); check_equal(f.source.end_syncs,(size_t)0u);
        check_equal(f.source.terminal.screen.clock_ms,UINT64_C(1000));
        check_false(cleartty_screen_synchronized_output(&f.source.terminal.screen));
        check_equal(f.pipeline.state.cells[0].codepoint,(uint32_t)'W'); check_equal(f.waited,UINT32_MAX);
    }
    it("forces a clean second frame only after a finite damage timeout") {
        f.delay = 7u; f.wait_error = CLEARTTY_TIMEOUT; f.iterations = 2u;
        check_equal(worker_run(&f, false), CLEARTTY_OK); worker_finished(&f, CLEARTTY_OK);
        check_equal(f.frames, (size_t)2u); check_equal(f.waits, (size_t)2u); check_equal(f.waited, UINT32_C(7));
        check_equal(f.ready_calls, (size_t)1u);
    }
    it("rejects timeout from an infinite wait instead of retrying or redrawing") {
        f.wait_error = CLEARTTY_TIMEOUT;
        check_equal(worker_run(&f, false), CLEARTTY_INVALID_STATE); worker_finished(&f, CLEARTTY_INVALID_STATE);
        check_equal(f.waited, UINT32_MAX); check_equal(f.frames, (size_t)1u); check_false(f.force);
    }
    it("propagates damage wait failure after successful startup and frame") {
        f.wait_error = CLEARTTY_IO_ERROR;
        check_equal(worker_run(&f, false), CLEARTTY_IO_ERROR); worker_finished(&f, CLEARTTY_IO_ERROR);
        check_true(f.worker.ready); check_equal(f.frames, (size_t)1u); check_equal(f.startup, CLEARTTY_OK);
    }
    it("rejects reentry and restart without disturbing the admitted drive") {
        f.nested = true; check_equal(worker_run(&f, false), CLEARTTY_OK);
        check_equal(f.nested_status, CLEARTTY_INVALID_STATE);
        check_equal(f.nested_tick_status, CLEARTTY_INVALID_STATE);
        check_equal(f.nested_end_status, CLEARTTY_INVALID_STATE);
        size_t calls = f.count; check_equal(worker_run(&f, false), CLEARTTY_INVALID_STATE);
        check_equal(f.count, calls); check_equal(f.enters, (size_t)1u); check_equal(f.exits, (size_t)1u);
    }
    it("ACKs a claimed change with its pre-apply frame sequence before presenting") {
        f.pending = true; check_equal(worker_run(&f, false), CLEARTTY_OK); worker_finished(&f, CLEARTTY_OK);
        check_equal(f.acks, (size_t)1u); check_equal(f.ack_status, CLEARTTY_OK); check_equal(f.ack_frame, UINT64_C(41));
        check_equal(f.events[3], (unsigned)WORK_REDRAW); check_equal(f.events[4], (unsigned)WORK_ACK);
        check_equal(f.events[5], (unsigned)WORK_CONSUME); check_equal(f.events[6], (unsigned)WORK_FRAME);
    }
    it("preserves apply failure over ACK failure and releases the claim before leave") {
        f.pending = true; f.resize_error = CLEARTTY_IO_ERROR; f.ack_error = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(worker_run(&f, false), CLEARTTY_IO_ERROR); worker_finished(&f, CLEARTTY_IO_ERROR);
        check_equal(f.ack_status, CLEARTTY_IO_ERROR); check_equal(f.acks, (size_t)1u);
        check_equal(f.frames, (size_t)0u); check_equal(f.exits, (size_t)1u); check_true(f.exit_saw_failure);
    }
    it("stops after a committed change if ACK notification fails") {
        f.pending = true; f.ack_error = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(worker_run(&f, false), CLEARTTY_DEPENDENCY_ERROR); worker_finished(&f, CLEARTTY_DEPENDENCY_ERROR);
        check_equal(f.ack_status, CLEARTTY_OK); check_equal(f.acks, (size_t)1u); check_equal(f.frames, (size_t)0u);
    }
    it("publishes cold ready before a later invalid deadline fails") {
        f.delay = 0u; check_equal(worker_run(&f, true), CLEARTTY_INVALID_STATE); worker_finished(&f, CLEARTTY_INVALID_STATE);
        check_true(f.worker.ready); check_equal(f.startup, CLEARTTY_OK); check_equal(f.ready_at_frame, (size_t)1u);
        check_equal(f.waits, (size_t)0u);
    }
    it("drives one host-owned iteration without a wait callback or duplicate clean frame") {
        cleartty_render_worker_backend_vtable table = work_port_vtable;
        table.wait = NULL;
        f.port = cleartty_render_worker_backend_bind(&f, &table);
        f.delay = 7u;
        check_equal(worker_run(&f, true), CLEARTTY_INVALID_ARGUMENT);
        check_false(f.worker.started); check_equal(f.count, (size_t)0u);
        check_equal(cleartty_render_worker_start(&f.worker, &f.pipeline, &f.scene, &f.layout,
            UINT32_C(0x123456ff), f.port), CLEARTTY_OK);
        check_true(f.worker.active); check_false(f.worker.ready);
        cleartty_render_tick_result tick = {0};
        check_equal(cleartty_render_worker_tick(&f.worker, &tick), CLEARTTY_OK);
        check_true(tick.active); check_equal(tick.delay_ms, UINT32_C(7));
        check_equal(f.ready_at_frame, (size_t)1u); check_equal(f.frames, (size_t)1u);
        check_equal(cleartty_render_worker_tick(&f.worker, &tick), CLEARTTY_OK);
        check_true(tick.active); check_equal(f.frames, (size_t)1u);
        cleartty_render_worker_backend_redraw(&f.port);
        check_equal(cleartty_render_worker_tick(&f.worker, &tick), CLEARTTY_OK);
        check_equal(f.frames, (size_t)2u);
        check_equal(scene_feed(&f.source, "Y"), CLEARTTY_OK);
        check_equal(cleartty_render_worker_tick(&f.worker, &tick), CLEARTTY_OK);
        check_equal(f.frames, (size_t)3u);
        check_equal(f.pipeline.state.cells[1].codepoint, (uint32_t)'Y');
        f.iterations = 0u;
        check_equal(cleartty_render_worker_tick(&f.worker, &tick), CLEARTTY_OK);
        check_false(tick.active); check_equal(tick.delay_ms, UINT32_MAX);
        check_equal(f.waits, (size_t)0u); check_equal(f.ready_calls, (size_t)1u);
        check_equal(f.exits, (size_t)1u); worker_finished(&f, CLEARTTY_OK);
        check_false(f.worker.active); check_null(f.worker.pipeline); check_null(f.worker.scene);
        size_t calls = f.count;
        check_equal(cleartty_render_worker_tick(&f.worker, &tick), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_worker_end(&f.worker, CLEARTTY_OK), CLEARTTY_INVALID_STATE);
        check_equal(f.count, calls);
    }
    it("finishes a host tick on apply failure before publishing a result or retrying") {
        cleartty_render_worker_backend_vtable table = work_port_vtable;
        table.wait = NULL;
        f.port = cleartty_render_worker_backend_bind(&f, &table);
        check_equal(cleartty_render_worker_start(&f.worker, &f.pipeline, &f.scene, NULL, 0u, f.port), CLEARTTY_OK);
        f.pending = true; f.resize_error = CLEARTTY_IO_ERROR; f.ack_error = CLEARTTY_DEPENDENCY_ERROR;
        cleartty_render_tick_result tick = {true, 123u};
        check_equal(cleartty_render_worker_tick(&f.worker, &tick), CLEARTTY_IO_ERROR);
        check_true(tick.active); check_equal(tick.delay_ms, UINT32_C(123));
        check_equal(f.ack_status, CLEARTTY_IO_ERROR); check_equal(f.acks, (size_t)1u);
        check_equal(f.frames, (size_t)0u); check_equal(f.waits, (size_t)0u);
        check_true(f.exit_saw_failure); worker_finished(&f, CLEARTTY_IO_ERROR);
    }
    it("reports a host dispatch failure once and retires a cold layout without fabricating ready") {
        cleartty_render_worker_backend_vtable table = work_port_vtable;
        table.wait = NULL;
        f.port = cleartty_render_worker_backend_bind(&f, &table);
        check_equal(cleartty_render_worker_start(&f.worker, &f.pipeline, &f.scene, &f.layout, 0u, f.port), CLEARTTY_OK);
        check_equal(cleartty_render_worker_end(&f.worker, CLEARTTY_DEPENDENCY_ERROR), CLEARTTY_DEPENDENCY_ERROR);
        check_false(f.worker.ready); check_equal(f.ready_calls, (size_t)0u);
        check_equal(f.startup, CLEARTTY_DEPENDENCY_ERROR); check_equal(f.cancelled, CLEARTTY_DEPENDENCY_ERROR);
        check_equal(f.waits, (size_t)0u); check_equal(f.exits, (size_t)1u);
        worker_finished(&f, CLEARTTY_DEPENDENCY_ERROR);
    }
    it("rejects incomplete event-loop ports and invalid ticks before effects") {
        cleartty_render_worker_backend_vtable table = work_port_vtable;
        table.wait = NULL; table.take_redraw = NULL;
        f.port = cleartty_render_worker_backend_bind(&f, &table);
        check_equal(cleartty_render_worker_start(&f.worker, &f.pipeline, &f.scene, NULL, 0u, f.port), CLEARTTY_INVALID_ARGUMENT);
        cleartty_render_tick_result tick = {true, 123u};
        check_equal(cleartty_render_worker_tick(&f.worker, &tick), CLEARTTY_INVALID_STATE);
        check_true(tick.active); check_equal(tick.delay_ms, UINT32_C(123));
        check_equal(cleartty_render_worker_end(&f.worker, CLEARTTY_OK), CLEARTTY_INVALID_STATE);
        check_false(f.worker.started); check_false(f.pipeline.started); check_equal(f.count, (size_t)0u);
    }
    it("requires every stop method before atomic fencing") {
        for (unsigned missing = 0u; missing < 6u; ++missing) {
            cleartty_render_stop_backend_vtable table = stop_port_vtable;
            f.stop = cleartty_render_stop_backend_bind(&f, &table);
            switch (missing) {
            case 0u: f.stop.self = NULL; break;
            case 1u: f.stop.vtable = NULL; break;
            case 2u: table.fence = NULL; break;
            case 3u: table.wake = NULL; break;
            case 4u: table.join = NULL; break;
            default: table.retire = NULL; break;
            }
            check_equal(cleartty_render_worker_stop(f.stop), CLEARTTY_INVALID_ARGUMENT);
            check_equal(f.count, (size_t)0u); check_false(f.retired);
        }
    }
    it("fences then wakes joins and retires a running worker") {
        const unsigned expected[] = {STOP_FENCE, STOP_WAKE, STOP_JOIN, STOP_RETIRE};
        check_equal(cleartty_render_worker_stop(f.stop), CLEARTTY_OK);
        check_equal(f.count, (size_t)4u); check_equal(f.events, expected, sizeof(expected)); check_true(f.retired);
    }
    it("joins and retires an exited or already retired worker without waking") {
        const unsigned expected[] = {STOP_FENCE, STOP_JOIN, STOP_RETIRE, STOP_FENCE, STOP_JOIN, STOP_RETIRE};
        f.stop_phase = CLEARTTY_RENDER_WORKER_STOPPED;
        check_equal(cleartty_render_worker_stop(f.stop), CLEARTTY_OK); check_equal(cleartty_render_worker_stop(f.stop), CLEARTTY_OK);
        check_equal(f.count, (size_t)6u); check_equal(f.events, expected, sizeof(expected));
    }
    for (unsigned stage = 0u; stage < 3u; ++stage) {
    it("retains handle ownership on fence wake or join failure, stage=%u", stage) {
        if (stage == 0u) f.fence_error = CLEARTTY_IO_ERROR;
        else if (stage == 1u) f.wake_error = CLEARTTY_IO_ERROR;
        else f.join_error = CLEARTTY_IO_ERROR;
        check_equal(cleartty_render_worker_stop(f.stop), CLEARTTY_IO_ERROR);
        check_equal(f.count, (size_t)stage + 1u); check_false(f.retired);
    }
    }
    for (unsigned phase = 0u; phase < 3u; ++phase) {
    it("rejects new stopping or unknown phase before wake or handle retirement, phase=%u", phase) {
        f.stop_phase = phase == 0u ? CLEARTTY_RENDER_WORKER_NEW : phase == 1u ?
            CLEARTTY_RENDER_WORKER_STOPPING : (cleartty_render_worker_phase)99;
        check_equal(cleartty_render_worker_stop(f.stop), phase == 2u ? CLEARTTY_INVALID_DATA : CLEARTTY_INVALID_STATE);
        check_equal(f.count, (size_t)1u); check_false(f.retired);
    }
    }
}
