#include <cleartty/termio_posix.h>
#include <tinytest.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <threads/threads.h>

static gty_status launch(char *mode, gty_posix_termio **out) {
    char *argv[] = {"cleartty-posix-child", mode, "/", NULL};
    char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
    const gty_posix_termio_options options = {
        .process = {80u, 24u, CLEARTTY_POSIX_PTY_CHILD, argv, envp, "/"},
        .history_rows = 32u, .cell_width = 8u, .cell_height = 16u
    };
    return gty_posix_termio_launch(gty_heap_allocator(), &options, out);
}

static bool matches(const gty_render_state *state, uint32_t row, const char *text) {
    for (uint32_t col = 0u; *text != '\0'; ++col, ++text) {
        const gty_cell *cell = gty_render_state_cell(state, row, col);
        if (cell == NULL || cell->codepoint != (uint32_t)(unsigned char)*text) return false;
    }
    return true;
}

static gty_status until_text(gty_posix_termio *io, gty_render_state *state,
    uint32_t row, const char *text) {
    for (unsigned turn = 0u; turn < 100u; ++turn) {
        gty_posix_termio_tick tick;
        gty_status status = gty_posix_termio_pump(io, 50u, &tick);
        if (status != GTY_OK) return status;
        size_t copied;
        status = gty_posix_termio_sync(io, state, &copied);
        if (status != GTY_OK) return status;
        if (matches(state, row, text)) return GTY_OK;
        gty_render_state_mark_clean(state);
        if (tick.eof) return GTY_CLOSED;
    }
    return GTY_TIMEOUT;
}

/* Controller only publishes. All pump, stop and exit observation during
 * the run belong to this real Salts Core thread. Join transfers ownership
 * back to the test before any assertion can unwind or free the object. */
typedef struct control_run {
    gty_posix_termio *io;
    gty_status status, exit_status;
    uint32_t code;
    size_t written;
    bool eof, closed_tick_unchanged;
} control_run;

static int drive_control_owner(void *context) {
    control_run *run = context;
    for (;;) {
        gty_posix_termio_tick tick = {.delay_ms = 99u};
        run->status = gty_posix_termio_pump(run->io, UINT32_MAX, &tick);
        if (run->status != GTY_OK) {
            run->closed_tick_unchanged = tick.delay_ms == 99u;
            break;
        }
        run->written += tick.written_bytes;
        if (tick.eof) {
            run->eof = true;
            break;
        }
    }
    run->exit_status = run->eof
        ? gty_posix_termio_wait(run->io, &run->code)
        : gty_posix_termio_poll_exit(run->io, &run->code);
    return 0;
}

suite("actual POSIX child through shared terminal owner") {
    static gty_posix_termio *io;
    static gty_render_state state;
    static bool trace_retirement;
    before_each() {
        io = NULL;
        state = (gty_render_state){0};
        trace_retirement = false;
    }
    after_each() {
        if (trace_retirement) fprintf(stderr, "TermIO malformed-VT: snapshot destroy begin\n");
        gty_render_state_destroy(&state);
        if (trace_retirement) fprintf(stderr, "TermIO malformed-VT: owner destroy begin\n");
        gty_posix_termio_destroy(io);
        io = NULL;
        if (trace_retirement) fprintf(stderr, "TermIO malformed-VT: owner destroy complete\n");
    }

    it("runs real VT queries, resize, input, alternate bank and EOF through one parser") {
        check_equal(launch("terminal", &io), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(until_text(io, &state, 1u, "READY"), GTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_equal(gty_render_state_cell(&state, 0u, 0u)->foreground, UINT32_C(0x0a141eff));
        check_equal(gty_posix_termio_resize(io, 80u, 24u), GTY_OK);
        check_equal(gty_posix_termio_resize(io, 101u, 37u), GTY_OK);
        gty_render_state_destroy(&state);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 37u, 101u), GTY_OK);
        size_t copied;
        check_equal(gty_posix_termio_sync(io, &state, &copied), GTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_true(matches(&state, 1u, "READY"));
        const uint8_t input[] = "xyz";
        check_equal(gty_posix_termio_enqueue_input(io, input, sizeof(input) - 1u), GTY_OK);
        check_equal(until_text(io, &state, 0u, "ALT"), GTY_OK);
        const uint8_t finish = '!';
        check_equal(gty_posix_termio_enqueue_input(io, &finish, 1u), GTY_OK);
        bool eof = false;
        for (unsigned turn = 0u; turn < 100u && !eof; ++turn) {
            gty_posix_termio_tick tick;
            check_equal(gty_posix_termio_pump(io, 50u, &tick), GTY_OK);
            eof = tick.eof;
        }
        check_true(eof);
        check_equal(gty_posix_termio_sync(io, &state, &copied), GTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_true(matches(&state, 1u, "READY"));
        check_true(matches(&state, 2u, "DONE"));
        gty_posix_termio_tick tick = {.delay_ms = 99u};
        check_equal(gty_posix_termio_pump(io, 0u, &tick), GTY_CLOSED);
        check_equal(tick.delay_ms, 99u);
        uint32_t code;
        check_equal(gty_posix_termio_wait(io, &code), GTY_OK);
        check_equal(code, 23u);
        check_equal(gty_posix_termio_stop(io), GTY_OK);
        check_equal(gty_posix_termio_poll_exit(io, &code), GTY_OK);
        check_equal(code, 23u);
    }

    it("rejects oversized input without publishing any prefix and observes a preposted wake") {
        check_equal(launch("hold", &io), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), GTY_OK);
        const uint8_t byte = 'x';
        check_equal(gty_posix_termio_enqueue_input(io, &byte, GTY_POSIX_TERMIO_QUEUE_BYTES),
            GTY_CAPACITY_EXCEEDED);
        check_equal(gty_posix_termio_wake(io), GTY_OK);
        gty_posix_termio_tick tick;
        check_equal(gty_posix_termio_pump(io, 4000u, &tick), GTY_OK);
        check_true(tick.woken);
        check_equal(tick.pending_input, (size_t)0u);
        check_equal(tick.written_bytes, (size_t)0u);
        check_false(tick.eof);
        uint32_t code = 99u;
        check_equal(gty_posix_termio_poll_exit(io, &code), GTY_TIMEOUT);
        check_equal(code, 99u);
        check_equal(gty_posix_termio_stop(io), GTY_OK);
        check_equal(gty_posix_termio_stop(io), GTY_OK);
        check_equal(gty_posix_termio_enqueue_input(io, &byte, 1u), GTY_CLOSED);
    }

    it("publishes input from a controller to a real separate I/O owner and child") {
        check_equal(launch("control-input", &io), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), GTY_OK);
        control_run run = {.io = io, .status = GTY_INVALID_STATE, .exit_status = GTY_INVALID_STATE};
        thrd_t thread;
        int created = thrd_create(&thread, drive_control_owner, &run);
        check_equal(created, thrd_success);
        if (created != thrd_success) return;
        const uint8_t input[] = "xyz";
        const gty_status posted = gty_posix_termio_enqueue_input(io, input, sizeof(input) - 1u);
        int result;
        if (thrd_join(thread, &result) != thrd_success) abort();
        check_equal(result, 0);
        check_equal(posted, GTY_OK);
        check_equal(run.status, GTY_OK);
        check_true(run.eof);
        check_equal(run.written, (size_t)3u);
        check_equal(run.exit_status, GTY_OK);
        check_equal(run.code, 23u);
        size_t copied;
        check_equal(gty_posix_termio_sync(io, &state, &copied), GTY_OK);
        check_true(matches(&state, 1u, "CONTROLLER-OK"));
        check_equal(gty_posix_termio_enqueue_input(io, input, sizeof(input) - 1u), GTY_CLOSED);
    }

    it("fences input before publishing stop and lets only the I/O owner retire the child") {
        check_equal(launch("hold", &io), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), GTY_OK);
        control_run run = {.io = io, .status = GTY_INVALID_STATE, .exit_status = GTY_INVALID_STATE};
        thrd_t thread;
        int created = thrd_create(&thread, drive_control_owner, &run);
        check_equal(created, thrd_success);
        if (created != thrd_success) return;
        const gty_status posted = gty_posix_termio_request_stop(io);
        const uint8_t byte = 'x';
        const gty_status rejected = gty_posix_termio_enqueue_input(io, &byte, 1u);
        const gty_status repeated = gty_posix_termio_request_stop(io);
        int result;
        if (thrd_join(thread, &result) != thrd_success) abort();
        check_equal(result, 0);
        check_equal(posted, GTY_OK);
        check_equal(rejected, GTY_CLOSED);
        check_equal(repeated, GTY_OK);
        check_equal(run.status, GTY_CLOSED);
        check_true(run.closed_tick_unchanged);
        check_false(run.eof);
        check_equal(run.written, (size_t)0u);
        check_equal(run.exit_status, GTY_OK);
        check_equal(run.code, 128u + (uint32_t)SIGKILL);
        size_t copied;
        check_equal(gty_posix_termio_sync(io, &state, &copied), GTY_OK);
        check_true(matches(&state, 0u, "PTY-READY"));
        check_equal(gty_posix_termio_stop(io), GTY_OK);
    }

    for (unsigned live = 1u; live <= 2u; ++live) {
    it("fences the first real parser failure without replaying the native bytes live_child=%u", (unsigned)(live == 1u)) {
        trace_retirement = true;
        const char *mode = live == 1u ? "invalid-vt-hold" : "invalid-vt";
        fprintf(stderr, "TermIO malformed-VT mode=%s: launch\n", mode);
        /* The child mode is a read-only string borrowed during exec. */
        gty_status status = launch(live == 1u ? "invalid-vt-hold" : "invalid-vt", &io);
        fprintf(stderr, "TermIO malformed-VT: launch status=%d\n", (int)status);
        check_equal(status, GTY_OK);
        status = gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u);
        fprintf(stderr, "TermIO malformed-VT: snapshot init status=%d\n", (int)status);
        check_equal(status, GTY_OK);
        for (unsigned turn = 0u; turn < 100u && status == GTY_OK; ++turn) {
            gty_posix_termio_tick tick;
            status = gty_posix_termio_pump(io, 50u, &tick);
        }
        fprintf(stderr, "TermIO malformed-VT: first pump terminal status=%d\n", (int)status);
        check_equal(status, GTY_INVALID_DATA);
        size_t copied = 99u;
        status = gty_posix_termio_sync(io, &state, &copied);
        fprintf(stderr, "TermIO malformed-VT: fenced sync status=%d\n", (int)status);
        check_equal(status, GTY_INVALID_DATA);
        check_equal(copied, (size_t)99u);
        gty_posix_termio_tick tick = {.delay_ms = 99u};
        status = gty_posix_termio_pump(io, 0u, &tick);
        fprintf(stderr, "TermIO malformed-VT: fenced pump status=%d\n", (int)status);
        check_equal(status, GTY_INVALID_DATA);
        check_equal(tick.delay_ms, 99u);
        const uint8_t byte = 'x';
        check_equal(gty_posix_termio_enqueue_input(io, &byte, 1u), GTY_INVALID_DATA);
        check_equal(gty_posix_termio_request_stop(io), GTY_INVALID_DATA);
        if (live == 1u) {
            uint32_t code = 99u;
            check_equal(gty_posix_termio_poll_exit(io, &code), GTY_TIMEOUT);
            check_equal(code, 99u);
        }
        fprintf(stderr, "TermIO malformed-VT: stop begin\n");
        status = gty_posix_termio_stop(io);
        fprintf(stderr, "TermIO malformed-VT: stop status=%d\n", (int)status);
        check_equal(status, GTY_OK);

    }
    }
}
