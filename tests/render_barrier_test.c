#include <cleartty/render_barrier.h>
#include <tinytest.h>

enum barrier_event { BARRIER_OBSERVE = 1, BARRIER_CLOCK, BARRIER_WAIT, BARRIER_PUBLISH, BARRIER_WAKE };
enum { BARRIER_SCRIPT_CAPACITY = 6, BARRIER_TRACE_CAPACITY = 24 };
typedef struct barrier_fixture {
    gty_render_barrier_backend barrier;
    gty_render_redraw_backend redraw;
    gty_render_observation observations[BARRIER_SCRIPT_CAPACITY];
    uint64_t times[BARRIER_SCRIPT_CAPACITY];
    gty_status results[BARRIER_SCRIPT_CAPACITY];
    uint32_t waited[BARRIER_SCRIPT_CAPACITY];
    unsigned events[BARRIER_TRACE_CAPACITY];
    size_t observation_count, time_count, result_count;
    size_t observes, clocks, waits, count, publishes, wakes, observe_fail_at, clock_fail_at;
    gty_status observe_error, clock_error, wake_error;
    bool force;
    uint64_t output;
} barrier_fixture;

static void barrier_trace(barrier_fixture *f, unsigned event) {
    check_less(f->count, (size_t)BARRIER_TRACE_CAPACITY); f->events[f->count++] = event;
}
static gty_status barrier_observe(void *self, gty_render_observation *out) {
    barrier_fixture *f = self; barrier_trace(f, BARRIER_OBSERVE);
    check_less(f->observes, f->observation_count);
    *out = f->observations[f->observes++]; /* Deliberately partial output on error. */
    return f->observe_fail_at == f->observes ? f->observe_error : GTY_OK;
}
static gty_status barrier_clock(void *self, uint64_t *out) {
    barrier_fixture *f = self; barrier_trace(f, BARRIER_CLOCK);
    check_less(f->clocks, f->time_count); *out = f->times[f->clocks++];
    return f->clock_fail_at == f->clocks ? f->clock_error : GTY_OK;
}
static gty_status barrier_wait(void *self, uint32_t timeout_ms) {
    barrier_fixture *f = self; barrier_trace(f, BARRIER_WAIT);
    check_less(f->waits, f->result_count); f->waited[f->waits] = timeout_ms;
    return f->results[f->waits++];
}
static void redraw_publish(void *self) {
    barrier_fixture *f = self; barrier_trace(f, BARRIER_PUBLISH); ++f->publishes;
    check_equal(f->output, UINT64_C(999)); f->force = true;
}
static gty_status redraw_wake(void *self) {
    barrier_fixture *f = self; barrier_trace(f, BARRIER_WAKE); ++f->wakes;
    check_true(f->force); check_equal(f->output, UINT64_C(999)); return f->wake_error;
}
CMETA_IMPLEMENTS(gty_render_barrier_backend, barrier_native, 0u,
    .observe = barrier_observe, .clock = barrier_clock, .wait = barrier_wait);
CMETA_IMPLEMENTS(gty_render_redraw_backend, redraw_native, 0u,
    .observe = barrier_observe, .publish = redraw_publish, .wake = redraw_wake);

suite("portable frame barrier and redraw admission") {
    static barrier_fixture f;
    before_each() {
        f = (barrier_fixture){.observation_count = 1u, .time_count = 2u, .result_count = 1u,
            .observations = {{UINT64_C(7), GTY_OK, GTY_RENDER_WORKER_RUNNING}},
            .times = {UINT64_C(100), UINT64_C(101)}, .results = {GTY_TIMEOUT},
            .observe_error = GTY_IO_ERROR, .clock_error = GTY_DEPENDENCY_ERROR, .output = UINT64_C(999)};
        f.barrier = gty_render_barrier_backend_bind(&f, &barrier_native_vtable);
        f.redraw = gty_render_redraw_backend_bind(&f, &redraw_native_vtable);
    }
    it("admits every barrier method even for zero or infinite waits") {
        for (unsigned missing = 0u; missing < 5u; ++missing) {
            gty_render_barrier_backend_vtable table = barrier_native_vtable;
            f.barrier = gty_render_barrier_backend_bind(&f, &table);
            switch (missing) {
            case 0u: f.barrier.self = NULL; break;
            case 1u: f.barrier.vtable = NULL; break;
            case 2u: table.observe = NULL; break;
            case 3u: table.clock = NULL; break;
            default: table.wait = NULL; break;
            }
            check_equal(gty_render_barrier_wait(f.barrier, 7u, 0u), GTY_INVALID_ARGUMENT);
            check_equal(gty_render_barrier_wait(f.barrier, 7u, UINT32_MAX), GTY_INVALID_ARGUMENT);
            check_equal(f.count, (size_t)0u);
        }
    }
    it("requires every redraw method and output before observation or publication") {
        for (unsigned missing = 0u; missing < 5u; ++missing) {
            gty_render_redraw_backend_vtable table = redraw_native_vtable;
            f.redraw = gty_render_redraw_backend_bind(&f, &table);
            switch (missing) {
            case 0u: f.redraw.self = NULL; break;
            case 1u: f.redraw.vtable = NULL; break;
            case 2u: table.observe = NULL; break;
            case 3u: table.publish = NULL; break;
            default: table.wake = NULL; break;
            }
            check_equal(gty_render_redraw_request(f.redraw, &f.output), GTY_INVALID_ARGUMENT);
            check_equal(f.count, (size_t)0u); check_equal(f.output, UINT64_C(999));
        }
        check_equal(gty_render_redraw_request(gty_render_redraw_backend_bind(&f, &redraw_native_vtable), NULL), GTY_INVALID_ARGUMENT);
        check_equal(f.count, (size_t)0u);
    }
    it("lets observed completion win over later worker error or stopped state") {
        f.observations[0] = (gty_render_observation){8u, GTY_IO_ERROR, GTY_RENDER_WORKER_STOPPED};
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 0u), GTY_OK);
        check_equal(f.observes, (size_t)1u); check_equal(f.clocks, (size_t)1u); check_equal(f.waits, (size_t)0u);
    }
    it("polls an unfulfilled barrier once without calling native wait") {
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 0u), GTY_TIMEOUT);
        check_equal(f.observes, (size_t)1u); check_equal(f.waits, (size_t)0u); check_equal(f.clocks, (size_t)2u);
    }
    it("uses one shrinking budget across multiple event or termination wakes") {
        const unsigned expected[] = {BARRIER_CLOCK, BARRIER_OBSERVE, BARRIER_CLOCK, BARRIER_WAIT,
            BARRIER_OBSERVE, BARRIER_CLOCK, BARRIER_WAIT, BARRIER_OBSERVE};
        f.observation_count = 3u; f.time_count = 3u; f.result_count = 2u;
        f.observations[1] = f.observations[0];
        f.observations[2] = (gty_render_observation){8u, GTY_IO_ERROR, GTY_RENDER_WORKER_STOPPED};
        f.times[1] = 103u; f.times[2] = 107u; f.results[0] = f.results[1] = GTY_OK;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_OK);
        check_equal(f.waited[0], UINT32_C(7)); check_equal(f.waited[1], UINT32_C(3));
        check_equal(f.count, sizeof(expected) / sizeof(expected[0])); check_equal(f.events, expected, sizeof(expected));
    }
    it("expires the original budget after a wake without starting another wait") {
        f.observation_count = 2u; f.observations[1] = f.observations[0]; f.time_count = 3u;
        f.times[1] = 103u; f.times[2] = 110u; f.results[0] = GTY_OK;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_TIMEOUT);
        check_equal(f.observes, (size_t)2u); check_equal(f.waits, (size_t)1u); check_equal(f.waited[0], UINT32_C(7));
    }
    it("returns native timeout without a final success observation") {
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_TIMEOUT);
        check_equal(f.observes, (size_t)1u); check_equal(f.waits, (size_t)1u); check_equal(f.waited[0], UINT32_C(9));
    }
    it("uses no clock for infinite waits and re-observes after a wake") {
        f.observation_count = 2u; f.observations[1] = (gty_render_observation){8u, GTY_OK, GTY_RENDER_WORKER_RUNNING};
        f.results[0] = GTY_OK;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, UINT32_MAX), GTY_OK);
        check_equal(f.clocks, (size_t)0u); check_equal(f.waits, (size_t)1u); check_equal(f.waited[0], UINT32_MAX);
    }
    it("rejects impossible infinite timeout without a second observation") {
        check_equal(gty_render_barrier_wait(f.barrier, 7u, UINT32_MAX), GTY_INVALID_STATE);
        check_equal(f.clocks, (size_t)0u); check_equal(f.observes, (size_t)1u); check_equal(f.waits, (size_t)1u);
    }
    it("preserves worker failure before phase rejection or waiting") {
        f.observations[0].failure = GTY_IO_ERROR; f.observations[0].phase = GTY_RENDER_WORKER_STOPPED;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_IO_ERROR);
        check_equal(f.waits, (size_t)0u); check_equal(f.clocks, (size_t)1u);
    }
    for (unsigned phase = 0u; phase < 3u; ++phase) {
    it("rejects new stopped or unknown unfulfilled state, phase=%u", phase) {
        f.observations[0].phase = phase == 0u ? GTY_RENDER_WORKER_NEW : phase == 1u ?
            GTY_RENDER_WORKER_STOPPED : (gty_render_worker_phase)99;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), phase == 2u ? GTY_INVALID_DATA : GTY_INVALID_STATE);
        check_equal(f.waits, (size_t)0u); check_equal(f.observes, (size_t)1u);
    }
    }
    it("allows a stopping worker to complete its current frame") {
        f.observations[0].phase = GTY_RENDER_WORKER_STOPPING;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_TIMEOUT);
        check_equal(f.waits, (size_t)1u);
    }
    it("does not use partially written observation outputs after a provider error") {
        f.observations[0].frames = UINT64_MAX; f.observe_fail_at = 1u;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_IO_ERROR);
        check_equal(f.waits, (size_t)0u); check_equal(f.clocks, (size_t)1u);
    }
    for (unsigned which = 1u; which <= 2u; ++which) {
    it("propagates initial or remaining-budget clock failure, read=%u", which) {
        f.clock_fail_at = which;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_DEPENDENCY_ERROR);
        check_equal(f.clocks, (size_t)which); check_equal(f.waits, (size_t)0u);
    }
    }
    it("rejects deadline overflow before observing or waiting") {
        f.times[0] = UINT64_MAX - 8u;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 9u), GTY_CAPACITY_EXCEEDED);
        check_equal(f.clocks, (size_t)1u); check_equal(f.observes, (size_t)0u); check_equal(f.waits, (size_t)0u);
    }
    it("accepts the largest nonoverflowing deadline exactly") {
        f.times[0] = UINT64_MAX - 9u; f.times[1] = UINT64_MAX - 1u;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 9u), GTY_TIMEOUT);
        check_equal(f.waited[0], UINT32_C(1));
    }
    it("retains the maximum finite duration without truncation or clamping") {
        check_equal(gty_render_barrier_wait(f.barrier, 7u, UINT32_MAX - 1u), GTY_TIMEOUT);
        check_equal(f.waited[0], UINT32_MAX - 2u);
    }
    it("rejects a backward clock before remaining-time subtraction") {
        f.times[1] = 99u;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_INVALID_DATA);
        check_equal(f.waits, (size_t)0u);
    }
    it("detects a backward clock across successive wakes, not just against start") {
        f.observation_count = 2u; f.observations[1] = f.observations[0]; f.time_count = 3u;
        f.times[1] = 105u; f.times[2] = 104u; f.results[0] = GTY_OK;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_INVALID_DATA);
        check_equal(f.waits, (size_t)1u); check_equal(f.observes, (size_t)2u);
    }
    it("propagates native wait error without another clock or observation") {
        f.results[0] = GTY_IO_ERROR;
        check_equal(gty_render_barrier_wait(f.barrier, 7u, 10u), GTY_IO_ERROR);
        check_equal(f.waits, (size_t)1u); check_equal(f.observes, (size_t)1u); check_equal(f.clocks, (size_t)2u);
    }
    it("does not treat a wrapped or smaller sequence as completed") {
        check_equal(gty_render_barrier_wait(f.barrier, UINT64_MAX, 0u), GTY_TIMEOUT);
        check_equal(f.waits, (size_t)0u);
    }
    it("publishes redraw before wake and commits output only after successful wake") {
        const unsigned expected[] = {BARRIER_OBSERVE, BARRIER_PUBLISH, BARRIER_WAKE};
        check_equal(gty_render_redraw_request(f.redraw, &f.output), GTY_OK);
        check_equal(f.output, UINT64_C(7)); check_true(f.force);
        check_equal(f.count, (size_t)3u); check_equal(f.events, expected, sizeof(expected));
        check_equal(f.clocks, (size_t)0u); check_equal(f.waits, (size_t)0u);
    }
    it("preserves output on wake failure without rolling back the published redraw") {
        f.wake_error = GTY_IO_ERROR;
        check_equal(gty_render_redraw_request(f.redraw, &f.output), GTY_IO_ERROR);
        check_equal(f.output, UINT64_C(999)); check_true(f.force);
        check_equal(f.publishes, (size_t)1u); check_equal(f.wakes, (size_t)1u);
    }
    for (unsigned phase = 0u; phase < 4u; ++phase) {
    it("rejects redraw for new stopping stopped or unknown phase, phase=%u", phase) {
        f.observations[0].phase = phase == 0u ? GTY_RENDER_WORKER_NEW : phase == 1u ?
            GTY_RENDER_WORKER_STOPPING : phase == 2u ? GTY_RENDER_WORKER_STOPPED : (gty_render_worker_phase)99;
        check_equal(gty_render_redraw_request(f.redraw, &f.output), phase == 3u ? GTY_INVALID_DATA : GTY_INVALID_STATE);
        check_equal(f.output, UINT64_C(999)); check_equal(f.count, (size_t)1u); check_false(f.force);
    }
    }
    it("rejects a worker error even while phase is still running") {
        f.observations[0].failure = GTY_IO_ERROR;
        check_equal(gty_render_redraw_request(f.redraw, &f.output), GTY_IO_ERROR);
        check_equal(f.output, UINT64_C(999)); check_equal(f.publishes, (size_t)0u); check_equal(f.wakes, (size_t)0u);
    }
    it("propagates redraw observation error without using partially written success facts") {
        f.observe_fail_at = 1u;
        check_equal(gty_render_redraw_request(f.redraw, &f.output), GTY_IO_ERROR);
        check_equal(f.output, UINT64_C(999)); check_equal(f.publishes, (size_t)0u); check_equal(f.wakes, (size_t)0u);
    }
}
