#include <cleartty/window.h>
#include <cleartty/process.h>
#include <tinytest.h>

enum window_event { WINDOW_REPORT = 1, WINDOW_POST, WINDOW_UI, WINDOW_JOIN, WINDOW_SESSIONS, WINDOW_GRAPHICS, WINDOW_SURFACE };
enum { WINDOW_STAGE_COUNT = 5, WINDOW_TRACE_CAPACITY = 16 };
typedef struct window_fixture {
    gty_window_state state;
    gty_process_state process;
    gty_window_backend backend;
    unsigned events[WINDOW_TRACE_CAPACITY];
    size_t event_count, reports, posts, calls[WINDOW_STAGE_COUNT];
    bool live[WINDOW_STAGE_COUNT], nested, fail_in_ui;
    unsigned fail_stage;
    gty_status post_error, stage_error, nested_status, during_close_status;
} window_fixture;

static void window_trace(window_fixture *f, unsigned event) {
    check_less(f->event_count, (size_t)WINDOW_TRACE_CAPACITY);
    f->events[f->event_count++] = event;
}
static void window_report(void *self, gty_status status) {
    window_fixture *f = self; ++f->reports;
    check_equal(f->state.failure, status); check_equal(gty_window_exit_status(&f->state), 1);
    check_false(gty_window_accept_work(&f->state));
    gty_process_record_error(&f->process, status); window_trace(f, WINDOW_REPORT);
}
static gty_status window_post(void *self) {
    window_fixture *f = self; ++f->posts;
    check_not_equal(f->process.failure, GTY_OK); check_not_equal(f->state.failure, GTY_OK);
    check_equal(f->state.close_phase, GTY_WINDOW_CLOSE_READY);
    window_trace(f, WINDOW_POST); return f->post_error;
}
static gty_status window_stage(window_fixture *f, unsigned index) {
    check_equal(f->state.close_phase, GTY_WINDOW_CLOSE_ACTIVE); check_true(f->state.stopping);
    check_false(gty_window_accept_work(&f->state));
    for (size_t before = 0u; before < index; ++before) check_false(f->live[before]);
    for (size_t after = index; after < WINDOW_STAGE_COUNT; ++after) check_true(f->live[after]);
    ++f->calls[index]; window_trace(f, (unsigned)WINDOW_UI + index);
    if (index == 0u && f->nested) f->nested_status = gty_window_close(&f->state, f->backend);
    if (index == 0u && f->fail_in_ui) f->during_close_status = gty_window_fail(&f->state, f->backend, GTY_IO_ERROR);
    if (f->fail_stage == index + 1u) return f->stage_error;
    f->live[index] = false; return GTY_OK;
}
static gty_status window_ui(void *self) { return window_stage(self, 0u); }
static gty_status window_join(void *self) { return window_stage(self, 1u); }
static gty_status window_sessions(void *self) { return window_stage(self, 2u); }
static gty_status window_graphics(void *self) { return window_stage(self, 3u); }
static gty_status window_surface(void *self) { return window_stage(self, 4u); }
CMETA_IMPLEMENTS(gty_window_backend, window_native, 0u,
    .report_error = window_report, .request_close = window_post, .quiesce_ui = window_ui,
    .join_render = window_join, .release_sessions = window_sessions,
    .release_graphics = window_graphics, .destroy_surface = window_surface);

suite("window failure and ordered close") {
    static window_fixture f;
    before_each() {
        f = (window_fixture){.stage_error = GTY_DEPENDENCY_ERROR};
        for (size_t i = 0u; i < WINDOW_STAGE_COUNT; ++i) f.live[i] = true;
        f.backend = gty_window_backend_bind(&f, &window_native_vtable);
    }
    it("requires every native method before state mutation or callbacks") {
        for (unsigned missing = 0u; missing < 9u; ++missing) {
            gty_window_backend_vtable table = window_native_vtable;
            gty_window_backend bad = gty_window_backend_bind(&f, &table);
            switch (missing) {
            case 0u: bad.self = NULL; break;
            case 1u: bad.vtable = NULL; break;
            case 2u: table.report_error = NULL; break;
            case 3u: table.request_close = NULL; break;
            case 4u: table.quiesce_ui = NULL; break;
            case 5u: table.join_render = NULL; break;
            case 6u: table.release_sessions = NULL; break;
            case 7u: table.release_graphics = NULL; break;
            default: table.destroy_surface = NULL; break;
            }
            check_equal(gty_window_fail(&f.state, bad, GTY_IO_ERROR), GTY_INVALID_ARGUMENT);
            check_equal(gty_window_close(&f.state, bad), GTY_INVALID_ARGUMENT);
            check_equal(f.state.failure, GTY_OK); check_false(f.state.stopping);
            check_equal(f.state.close_phase, GTY_WINDOW_CLOSE_READY);
        }
        check_equal(gty_window_fail(NULL, f.backend, GTY_IO_ERROR), GTY_INVALID_ARGUMENT);
        check_equal(gty_window_close(NULL, f.backend), GTY_INVALID_ARGUMENT);
        check_equal(f.event_count, (size_t)0u);
    }
    it("keeps construction borrows independent of fencing and never clears failure through exit notes") {
        check_true(gty_window_accept_work(&f.state));
        f.state.opening = true; gty_window_note_exit(&f.state, 37);
        check_equal(gty_window_exit_status(&f.state), 37); check_true(gty_window_accept_work(&f.state));
        gty_window_fence(&f.state); check_true(f.state.opening); check_false(gty_window_accept_work(&f.state));
        check_equal(gty_window_fail(&f.state, f.backend, GTY_IO_ERROR), GTY_IO_ERROR);
        gty_window_note_exit(&f.state, 49);
        check_equal(f.state.failure, GTY_IO_ERROR); check_equal(gty_window_exit_status(&f.state), 1);
        check_equal(f.process.failure, GTY_IO_ERROR);
    }
    it("latches and reports first failure before one native close request") {
        const unsigned expected[] = {WINDOW_REPORT, WINDOW_POST};
        check_equal(gty_window_fail(&f.state, f.backend, GTY_IO_ERROR), GTY_IO_ERROR);
        check_equal(f.event_count, (size_t)2u); check_equal(f.events, expected, sizeof(expected));
        check_equal(gty_window_fail(&f.state, f.backend, GTY_TIMEOUT), GTY_IO_ERROR);
        check_equal(gty_window_fail(&f.state, f.backend, GTY_OK), GTY_OK);
        check_equal(f.reports, (size_t)1u); check_equal(f.posts, (size_t)1u);
        check_equal(f.state.failure, GTY_IO_ERROR); check_equal(f.process.failure, GTY_IO_ERROR);
        check_false(gty_window_accept_work(&f.state));
    }
    it("propagates a failed close post without replacing or reposting the first failure") {
        f.post_error = GTY_DEPENDENCY_ERROR;
        check_equal(gty_window_fail(&f.state, f.backend, GTY_IO_ERROR), GTY_DEPENDENCY_ERROR);
        check_equal(f.state.failure, GTY_IO_ERROR); check_equal(f.process.failure, GTY_IO_ERROR);
        check_equal(gty_window_fail(&f.state, f.backend, GTY_TIMEOUT), GTY_IO_ERROR);
        check_equal(f.posts, (size_t)1u); check_equal(f.reports, (size_t)1u);
    }
    it("preserves an earlier error from another window at the process boundary") {
        gty_process_record_error(&f.process, GTY_OUT_OF_MEMORY);
        check_equal(gty_window_fail(&f.state, f.backend, GTY_IO_ERROR), GTY_IO_ERROR);
        check_equal(f.state.failure, GTY_IO_ERROR); check_equal(f.process.failure, GTY_OUT_OF_MEMORY);
        check_equal(gty_window_exit_status(&f.state), 1);
    }
    it("fences before ordered cleanup and does not repeat completed owner release") {
        const unsigned expected[] = {WINDOW_UI, WINDOW_JOIN, WINDOW_SESSIONS, WINDOW_GRAPHICS, WINDOW_SURFACE};
        f.state.opening = true; gty_window_note_exit(&f.state, 37);
        check_equal(gty_window_close(&f.state, f.backend), GTY_INVALID_STATE);
        check_equal(f.event_count, (size_t)0u); check_false(f.state.stopping);
        f.state.opening = false;
        check_equal(gty_window_close(&f.state, f.backend), GTY_OK);
        check_equal(f.state.close_phase, GTY_WINDOW_CLOSE_DONE); check_false(f.state.opening);
        check_equal(f.events, expected, sizeof(expected)); check_equal(f.event_count, (size_t)5u);
        for (size_t i = 0u; i < WINDOW_STAGE_COUNT; ++i) { check_false(f.live[i]); check_equal(f.calls[i], (size_t)1u); }
        check_equal(gty_window_close(&f.state, f.backend), GTY_OK);
        check_equal(f.event_count, (size_t)5u); check_equal(gty_window_exit_status(&f.state), 37);
        check_equal(f.reports + f.posts, (size_t)0u);
    }
    it("rejects nested cleanup driving while the outer call retains all owners") {
        f.nested = true;
        check_equal(gty_window_close(&f.state, f.backend), GTY_OK);
        check_equal(f.nested_status, GTY_INVALID_STATE); check_equal(f.event_count, (size_t)5u);
        for (size_t i = 0u; i < WINDOW_STAGE_COUNT; ++i) check_equal(f.calls[i], (size_t)1u);
    }
    it("closes an already failed window successfully without losing its exit1") {
        check_equal(gty_window_fail(&f.state, f.backend, GTY_IO_ERROR), GTY_IO_ERROR);
        check_equal(gty_window_close(&f.state, f.backend), GTY_OK);
        check_equal(f.state.close_phase, GTY_WINDOW_CLOSE_DONE); check_equal(gty_window_exit_status(&f.state), 1);
        check_equal(f.state.failure, GTY_IO_ERROR); check_equal(f.reports, (size_t)1u); check_equal(f.posts, (size_t)1u);
    }
    for (unsigned stage = 1u; stage <= WINDOW_STAGE_COUNT; ++stage) {
    it("stops at a failed cleanup stage without releasing later borrowers or retrying, stage=%u", stage) {
        f.fail_stage = stage;
        check_equal(gty_window_close(&f.state, f.backend), GTY_DEPENDENCY_ERROR);
        check_equal(f.state.close_phase, GTY_WINDOW_CLOSE_FAILED); check_true(f.state.stopping);
        check_equal(f.state.failure, GTY_DEPENDENCY_ERROR); check_equal(f.process.failure, GTY_DEPENDENCY_ERROR);
        for (size_t i = 0u; i < WINDOW_STAGE_COUNT; ++i) {
            check_equal(f.calls[i], i < stage ? (size_t)1u : (size_t)0u);
            check_equal(f.live[i], i + 1u >= stage);
        }
        size_t events = f.event_count;
        check_equal(gty_window_close(&f.state, f.backend), GTY_INVALID_STATE);
        check_equal(f.event_count, events); check_equal(f.reports, (size_t)1u); check_equal(f.posts, (size_t)0u);
    }
    }
    it("returns the cleanup operation error while retaining the earlier primary window failure") {
        check_equal(gty_window_fail(&f.state, f.backend, GTY_IO_ERROR), GTY_IO_ERROR);
        f.fail_stage = 2u; f.stage_error = GTY_TIMEOUT;
        check_equal(gty_window_close(&f.state, f.backend), GTY_TIMEOUT);
        check_equal(f.state.failure, GTY_IO_ERROR); check_equal(f.process.failure, GTY_IO_ERROR);
        check_equal(f.reports, (size_t)1u); check_equal(f.posts, (size_t)1u);
        check_equal(f.calls[2], (size_t)0u);
    }
    it("reports a failure raised during UI teardown without posting another close or skipping safe cleanup") {
        f.fail_in_ui = true;
        check_equal(gty_window_close(&f.state, f.backend), GTY_OK);
        check_equal(f.during_close_status, GTY_IO_ERROR); check_equal(f.state.close_phase, GTY_WINDOW_CLOSE_DONE);
        check_equal(f.state.failure, GTY_IO_ERROR); check_equal(f.process.failure, GTY_IO_ERROR);
        check_equal(f.reports, (size_t)1u); check_equal(f.posts, (size_t)0u);
        for (size_t i = 0u; i < WINDOW_STAGE_COUNT; ++i) check_false(f.live[i]);
    }
    it("reports a late error after completed close without restarting cleanup or posting") {
        check_equal(gty_window_close(&f.state, f.backend), GTY_OK);
        check_equal(gty_window_fail(&f.state, f.backend, GTY_IO_ERROR), GTY_IO_ERROR);
        check_equal(f.posts, (size_t)0u); check_equal(f.reports, (size_t)1u);
        check_equal(gty_window_close(&f.state, f.backend), GTY_OK); check_equal(f.event_count, (size_t)6u);
    }
    it("rejects an invalid close phase before any native owner action") {
        f.state.close_phase = (gty_window_close_phase)99;
        check_equal(gty_window_close(&f.state, f.backend), GTY_INVALID_STATE);
        check_equal(f.event_count, (size_t)0u); check_false(f.state.stopping);
    }
}
