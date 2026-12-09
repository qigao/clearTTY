#include <cleartty/process.h>
#include <tinytest.h>

enum { PROCESS_FIXTURE_CAPACITY = 17 };
typedef enum process_action { PROCESS_QUIT, PROCESS_FAIL, PROCESS_REPORT,
    PROCESS_STOP, PROCESS_STOP_REPORT, PROCESS_NESTED_RUN, PROCESS_RETIRE } process_action;
typedef struct process_fixture {
    cleartty_process_state state;
    cleartty_process_backend backend;
    cleartty_process_window_state windows[PROCESS_FIXTURE_CAPACITY];
    unsigned fenced[PROCESS_FIXTURE_CAPACITY], closed[PROCESS_FIXTURE_CAPACITY], released[PROCESS_FIXTURE_CAPACITY];
    unsigned sequence, opens, steps, inspections, finishes, finish_order;
    bool provider_alive, callback_active, stop_in_open, run_in_open, reenter_close;
    cleartty_status open_status, finish_status;
    process_action action;
} process_fixture;
static cleartty_status process_fixture_open(void *self) {
    process_fixture *f = self; check_true(f->provider_alive); ++f->opens;
    if (f->run_in_open) check_equal(cleartty_process_run(&f->state, f->backend, PROCESS_FIXTURE_CAPACITY), 1);
    if (f->stop_in_open) {
        f->callback_active = true;
        check_equal(cleartty_process_shutdown(&f->state, f->backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(f->state.phase, CLEARTTY_PROCESS_FENCED);
        check_equal(f->finishes, 0u); check_equal(f->closed[0], 0u);
        check_equal(f->windows[0], CLEARTTY_PROCESS_WINDOW_OPENING);
        f->callback_active = false;
    }
    return f->open_status;
}
static cleartty_process_window_state process_fixture_inspect(void *self, size_t index) {
    process_fixture *f = self; check_true(f->provider_alive); ++f->inspections;
    check_less(index, (size_t)PROCESS_FIXTURE_CAPACITY); return f->windows[index];
}
static void process_fixture_fence(void *self, size_t index) {
    process_fixture *f = self; check_true(f->provider_alive);
    check_equal(f->fenced[index], 0u); f->fenced[index] = ++f->sequence;
}
static void process_fixture_close(void *self, size_t index) {
    process_fixture *f = self; check_true(f->provider_alive); check_false(f->callback_active);
    check_equal(f->state.phase, CLEARTTY_PROCESS_CLOSING); check_equal(f->closed[index], 0u);
    /* Every other present owner must have stopped accepting work first. */
    for (size_t i = 0u; i < PROCESS_FIXTURE_CAPACITY; ++i)
        if (f->windows[i] != CLEARTTY_PROCESS_WINDOW_ABSENT) check_not_equal(f->fenced[i], 0u);
    if (f->reenter_close)
        check_equal(cleartty_process_shutdown(&f->state, f->backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_INVALID_STATE);
    f->closed[index] = ++f->sequence; f->windows[index] = CLEARTTY_PROCESS_WINDOW_RETIRED;
}
static void process_fixture_release(void *self, size_t index) {
    process_fixture *f = self; check_true(f->provider_alive); check_false(f->callback_active);
    check_equal(f->windows[index], CLEARTTY_PROCESS_WINDOW_RETIRED); check_equal(f->released[index], 0u);
    if (f->state.phase == CLEARTTY_PROCESS_CLOSING) check_not_equal(f->closed[index], 0u);
    f->released[index] = ++f->sequence; f->windows[index] = CLEARTTY_PROCESS_WINDOW_ABSENT;
}
static cleartty_status process_fixture_finish(void *self) {
    process_fixture *f = self; check_true(f->provider_alive); check_false(f->callback_active);
    check_equal(f->finishes, 0u);
    for (size_t i = 0u; i < PROCESS_FIXTURE_CAPACITY; ++i) check_equal(f->windows[i], CLEARTTY_PROCESS_WINDOW_ABSENT);
    ++f->finishes; f->finish_order = ++f->sequence; return f->finish_status;
}
static cleartty_status process_fixture_next(void *self, bool *out_continue) {
    process_fixture *f = self; check_true(f->provider_alive); check_true(f->state.in_backend);
    f->callback_active = true; ++f->steps; *out_continue = false;
    cleartty_status status = CLEARTTY_OK;
    switch (f->action) {
    case PROCESS_QUIT: cleartty_process_note_exit(&f->state, 23); break;
    case PROCESS_FAIL: status = CLEARTTY_IO_ERROR; break;
    case PROCESS_REPORT:
        cleartty_process_record_error(&f->state, CLEARTTY_OUT_OF_MEMORY); status = CLEARTTY_IO_ERROR; break;
    case PROCESS_STOP:
    case PROCESS_STOP_REPORT:
        check_equal(cleartty_process_collect(&f->state, f->backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_process_shutdown(&f->state, f->backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_shutdown(&f->state, f->backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(f->closed[0], 0u); check_equal(f->released[0], 0u); check_equal(f->finishes, 0u);
        check_equal(f->windows[0], CLEARTTY_PROCESS_WINDOW_LIVE);
        check_true(cleartty_process_stopping(&f->state)); *out_continue = true;
        if (f->action == PROCESS_STOP_REPORT) {
            cleartty_process_record_error(&f->state, CLEARTTY_OUT_OF_MEMORY); status = CLEARTTY_IO_ERROR;
        }
        break;
    case PROCESS_NESTED_RUN:
        check_equal(cleartty_process_run(&f->state, f->backend, PROCESS_FIXTURE_CAPACITY), 1); break;
    case PROCESS_RETIRE:
        if (f->steps == 1u) { f->windows[0] = CLEARTTY_PROCESS_WINDOW_RETIRED; *out_continue = true; }
        else { check_equal(f->windows[0], CLEARTTY_PROCESS_WINDOW_ABSENT); check_not_equal(f->released[0], 0u); }
        break;
    }
    f->callback_active = false; return status;
}
CMETA_IMPLEMENTS(cleartty_process_backend, fixture_process, 0u,
    .open = process_fixture_open, .inspect = process_fixture_inspect, .fence = process_fixture_fence,
    .close = process_fixture_close, .release = process_fixture_release, .finish = process_fixture_finish,
    .next = process_fixture_next);

suite("portable process and window lifetime") {
    static process_fixture f;
    before_each() {
        f = (process_fixture){.provider_alive = true};
        f.backend = fixture_process_as_cleartty_process_backend(&f);
    }
    after_each() {
        if (f.state.phase != CLEARTTY_PROCESS_BROKEN)
            (void)cleartty_process_shutdown(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY);
        f.provider_alive = false; /* Provider survives all callbacks and run return. */
    }
    it("fences the entire inventory before close and releases only after close, without an eight-window limit") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_OPENING; f.windows[8] = CLEARTTY_PROCESS_WINDOW_LIVE;
        f.windows[16] = CLEARTTY_PROCESS_WINDOW_RETIRED; f.reenter_close = true;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_false(cleartty_process_stopping(&f.state));
        check_equal(cleartty_process_shutdown(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(f.state.phase, CLEARTTY_PROCESS_CLOSED);
        check_less(f.fenced[16], f.closed[0]); check_less(f.closed[0], f.released[0]);
        check_less(f.closed[8], f.released[8]); check_less(f.closed[16], f.released[16]);
        check_less(f.released[16], f.finish_order);
        unsigned callbacks = f.sequence, inspections = f.inspections;
        check_equal(cleartty_process_shutdown(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_run(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), 0);
        check_equal(cleartty_process_collect(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(f.sequence, callbacks); check_equal(f.inspections, inspections); check_equal(f.steps, 0u);
    }
    it("collects retired storage while preserving opening and live owners") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_OPENING; f.windows[8] = CLEARTTY_PROCESS_WINDOW_RETIRED;
        f.windows[16] = CLEARTTY_PROCESS_WINDOW_LIVE;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_collect(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(f.windows[0], CLEARTTY_PROCESS_WINDOW_OPENING); check_equal(f.windows[16], CLEARTTY_PROCESS_WINDOW_LIVE);
        check_equal(f.windows[8], CLEARTTY_PROCESS_WINDOW_ABSENT); check_equal(f.closed[8], 0u); check_equal(f.finishes, 0u);
    }
    it("retains partial open resources for component rollback and preserves the original failure") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_OPENING; f.open_status = CLEARTTY_IO_ERROR; f.finish_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_IO_ERROR);
        check_equal(f.windows[0], CLEARTTY_PROCESS_WINDOW_OPENING); check_equal(f.finishes, 0u);
        check_equal(cleartty_process_run(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), 1); check_equal(f.steps, 0u);
        check_equal(cleartty_process_shutdown(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_IO_ERROR);
        check_equal(f.state.phase, CLEARTTY_PROCESS_CLOSED); check_equal(f.finishes, 1u);
    }
    it("reports native finish failure once after every owner has been released") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_LIVE; f.finish_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_shutdown(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(f.state.phase, CLEARTTY_PROCESS_CLOSED); check_equal(cleartty_process_exit_status(&f.state), 1);
        check_equal(cleartty_process_shutdown(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(f.finishes, 1u);
    }
    it("drains a repeated shutdown request only after the native step callback returns") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_LIVE; f.action = PROCESS_STOP;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_run(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), 0);
        check_equal(f.state.phase, CLEARTTY_PROCESS_CLOSED); check_equal(f.steps, 1u); check_equal(f.finishes, 1u);
        check_not_equal(f.closed[0], 0u); check_false(f.state.in_backend); check_false(f.state.running);
    }
    it("drains shutdown during open and refuses to publish successful activation") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_OPENING; f.stop_in_open = true;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_CLOSED);
        check_equal(f.state.phase, CLEARTTY_PROCESS_CLOSED); check_equal(f.finishes, 1u); check_equal(f.steps, 0u);
    }
    it("drains a pending shutdown even when the same callback and finish report failures") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_LIVE; f.action = PROCESS_STOP_REPORT; f.finish_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_run(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), 1);
        check_equal(f.state.phase, CLEARTTY_PROCESS_CLOSED); check_equal(f.state.failure, CLEARTTY_OUT_OF_MEMORY);
        check_equal(f.steps, 1u); check_equal(f.finishes, 1u); check_not_equal(f.released[0], 0u);
    }
    it("preserves an open error over cancellation and native cleanup errors") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_OPENING; f.stop_in_open = true;
        f.open_status = CLEARTTY_OUT_OF_MEMORY; f.finish_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OUT_OF_MEMORY);
        check_equal(f.state.phase, CLEARTTY_PROCESS_CLOSED); check_equal(f.finishes, 1u);
    }
    it("rejects starting the message loop while native open still borrows the host") {
        f.run_in_open = true;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_INVALID_STATE);
        check_equal(f.state.failure, CLEARTTY_INVALID_STATE); check_equal(f.steps, 0u);
        check_equal(f.inspections, 0u); check_false(f.state.in_backend); check_false(f.state.running);
    }
    it("retains the last-window exit code and leaves final cleanup with the caller") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_LIVE;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_run(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), 23);
        check_equal(f.state.phase, CLEARTTY_PROCESS_ACTIVE); check_equal(f.steps, 1u); check_equal(f.finishes, 0u);
    }
    it("reaps between native steps, never while their callbacks still borrow windows") {
        f.windows[0] = CLEARTTY_PROCESS_WINDOW_LIVE; f.action = PROCESS_RETIRE;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_run(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), 0);
        check_equal(f.steps, 2u); check_not_equal(f.released[0], 0u); check_equal(f.closed[0], 0u);
    }
    it("stops on a native step error and preserves a callback error reported before that error") {
        const process_action actions[] = {PROCESS_FAIL, PROCESS_REPORT, PROCESS_NESTED_RUN};
        const cleartty_status errors[] = {CLEARTTY_IO_ERROR, CLEARTTY_OUT_OF_MEMORY, CLEARTTY_INVALID_STATE};
        for (size_t i = 0u; i < sizeof(actions)/sizeof(*actions); ++i) {
            f.state = (cleartty_process_state){0}; f.action = actions[i]; f.steps = 0u; f.finishes = 0u;
            check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
            check_equal(cleartty_process_run(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), 1);
            check_equal(f.steps, 1u); check_equal(f.state.failure, errors[i]);
            cleartty_process_record_error(&f.state, CLEARTTY_OK); cleartty_process_note_exit(&f.state, 97);
            check_equal(cleartty_process_exit_status(&f.state), 1);
            check_equal(cleartty_process_shutdown(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), errors[i]);
        }
    }
    it("admits every method and capacity before open and rejects a second activation") {
        cleartty_process_backend_vtable missing = fixture_process_vtable; missing.close = NULL;
        cleartty_process_backend incomplete = cleartty_process_backend_bind(&f, &missing);
        check_equal(cleartty_process_open(&f.state, incomplete, PROCESS_FIXTURE_CAPACITY), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_process_vtable; missing.next = NULL;
        check_equal(cleartty_process_open(&f.state, incomplete, PROCESS_FIXTURE_CAPACITY), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_process_open(&f.state, f.backend, 0u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_process_open(NULL, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_INVALID_ARGUMENT);
        check_equal(f.opens, 0u); check_equal(f.state.phase, CLEARTTY_PROCESS_NEW);
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_INVALID_STATE);
        check_equal(f.opens, 1u);
    }
    it("stops on malformed inventory without guessing how to release its resources") {
        f.windows[0] = (cleartty_process_window_state)99;
        check_equal(cleartty_process_open(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_OK);
        check_equal(cleartty_process_run(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), 1);
        check_equal(f.state.phase, CLEARTTY_PROCESS_BROKEN); check_equal(f.state.failure, CLEARTTY_INVALID_DATA);
        check_equal(f.steps, 0u); check_equal(f.released[0], 0u); check_equal(f.finishes, 0u);
        check_equal(cleartty_process_shutdown(&f.state, f.backend, PROCESS_FIXTURE_CAPACITY), CLEARTTY_INVALID_STATE);
    }
}
