#include <cleartty/render_source_native.h>
#include <cleartty/termio_posix_worker.h>
#include <cleartty/termio.h>
#include <cleartty/session_native.h>
#include <cleartty/keyboard.h>
#include <tinytest.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <threads/threads.h>
#include "allocation_fixture.h"

static cleartty_status launch_with(stl_allocator allocator, char *mode, cleartty_posix_termio **out) {
    char *argv[] = {"cleartty-posix-child", mode, "/", NULL};
    char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
    const cleartty_session_options options = {
        .cols = 80u, .rows = 24u, .history_rows = 32u, .cell_width = 8u, .cell_height = 16u,
        .directory = vstr_from_cstr("/"), .cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE,
        .colors = cleartty_terminal_colors_defaults(), .launch_kind = CLEARTTY_SESSION_LAUNCH_POSIX,
        .posix = {CLEARTTY_POSIX_PTY_CHILD, argv, envp}
    };
    return cleartty_posix_termio_launch(allocator, &options, out);
}

static cleartty_status launch(char *mode, cleartty_posix_termio **out) {
    return launch_with(cleartty_heap_allocator(), mode, out);
}

static cleartty_status launch_worker(stl_allocator allocator, char *mode,
    cleartty_termio **out) {
    char *argv[] = {"cleartty-posix-child", mode, "/", NULL};
    char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
    const cleartty_session_options options = {
        .cols = 80u, .rows = 24u, .history_rows = 32u, .cell_width = 8u, .cell_height = 16u,
        .directory = vstr_from_cstr("/"), .cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE,
        .colors = cleartty_terminal_colors_defaults(), .launch_kind = CLEARTTY_SESSION_LAUNCH_POSIX,
        .posix = {CLEARTTY_POSIX_PTY_CHILD, argv, envp}
    };
    return cleartty_termio_launch(allocator, &options, out);
}

static bool matches(const cleartty_render_state *state, uint32_t row, const char *text) {
    for (uint32_t col = 0u; *text != '\0'; ++col, ++text) {
        const cleartty_cell *cell = cleartty_render_state_cell(state, row, col);
        if (cell == NULL || cell->codepoint != (uint32_t)(unsigned char)*text) return false;
    }
    return true;
}

static cleartty_status until_text(cleartty_posix_termio *io, cleartty_render_state *state,
    uint32_t row, const char *text) {
    for (unsigned turn = 0u; turn < 100u; ++turn) {
        cleartty_posix_termio_tick tick;
        cleartty_status status = cleartty_posix_termio_pump(io, 50u, &tick);
        if (status != CLEARTTY_OK) return status;
        size_t copied;
        status = cleartty_posix_termio_sync(io, state, &copied);
        if (status != CLEARTTY_OK) return status;
        if (matches(state, row, text)) return CLEARTTY_OK;
        cleartty_render_state_mark_clean(state);
        if (tick.eof) return CLEARTTY_CLOSED;
    }
    return CLEARTTY_TIMEOUT;
}

/* Observe retained output through actual owner requests and activity events.
 * No sleep, repeated timed poll, or direct parser/PTY borrow. The CTest
 * deadline bounds a broken native notification or child protocol. */
static cleartty_status worker_until_text(cleartty_termio *worker,
    cleartty_render_state *state, uint32_t row, const char *expected) {
    uint64_t sequence = 0u;
    for (;;) {
        size_t copied;
        cleartty_status status = cleartty_termio_sync_render_state(worker, state, &copied);
        if (status != CLEARTTY_OK) return status;
        if (matches(state, row, expected)) return CLEARTTY_OK;
        cleartty_render_state_mark_clean(state);
        status = cleartty_posix_termio_worker_wait_activity(worker, sequence, &sequence);
        if (status == CLEARTTY_CLOSED) {
            /* A final activity can race with the snapshot preceding the wait. */
            status = cleartty_termio_sync_render_state(worker, state, &copied);
            return status == CLEARTTY_OK && !matches(state, row, expected) ? CLEARTTY_CLOSED : status;
        }
        if (status != CLEARTTY_OK) return status;
    }
}

/* Controller only publishes. All pump, stop and exit observation during
 * the run belong to this real Salts Core thread. Join transfers ownership
 * back to the test before any assertion can unwind or free the object. */
typedef struct control_run {
    cleartty_posix_termio *io;
    cleartty_status status, exit_status;
    uint32_t code;
    size_t written, resized;
    bool eof, closed_tick_unchanged;
} control_run;

static int drive_control_owner(void *context) {
    control_run *run = context;
    for (;;) {
        cleartty_posix_termio_tick tick = {.delay_ms = 99u};
        run->status = cleartty_posix_termio_pump(run->io, UINT32_MAX, &tick);
        if (run->status != CLEARTTY_OK) {
            run->closed_tick_unchanged = tick.delay_ms == 99u;
            break;
        }
        run->written += tick.written_bytes;
        if (tick.resized) ++run->resized;
        if (tick.eof) {
            run->eof = true;
            break;
        }
    }
    run->exit_status = run->eof
        ? cleartty_posix_termio_wait(run->io, &run->code)
        : cleartty_posix_termio_poll_exit(run->io, &run->code);
    return 0;
}

suite("actual POSIX child through shared terminal owner") {
    static cleartty_posix_termio *io;
    static cleartty_termio *managed, *other;
    static cleartty_render_state state, other_state;
    static cleartty_render_scene scene;
    static cleartty_owned_bytes archive;
    static cleartty_link_snapshot *links;
    static cleartty_regex_capture_request regex_capture;
    static bool trace_retirement;
    static allocation_probe allocation;
    before_each() {
        io = NULL;
        managed = NULL;
        other = NULL;
        state = (cleartty_render_state){0};
        other_state = (cleartty_render_state){0};
        scene = (cleartty_render_scene){0};
        archive = (cleartty_owned_bytes){0};
        links = NULL;
        regex_capture = (cleartty_regex_capture_request){0};
        trace_retirement = false;
        allocation = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
    }
    after_each() {
        if (trace_retirement) fprintf(stderr, "TermIO malformed-VT: snapshot destroy begin\n");
        cleartty_render_scene_destroy(&scene);
        cleartty_owned_bytes_destroy(&archive);
        cleartty_link_snapshot_destroy(links);
        links = NULL;
        cleartty_regex_snapshot_destroy(regex_capture.snapshot);
        regex_capture = (cleartty_regex_capture_request){0};
        cleartty_render_state_destroy(&state);
        cleartty_render_state_destroy(&other_state);
        if (trace_retirement) fprintf(stderr, "TermIO malformed-VT: owner destroy begin\n");
        cleartty_posix_termio_destroy(io);
        io = NULL;
        cleartty_termio_destroy(managed);
        managed = NULL;
        cleartty_termio_destroy(other);
        other = NULL;
        check_equal(allocation.used, (size_t)0u);
        check_equal(allocation.live, (size_t)0u);
        if (trace_retirement) fprintf(stderr, "TermIO malformed-VT: owner destroy complete\n");
    }

    it("runs real VT queries, resize, input, alternate bank and EOF through one parser") {
        check_equal(launch("terminal", &io), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(until_text(io, &state, 1u, "READY"), CLEARTTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_equal(cleartty_render_state_cell(&state, 0u, 0u)->foreground, UINT32_C(0x0a141eff));
        check_equal(cleartty_posix_termio_resize(io, 80u, 24u), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_resize(io, 101u, 37u), CLEARTTY_OK);
        cleartty_render_state_destroy(&state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 37u, 101u), CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_posix_termio_sync(io, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_true(matches(&state, 1u, "READY"));
        const uint8_t input[] = "xyz";
        check_equal(cleartty_posix_termio_enqueue_input(io, input, sizeof(input) - 1u), CLEARTTY_OK);
        check_equal(until_text(io, &state, 0u, "ALT"), CLEARTTY_OK);
        const uint8_t finish = '!';
        check_equal(cleartty_posix_termio_enqueue_input(io, &finish, 1u), CLEARTTY_OK);
        bool eof = false;
        for (unsigned turn = 0u; turn < 100u && !eof; ++turn) {
            cleartty_posix_termio_tick tick;
            check_equal(cleartty_posix_termio_pump(io, 50u, &tick), CLEARTTY_OK);
            eof = tick.eof;
        }
        check_true(eof);
        check_equal(cleartty_posix_termio_sync(io, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_true(matches(&state, 1u, "READY"));
        check_true(matches(&state, 2u, "DONE"));
        cleartty_posix_termio_tick tick = {.delay_ms = 99u};
        check_equal(cleartty_posix_termio_pump(io, 0u, &tick), CLEARTTY_CLOSED);
        check_equal(tick.delay_ms, 99u);
        uint32_t code;
        check_equal(cleartty_posix_termio_wait(io, &code), CLEARTTY_OK);
        check_equal(code, 23u);
        check_equal(cleartty_posix_termio_stop(io), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_poll_exit(io, &code), CLEARTTY_OK);
        check_equal(code, 23u);
    }

    it("rejects oversized input without publishing any prefix and observes a preposted wake") {
        check_equal(launch("hold", &io), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), CLEARTTY_OK);
        const uint8_t byte = 'x';
        check_equal(cleartty_posix_termio_enqueue_input(io, &byte, CLEARTTY_POSIX_TERMIO_QUEUE_BYTES),
            CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_posix_termio_wake(io), CLEARTTY_OK);
        cleartty_posix_termio_tick tick;
        check_equal(cleartty_posix_termio_pump(io, 4000u, &tick), CLEARTTY_OK);
        check_true(tick.woken);
        check_equal(tick.pending_input, (size_t)0u);
        check_equal(tick.written_bytes, (size_t)0u);
        check_false(tick.eof);
        uint32_t code = 99u;
        check_equal(cleartty_posix_termio_poll_exit(io, &code), CLEARTTY_TIMEOUT);
        check_equal(code, 99u);
        check_equal(cleartty_posix_termio_stop(io), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_stop(io), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_enqueue_input(io, &byte, 1u), CLEARTTY_CLOSED);
    }

    it("publishes input from a controller to a real separate I/O owner and child") {
        check_equal(launch("control-input", &io), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), CLEARTTY_OK);
        control_run run = {.io = io, .status = CLEARTTY_INVALID_STATE, .exit_status = CLEARTTY_INVALID_STATE};
        thrd_t thread;
        int created = thrd_create(&thread, drive_control_owner, &run);
        check_equal(created, thrd_success);
        if (created != thrd_success) return;
        const uint8_t input[] = "xyz";
        const cleartty_status posted = cleartty_posix_termio_enqueue_input(io, input, sizeof(input) - 1u);
        int result;
        if (thrd_join(thread, &result) != thrd_success) abort();
        check_equal(result, 0);
        check_equal(posted, CLEARTTY_OK);
        check_equal(run.status, CLEARTTY_OK);
        check_true(run.eof);
        check_equal(run.written, (size_t)3u);
        check_equal(run.exit_status, CLEARTTY_OK);
        check_equal(run.code, 23u);
        size_t copied;
        check_equal(cleartty_posix_termio_sync(io, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 1u, "CONTROLLER-OK"));
        check_equal(cleartty_posix_termio_enqueue_input(io, input, sizeof(input) - 1u), CLEARTTY_CLOSED);
    }

    it("fences input before publishing stop and lets only the I/O owner retire the child") {
        check_equal(launch("hold", &io), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), CLEARTTY_OK);
        control_run run = {.io = io, .status = CLEARTTY_INVALID_STATE, .exit_status = CLEARTTY_INVALID_STATE};
        thrd_t thread;
        int created = thrd_create(&thread, drive_control_owner, &run);
        check_equal(created, thrd_success);
        if (created != thrd_success) return;
        const cleartty_status posted = cleartty_posix_termio_request_stop(io);
        const uint8_t byte = 'x';
        const cleartty_status rejected = cleartty_posix_termio_enqueue_input(io, &byte, 1u);
        const cleartty_status repeated = cleartty_posix_termio_request_stop(io);
        int result;
        if (thrd_join(thread, &result) != thrd_success) abort();
        check_equal(result, 0);
        check_equal(posted, CLEARTTY_OK);
        check_equal(rejected, CLEARTTY_CLOSED);
        check_equal(repeated, CLEARTTY_OK);
        check_equal(run.status, CLEARTTY_CLOSED);
        check_true(run.closed_tick_unchanged);
        check_false(run.eof);
        check_equal(run.written, (size_t)0u);
        check_equal(run.exit_status, CLEARTTY_OK);
        check_equal(run.code, 128u + (uint32_t)SIGKILL);
        size_t copied;
        check_equal(cleartty_posix_termio_sync(io, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 0u, "PTY-READY"));
        check_equal(cleartty_posix_termio_stop(io), CLEARTTY_OK);
    }

    it("serializes an exact resize ACK and rejects pending or unconsumed replacement") {
        check_equal(launch("control-resize", &io), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), CLEARTTY_OK);
        uint64_t token = 0u, rejected = 99u;
        check_equal(cleartty_posix_termio_request_resize(io, 0u, 24u, &rejected), CLEARTTY_INVALID_ARGUMENT);
        check_equal(rejected, UINT64_C(99));
        check_equal(cleartty_posix_termio_request_resize(io, 80u, 24u, &token), CLEARTTY_OK);
        check_greater(token, UINT64_C(0));
        cleartty_status ack = CLEARTTY_IO_ERROR;
        check_equal(cleartty_posix_termio_take_resize(io, token, &ack), CLEARTTY_TIMEOUT);
        check_equal(ack, CLEARTTY_IO_ERROR);
        check_equal(cleartty_posix_termio_take_resize(io, token + 1u, &ack), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_posix_termio_request_resize(io, 101u, 37u, &rejected), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(rejected, UINT64_C(99));
        check_equal(cleartty_posix_termio_resize(io, 101u, 37u), CLEARTTY_INVALID_STATE);
        cleartty_posix_termio_tick tick;
        check_equal(cleartty_posix_termio_pump(io, UINT32_MAX, &tick), CLEARTTY_OK);
        check_false(tick.resized);
        check_equal(cleartty_posix_termio_request_resize(io, 101u, 37u, &rejected), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_posix_termio_take_resize(io, token, &ack), CLEARTTY_OK);
        check_equal(ack, CLEARTTY_OK);
        check_equal(cleartty_posix_termio_take_resize(io, token, &ack), CLEARTTY_INVALID_STATE);

        control_run run = {.io = io, .status = CLEARTTY_INVALID_STATE, .exit_status = CLEARTTY_INVALID_STATE};
        thrd_t thread;
        int created = thrd_create(&thread, drive_control_owner, &run);
        check_equal(created, thrd_success);
        if (created != thrd_success) return;
        uint64_t next = 0u;
        const cleartty_status posted = cleartty_posix_termio_request_resize(io, 101u, 37u, &next);
        if (posted != CLEARTTY_OK) (void)cleartty_posix_termio_request_stop(io);
        int result;
        if (thrd_join(thread, &result) != thrd_success) abort();
        check_equal(result, 0);
        check_equal(posted, CLEARTTY_OK);
        check_greater(next, token);
        check_equal(run.status, CLEARTTY_OK);
        check_true(run.eof);
        check_equal(run.resized, (size_t)1u);
        check_equal(run.exit_status, CLEARTTY_OK);
        check_equal(run.code, 23u);
        check_equal(cleartty_posix_termio_take_resize(io, token, &ack), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_posix_termio_take_resize(io, next, &ack), CLEARTTY_OK);
        check_equal(ack, CLEARTTY_OK);
        check_equal(cleartty_posix_termio_request_resize(io, 80u, 24u, &rejected), CLEARTTY_CLOSED);
        cleartty_render_state_destroy(&state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 37u, 101u), CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_posix_termio_sync(io, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 36u, "RESIZE-OK"));
    }

    it("cancels an untaken resize before stop without changing the retained grid") {
        check_equal(launch("hold", &io), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), CLEARTTY_OK);
        uint64_t token = 0u;
        check_equal(cleartty_posix_termio_request_resize(io, 101u, 37u, &token), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_request_stop(io), CLEARTTY_OK);
        cleartty_status ack = CLEARTTY_IO_ERROR;
        check_equal(cleartty_posix_termio_take_resize(io, token, &ack), CLEARTTY_OK);
        check_equal(ack, CLEARTTY_CLOSED);
        uint64_t rejected = 99u;
        check_equal(cleartty_posix_termio_request_resize(io, 80u, 24u, &rejected), CLEARTTY_CLOSED);
        check_equal(rejected, UINT64_C(99));
        cleartty_posix_termio_tick tick = {.delay_ms = 99u};
        check_equal(cleartty_posix_termio_pump(io, UINT32_MAX, &tick), CLEARTTY_CLOSED);
        check_equal(tick.delay_ms, 99u);
        size_t copied;
        check_equal(cleartty_posix_termio_sync(io, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 0u, "PTY-READY"));
        uint32_t code = 0u;
        check_equal(cleartty_posix_termio_poll_exit(io, &code), CLEARTTY_OK);
        check_equal(code, 128u + (uint32_t)SIGKILL);
    }

    it("returns a precommit allocation failure in the exact resize ACK and retains the old grid") {
        check_equal(launch_with(allocation_probe_allocator(&allocation), "hold", &io), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), CLEARTTY_OK);
        uint64_t token = 0u;
        check_equal(cleartty_posix_termio_request_resize(io, 101u, 37u, &token), CLEARTTY_OK);
        const size_t retained = allocation.used;
        allocation.fail_at = allocation.calls + 1u;
        cleartty_posix_termio_tick tick;
        check_equal(cleartty_posix_termio_pump(io, UINT32_MAX, &tick), CLEARTTY_OK);
        check_false(tick.resized);
        cleartty_status ack = CLEARTTY_OK;
        check_equal(cleartty_posix_termio_take_resize(io, token, &ack), CLEARTTY_OK);
        check_equal(ack, CLEARTTY_OUT_OF_MEMORY);
        check_equal(allocation.calls, allocation.fail_at);
        check_equal(allocation.used, retained);
        size_t copied;
        check_equal(cleartty_posix_termio_sync(io, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 0u, "PTY-READY"));
        const uint8_t byte = 'x';
        check_equal(cleartty_posix_termio_enqueue_input(io, &byte, 1u), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_stop(io), CLEARTTY_OK);
    }

    it("launches a real POSIX Session representation and reads actual restored history and metadata") {
        char *argv[] = {"cleartty-posix-child", "session-state", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const char directory_view[] = {'/', 'x'}; /* Deliberately not NUL-terminated. */
        cleartty_session_options options = {
            .cols = 80u, .rows = 24u, .cell_width = 9u, .cell_height = 17u,
            .directory = vstr_from_buf(directory_view, 1u), .history_rows = 0u,
            .transcript = vstr_from_cstr("ARCHIVE\n"),
            .cursor_style = CLEARTTY_CURSOR_STEADY_BAR, .colors = cleartty_terminal_colors_defaults(),
            .launch_kind = CLEARTTY_SESSION_LAUNCH_POSIX,
            .posix = {CLEARTTY_POSIX_PTY_CHILD, argv, envp}
        };
        options.colors.foreground = UINT32_C(0x102030ff);
        options.colors.background = UINT32_C(0x223344ff);
        check_equal(cleartty_session_options_validate(&options), CLEARTTY_OK);
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(), &options, &managed), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(worker_until_text(managed, &state, 0u, "SESSION-READY"), CLEARTTY_OK);
        check_equal(cleartty_render_state_cell(&state, 0u, 0u)->foreground, UINT32_C(0x102030ff));
        check_equal(state.background_color, UINT32_C(0x223344ff));
        check_equal(state.cursor_style, CLEARTTY_CURSOR_STEADY_BAR);
        cleartty_history_info history;
        check_equal(cleartty_termio_history_info(managed, &history), CLEARTTY_OK);
        check_equal(history.retained_rows, 1u);
        check_equal(history.capacity, 1u);
        check_equal(history.view_offset, 0u);
        char title[32] = "unchanged";
        size_t length = 99u;
        uint64_t generation = 99u;
        check_equal(cleartty_termio_copy_title(managed, title, 1u, &length, &generation), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(title, "unchanged");
        check_equal(length, sizeof("POSIX Session") - 1u);
        check_equal(generation, UINT64_C(1));
        check_equal(cleartty_termio_copy_title(managed, title, sizeof(title), &length, &generation), CLEARTTY_OK);
        check_equal(title, "POSIX Session");
        check_equal(generation, UINT64_C(1));
        cleartty_shell_directory directory;
        check_equal(cleartty_termio_directory(managed, &directory), CLEARTTY_OK);
        check_equal(directory.host, "localhost");
        check_equal(directory.path, "/session path");
        cleartty_progress progress;
        check_equal(cleartty_termio_progress(managed, &progress), CLEARTTY_OK);
        check_equal(progress.state, CLEARTTY_PROGRESS_NORMAL);
        check_equal(progress.percent, (uint8_t)42);
        cleartty_vt_input_modes modes;
        check_equal(cleartty_termio_input_modes(managed, &modes), CLEARTTY_OK);
        check_true(modes.bracketed_paste); check_true(modes.focus_events);
        uint32_t rows, cols, row, col;
        check_equal(cleartty_termio_dimensions(managed, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, 24u); check_equal(cols, 80u);
        check_equal(cleartty_termio_cursor(managed, &row, &col), CLEARTTY_OK);
        check_equal(row, 0u); check_equal(col, 13u);
        cleartty_posix_termio_notification before, after;
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &before), CLEARTTY_OK);
        const uint8_t attributes[] = {0u, 1u};
        check_equal(cleartty_termio_preedit(managed, vstr_from_cstr("ab"), attributes, 2u, 1u), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &after), CLEARTTY_OK);
        check_greater(after.sequence, before.sequence);
        check_false(after.finished);
        check_equal(cleartty_termio_ime_cursor(managed, &row, &col), CLEARTTY_OK);
        check_equal(row, 0u); check_equal(col, 14u);
        check_equal(cleartty_termio_cursor(managed, &row, &col), CLEARTTY_OK);
        check_equal(row, 0u); check_equal(col, 13u);
        size_t preedit_rows;
        check_equal(cleartty_termio_sync_render_state(managed, &state, &preedit_rows), CLEARTTY_OK);
        check_true(state.has_preedit);
        check_equal(state.cursor_col, 14u);
        check_equal(cleartty_render_state_cell(&state, 0u, 13u)->codepoint, (uint32_t)'a');
        check_equal(cleartty_render_state_cell(&state, 0u, 14u)->codepoint, (uint32_t)'b');
        check_equal(cleartty_termio_preedit(managed, vstr_from_cstr("ab"), attributes, 1u, 1u), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &before), CLEARTTY_TIMEOUT);
        check_equal(cleartty_termio_ime_cursor(managed, &row, &col), CLEARTTY_OK);
        check_equal(col, 14u);
        char viewport[4096], uri[CLEARTTY_LINK_MAX_BYTES + 1u] = "unchanged";
        check_equal(cleartty_termio_copy_text(managed, viewport, sizeof(viewport), &length), CLEARTTY_OK);
        check_true(strstr(viewport, "SESSION-READYab") == NULL);
        check_equal(cleartty_termio_scroll_view(managed, 1), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(managed, &state, &preedit_rows), CLEARTTY_OK);
        check_false(state.has_preedit); check_true(matches(&state, 0u, "ARCHIVE"));
        check_equal(cleartty_termio_scroll_view(managed, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(managed, &state, &preedit_rows), CLEARTTY_OK);
        check_true(state.has_preedit);
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &before), CLEARTTY_OK);
        check_equal(cleartty_termio_preedit(managed, (vstr){0}, NULL, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &after), CLEARTTY_OK);
        check_greater(after.sequence, before.sequence);
        check_equal(cleartty_termio_sync_render_state(managed, &state, &preedit_rows), CLEARTTY_OK);
        check_false(state.has_preedit);
        check_equal(cleartty_render_state_cell(&state, 0u, 13u)->codepoint, (uint32_t)' ');
        check_equal(state.cursor_col, 13u);
        check_equal(cleartty_termio_copy_text(managed, viewport, sizeof(viewport), &length), CLEARTTY_OK);
        check_equal(length, strlen(viewport));
        check_true(strstr(viewport, "SESSION-READY") != NULL);
        check_true(strstr(viewport, "LINK") != NULL);
        check_true(strstr(viewport, "https://example.org/plain") != NULL);
        size_t required = length;
        check_equal(cleartty_termio_copy_text(managed, uri, 1u, &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(length, required);
        check_equal(uri, "unchanged");
        check_equal(cleartty_termio_copy_hyperlink(managed, 3u, 0u, uri, 1u, &length, &generation), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(uri, "unchanged");
        check_equal(length, sizeof("https://example.org/osc") - 1u);
        uint64_t link_generation = generation;
        check_equal(cleartty_termio_copy_hyperlink(managed, 3u, 0u, uri, sizeof(uri), &length, &generation), CLEARTTY_OK);
        check_equal(uri, "https://example.org/osc");
        check_equal(generation, link_generation);
        check_equal(cleartty_termio_copy_hyperlink(managed, 4u, 8u, uri, sizeof(uri), &length, &generation), CLEARTTY_OK);
        check_equal(uri, "https://example.org/plain");
        check_equal(cleartty_termio_links_snapshot(managed, &links), CLEARTTY_OK);
        check_equal(links->count, (size_t)2u);
        check_equal(links->generation, link_generation);
        check_true(vstr_eq(links->targets[0].uri, vstr_from_cstr("https://example.org/osc")));
        check_true(vstr_eq(links->targets[1].uri, vstr_from_cstr("https://example.org/plain")));
        bool current = false;
        check_equal(cleartty_termio_link_current(managed, links, 0u, &current), CLEARTTY_OK);
        check_true(current);
        check_equal(cleartty_termio_link_current(managed, links, 1u, &current), CLEARTTY_OK);
        check_true(current);
        check_equal(cleartty_termio_link_current(managed, links, 2u, &current), CLEARTTY_INVALID_ARGUMENT);
        check_true(current);
        cleartty_selection selected;
        check_equal(cleartty_termio_selection_begin(managed, 3u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(managed, 3u, 0u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(managed, &selected), CLEARTTY_OK);
        check_false(selected.active);
        check_equal(cleartty_termio_selection_begin_unit(managed, 3u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_end(managed), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(managed, &selected), CLEARTTY_OK);
        check_true(selected.active);
        check_equal(selected.first_row, 3u); check_equal(selected.first_col, 0u);
        check_equal(selected.last_col, 3u);
        char selection_text[128] = "unchanged";
        check_equal(cleartty_termio_copy_for_clipboard(managed, selection_text, 1u, &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)4u); check_equal(selection_text, "unchanged");
        check_equal(cleartty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), CLEARTTY_OK);
        check_equal(selection_text, "LINK");
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_equal(cleartty_render_state_cell(&state, 3u, 0u)->foreground, options.colors.selection_foreground);
        check_equal(cleartty_render_state_cell(&state, 3u, 3u)->background, options.colors.selection_background);
        check_equal(cleartty_render_state_cell(&state, 3u, 4u)->background, options.colors.background);
        check_equal(cleartty_termio_scroll_view(managed, 1), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(managed, &selected), CLEARTTY_OK);
        check_true(selected.active); check_equal(selected.first_row, 4u);
        check_equal(cleartty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), CLEARTTY_OK);
        check_equal(selection_text, "LINK");
        check_equal(cleartty_termio_link_current(managed, links, 0u, &current), CLEARTTY_OK);
        check_false(current);
        check_equal(cleartty_termio_history_info(managed, &history), CLEARTTY_OK);
        check_equal(history.view_offset, 1u);
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 0u, "ARCHIVE"));
        check_equal(cleartty_render_state_cell(&state, 4u, 0u)->background, options.colors.selection_background);
        check_equal(cleartty_termio_scroll_view(managed, INT64_MIN), CLEARTTY_OK);
        check_equal(cleartty_termio_history_info(managed, &history), CLEARTTY_OK);
        check_equal(history.view_offset, 0u);
        bool cleared;
        check_equal(cleartty_termio_selection_clear(managed, &cleared), CLEARTTY_OK); check_true(cleared);
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_equal(cleartty_render_state_cell(&state, 3u, 0u)->foreground, options.colors.foreground);
        check_equal(cleartty_render_state_cell(&state, 3u, 0u)->background, options.colors.background);
        check_equal(cleartty_termio_selection_begin(managed, 3u, 3u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_drag(managed, 0, 3u, 0u, true, &cleared), CLEARTTY_OK);
        check_false(cleared);
        check_equal(cleartty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), CLEARTTY_OK);
        check_equal(selection_text, "LINK");
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(), managed, 1u, &archive), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(archive.bytes.data);
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(), managed, 4096u, &archive), CLEARTTY_OK);
        check_true(strstr(archive.bytes.data, "ARCHIVE\n") != NULL);
        check_true(strstr(archive.bytes.data, "SESSION-READY") != NULL);
        cleartty_owned_bytes_destroy(&archive);
        const uint8_t byte = 'x';
        check_equal(cleartty_termio_enqueue_paste(managed, &byte, CLEARTTY_POSIX_TERMIO_QUEUE_BYTES), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_termio_enqueue_paste(managed, (const uint8_t *)"xyz", 3u), CLEARTTY_OK);
        check_equal(worker_until_text(managed, &state, 1u, "PLAIN-READY"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(managed, &selected), CLEARTTY_OK);
        check_false(selected.active);
        check_equal(cleartty_termio_selection_begin(managed, 1u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(managed, 1u, 10u, true), CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), CLEARTTY_OK);
        check_equal(selection_text, "PLAIN-READY");
        check_equal(cleartty_termio_copy_hyperlink(managed, 3u, 0u, uri, sizeof(uri), &length, &generation), CLEARTTY_OK);
        check_equal(length, (size_t)0u);
        check_equal(uri, "");
        check_equal(cleartty_termio_link_current(managed, links, 0u, &current), CLEARTTY_OK);
        check_false(current);
        check_true(vstr_eq(links->targets[0].uri, vstr_from_cstr("https://example.org/osc")));
        check_equal(cleartty_termio_input_modes(managed, &modes), CLEARTTY_OK);
        check_false(modes.bracketed_paste);
        check_equal(cleartty_termio_enqueue_paste(managed, (const uint8_t *)"abc", 3u), CLEARTTY_OK);
        cleartty_status execution;
        uint32_t code;
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_exit(managed, &code), CLEARTTY_OK);
        check_equal(code, 23u);
        check_equal(cleartty_termio_copy_transcript(cleartty_heap_allocator(), managed, 4096u, &archive), CLEARTTY_OK);
        check_true(strstr(archive.bytes.data, "ARCHIVE\n") != NULL);
        check_true(strstr(archive.bytes.data, "SESSION-DONE") != NULL);
        check_equal(cleartty_termio_selection_get(managed, &selected), CLEARTTY_OK);
        check_true(selected.active); check_equal(selected.first_row, 1u);
        check_equal(cleartty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), CLEARTTY_OK);
        check_equal(selection_text, "PLAIN-READY");
        check_equal(cleartty_termio_copy_text(managed, viewport, sizeof(viewport), &length), CLEARTTY_OK);
        check_true(strstr(viewport, "SESSION-DONE") != NULL);
        check_equal(cleartty_termio_copy_hyperlink(managed, 4u, 8u, uri, sizeof(uri), &length, &generation), CLEARTTY_OK);
        check_equal(uri, "https://example.org/plain");
        check_equal(cleartty_termio_copy_title(managed, title, sizeof(title), &length, &generation), CLEARTTY_OK);
        check_equal(title, "POSIX Session");
        check_equal(cleartty_termio_enqueue_paste(managed, &byte, 1u), CLEARTTY_CLOSED);
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &before), CLEARTTY_OK);
        check_true(before.finished);
        check_equal(cleartty_termio_preedit(managed, vstr_from_cstr("ab"), attributes, 2u, 1u), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &after), CLEARTTY_OK);
        check_true(after.finished); check_greater(after.sequence, before.sequence);
        check_equal(cleartty_termio_sync_render_state(managed, &state, &preedit_rows), CLEARTTY_OK);
        check_true(state.has_preedit);
        check_equal(cleartty_termio_preedit(managed, (vstr){0}, NULL, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(managed, &state, &preedit_rows), CLEARTTY_OK);
        check_false(state.has_preedit);
    }

    it("rejects conflicting native launch or unimplemented host capabilities before allocating a worker") {
        char *argv[] = {"cleartty-posix-child", "hold", "/", NULL};
        char *envp[] = {NULL};
        cleartty_session_options options = {
            .cols = 80u, .rows = 24u, .cell_width = 8u, .cell_height = 16u,
            .cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE, .colors = cleartty_terminal_colors_defaults(),
            .launch_kind = CLEARTTY_SESSION_LAUNCH_POSIX, .posix = {CLEARTTY_POSIX_PTY_CHILD, argv, envp}
        };
        stl_allocator selected = allocation_probe_allocator(&allocation);
        check_equal(cleartty_session_options_validate(&options), CLEARTTY_OK);
        options.command_line = vstr_from_cstr("cmd.exe");
        check_equal(cleartty_termio_launch(selected, &options, &managed), CLEARTTY_INVALID_ARGUMENT);
        options.command_line = (vstr){0};
        options.directory = vstr_from_cstr("relative");
        check_equal(cleartty_termio_launch(selected, &options, &managed), CLEARTTY_INVALID_ARGUMENT);
        const char embedded_nul[] = {'/', '\0', 'x'};
        options.directory = vstr_from_buf(embedded_nul, sizeof(embedded_nul));
        check_equal(cleartty_session_options_validate(&options), CLEARTTY_INVALID_ARGUMENT);
        options.directory = (vstr){0};
        options.posix.envp = NULL;
        check_equal(cleartty_termio_launch(selected, &options, &managed), CLEARTTY_INVALID_ARGUMENT);
        options.posix.envp = envp;
        options.clipboard_permissions = CLEARTTY_OSC52_READ;
        check_equal(cleartty_posix_termio_launch(selected, &options, &io), CLEARTTY_INVALID_STATE);
        options.clipboard_permissions = 4u;
        check_equal(cleartty_termio_launch(selected, &options, &managed), CLEARTTY_INVALID_ARGUMENT);
        options.clipboard_permissions = 0u;
        options.keyboard_protocol = true;
        check_equal(cleartty_posix_termio_launch(selected, &options, &io), CLEARTTY_INVALID_STATE);
        options.keyboard_protocol = false;
        options.notifications.desktop = true;
        check_equal(cleartty_posix_termio_launch(selected, &options, &io), CLEARTTY_INVALID_STATE);
        options.notifications.command_finished = (cleartty_notification_mode)99;
        check_equal(cleartty_termio_launch(selected, &options, &managed), CLEARTTY_INVALID_ARGUMENT);
        options.notifications = (cleartty_notification_policy){0};
        options.launch_kind = CLEARTTY_SESSION_LAUNCH_WIN32;
        options.posix = (cleartty_session_posix_launch){0};
        options.command_line = vstr_from_cstr("cmd.exe");
        check_equal(cleartty_session_options_validate(&options), CLEARTTY_OK);
        check_equal(cleartty_termio_launch(selected, &options, &managed), CLEARTTY_INVALID_ARGUMENT);
        check_null(managed);
        check_equal(allocation.calls, (size_t)0u);
    }

    it("navigates real POSIX shell output and retains bounded regex captures across natural exit") {
        check_equal(launch_worker(cleartty_heap_allocator(), "navigation", &managed), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(worker_until_text(managed, &state, 4u, "$ NAV-READY"), CLEARTTY_OK);
        cleartty_search_match match;
        char text[128];
        size_t length;
        check_equal(cleartty_termio_find(managed, vstr_from_cstr("out-one"), false, true, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, 1u);
        check_equal(cleartty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "out-one");
        check_equal(cleartty_termio_find(managed, vstr_from_cstr("absent"), false, true, &match), CLEARTTY_OK);
        check_false(match.found);
        check_equal(cleartty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "out-one");
        check_equal(cleartty_termio_find_regex(managed, vstr_from_cstr("out-(one|two)"), false, true, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, 1u);
        check_equal(cleartty_termio_find_regex(managed, vstr_from_cstr("out-(one|two)"), false, false, &match), CLEARTTY_OK);
        check_true(match.found); check_equal(match.row, 3u);
        cleartty_browse_state browse;
        check_equal(cleartty_termio_browse(managed, &(cleartty_browse_request){.operation=CLEARTTY_BROWSE_ENTER}, &browse), CLEARTTY_OK);
        check_true(browse.cursor.active);
        check_equal(cleartty_termio_browse(managed, &(cleartty_browse_request){.operation=CLEARTTY_BROWSE_SEEK,.point={1u,0u}}, &browse), CLEARTTY_OK);
        check_equal(cleartty_termio_browse(managed, &(cleartty_browse_request){.operation=CLEARTTY_BROWSE_SELECT,.unit=CLEARTTY_SELECT_CHARACTER}, &browse), CLEARTTY_OK);
        check_true(browse.selecting);
        check_equal(cleartty_termio_browse(managed, &(cleartty_browse_request){.operation=CLEARTTY_BROWSE_MOVE,.motion=CLEARTTY_TEXT_RIGHT,.count=6u}, &browse), CLEARTTY_OK);
        check_equal(browse.cursor.point.col, 6u);
        check_equal(cleartty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "out-one");
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_equal(state.cursor_row, 1u); check_equal(state.cursor_col, 6u);
        uint32_t native_row, native_col;
        check_equal(cleartty_termio_cursor(managed, &native_row, &native_col), CLEARTTY_OK);
        check_equal(native_row, 4u); check_equal(native_col, 11u);
        check_equal(cleartty_termio_browse(managed, &(cleartty_browse_request){.operation=CLEARTTY_BROWSE_LEAVE}, &browse), CLEARTTY_OK);
        check_false(browse.cursor.active); check_false(browse.selecting);
        bool changed;
        check_equal(cleartty_termio_shell_action(managed, true, true, &changed), CLEARTTY_OK); check_true(changed);
        check_equal(cleartty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "out-two");
        check_equal(cleartty_termio_shell_action(managed, true, true, &changed), CLEARTTY_OK); check_true(changed);
        check_equal(cleartty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, "out-one");

        const uint32_t pattern[] = {'o','u','t','-','(','o','n','e','|','t','w','o',')'};
        regex_capture = (cleartty_regex_capture_request){.pattern=pattern,.length=sizeof(pattern)/sizeof(pattern[0]),
            .limits={8u,65536u,4096u,1024u*1024u}};
        check_equal(cleartty_termio_regex_capture(managed, &regex_capture), CLEARTTY_OK);
        check_equal(regex_capture.namespace_id, UINT64_C(1));
        check_equal(cleartty_regex_snapshot_count(regex_capture.snapshot), (size_t)2u);
        const cleartty_regex_target *target;
        check_equal(cleartty_regex_snapshot_at(regex_capture.snapshot, 0u, &target), CLEARTTY_OK);
        check_true(vstr_eq(target->text[1], vstr_from_cstr("one")));
        cleartty_regex_current_request current = {.snapshot=regex_capture.snapshot,.namespace_id=regex_capture.namespace_id};
        check_equal(cleartty_termio_regex_current(managed, &current), CLEARTTY_OK); check_true(current.state.current);
        const uint8_t finish = '!';
        check_equal(cleartty_termio_enqueue_input(managed, &finish, 1u), CLEARTTY_OK);
        cleartty_status execution;
        uint32_t code;
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK); check_equal(execution, CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_exit(managed, &code), CLEARTTY_OK); check_equal(code, 23u);
        check_equal(cleartty_termio_regex_current(managed, &current), CLEARTTY_OK); check_false(current.state.current);
        current.index = 1u;
        check_equal(cleartty_termio_regex_current(managed, &current), CLEARTTY_OK); check_true(current.state.current);
        check_true(vstr_eq(target->text[1], vstr_from_cstr("one")));
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 1u, "REPLACED")); check_true(matches(&state, 5u, "NAV-DONE"));
    }

    it("managed worker handles real VT reply, synchronous snapshots and resize, then joins natural EOF") {
        check_equal(launch_worker(allocation_probe_allocator(&allocation), "terminal", &managed), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(worker_until_text(managed, &state, 1u, "READY"), CLEARTTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_equal(cleartty_render_state_cell(&state, 0u, 0u)->foreground, UINT32_C(0x0a141eff));
        cleartty_status execution = CLEARTTY_IO_ERROR;
        check_equal(cleartty_posix_termio_worker_poll(managed, &execution), CLEARTTY_TIMEOUT);
        check_equal(execution, CLEARTTY_IO_ERROR);
        uint32_t code = 99u;
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_TIMEOUT);
        check_equal(code, 99u);
        uint64_t sequence = 99u;
        check_equal(cleartty_posix_termio_worker_wait_activity(managed, UINT64_MAX, &sequence), CLEARTTY_INVALID_ARGUMENT);
        check_equal(sequence, UINT64_C(99));
        cleartty_selection selected;
        check_equal(cleartty_termio_selection_begin_unit(managed, 1u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_end(managed), CLEARTTY_OK);
        const uint32_t pattern[] = {'R','E','A','D','Y'};
        regex_capture = (cleartty_regex_capture_request){.pattern=pattern,.length=5u,
            .limits={8u,65536u,4096u,1024u*1024u}};
        check_equal(cleartty_termio_regex_capture(managed, &regex_capture), CLEARTTY_OK);
        check_equal(cleartty_regex_snapshot_count(regex_capture.snapshot), (size_t)1u);
        cleartty_regex_current_request current = {.snapshot=regex_capture.snapshot,.namespace_id=regex_capture.namespace_id};
        check_equal(cleartty_termio_regex_current(managed, &current), CLEARTTY_OK); check_true(current.state.current);
        check_equal(cleartty_termio_resize(managed, 80u, 24u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(managed, &selected), CLEARTTY_OK); check_true(selected.active);
        check_equal(cleartty_termio_regex_current(managed, &current), CLEARTTY_OK); check_true(current.state.current);
        check_equal(cleartty_termio_resize(managed, 101u, 37u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(managed, &selected), CLEARTTY_OK); check_false(selected.active);
        check_equal(cleartty_termio_regex_current(managed, &current), CLEARTTY_OK); check_false(current.state.current);
        cleartty_render_state_destroy(&state);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 37u, 101u), CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_true(matches(&state, 1u, "READY"));
        check_equal(cleartty_termio_selection_begin_unit(managed, 1u, 1u, CLEARTTY_SELECT_WORD), CLEARTTY_OK);
        const uint8_t input[] = "xyz";
        check_equal(cleartty_termio_enqueue_input(managed, input, sizeof(input) - 1u), CLEARTTY_OK);
        check_equal(worker_until_text(managed, &state, 0u, "ALT"), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(managed, &selected), CLEARTTY_OK); check_false(selected.active);
        bool dragging = true;
        check_equal(cleartty_termio_selection_drag(managed, 0, 0u, 0u, false, &dragging), CLEARTTY_OK);
        check_false(dragging);
        const uint8_t finish = '!';
        check_equal(cleartty_termio_enqueue_input(managed, &finish, 1u), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_poll(managed, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_exit(managed, &code), CLEARTTY_OK);
        check_equal(code, 23u);
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_true(matches(&state, 1u, "READY"));
        check_true(matches(&state, 2u, "DONE"));
        check_equal(cleartty_termio_resize(managed, 80u, 24u), CLEARTTY_CLOSED);
        check_equal(cleartty_termio_enqueue_input(managed, &finish, 1u), CLEARTTY_CLOSED);
        check_equal(cleartty_termio_stop(managed), CLEARTTY_OK);
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_OK);
        check_equal(code, 23u);
    }

    for (unsigned eof_first = 0u; eof_first < 2u; ++eof_first) {
    it("observes root exit without consuming it, independently of EOF, eof_first=%u", eof_first) {
        check_equal(launch_worker(cleartty_heap_allocator(), eof_first ? "eof-before-exit" : "exit-observe", &managed), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(worker_until_text(managed, &state, 2u, "EXIT-READY"), CLEARTTY_OK);
        char text[512];
        size_t length;
        check_equal(cleartty_termio_copy_text(managed, text, sizeof(text), &length), CLEARTTY_OK);
        const char *marker = strstr(text, "ROOT-PID:");
        check_not_null(marker);
        long pid_value = 0;
        check_equal(marker != NULL ? sscanf(marker, "ROOT-PID:%ld", &pid_value) : 0, 1);
        const pid_t child = (pid_t)pid_value;
        check_greater(child, (pid_t)0);
        check_equal((long)child, pid_value);
        if (child <= 0 || (long)child != pid_value) return;
        uint32_t code = 99u;
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_TIMEOUT);
        check_equal(code, 99u);
        const uint8_t finish = '!';
        check_equal(cleartty_termio_enqueue_input(managed, &finish, 1u), CLEARTTY_OK);
        cleartty_status execution;
        if (eof_first) {
            /* All slave FDs are closed, but the exact root is held in sigwait.
             * EOF completion must not be reported as root exit or kill it. */
            check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
            check_equal(execution, CLEARTTY_OK);
            check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_TIMEOUT);
            check_equal(code, 99u);
            check_equal(kill(child, SIGUSR1), 0);
        }
        /* Test-side non-consuming wait is a causal barrier only: never reap.
         * The production worker owns all observation/reap transitions. */
        siginfo_t info = {0};
        int observed;
        do { observed = waitid(P_PID, (id_t)child, &info, WEXITED | WNOWAIT); }
        while (observed < 0 && errno == EINTR);
        check_equal(observed, 0);
        check_equal(info.si_pid, child); check_equal(info.si_code, CLD_EXITED);
        check_equal(info.si_status, 23);
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_OK); check_equal(code, 23u);
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_OK); check_equal(code, 23u);
        info = (siginfo_t){0};
        do { observed = waitid(P_PID, (id_t)child, &info, WEXITED | WNOHANG | WNOWAIT); }
        while (observed < 0 && errno == EINTR);
        check_equal(observed, 0); check_equal(info.si_pid, child);
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 3u, "EXIT-FINAL"));
        check_equal(cleartty_posix_termio_worker_wait_exit(managed, &code), CLEARTTY_OK); check_equal(code, 23u);
        info = (siginfo_t){0};
        do { observed = waitid(P_PID, (id_t)child, &info, WEXITED | WNOHANG | WNOWAIT); }
        while (observed < 0 && errno == EINTR);
        const int wait_error = errno;
        check_equal(observed, -1); check_equal(wait_error, ECHILD);
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_OK); check_equal(code, 23u);
        check_equal(cleartty_termio_stop(managed), CLEARTTY_OK);
    }
    }

    it("managed stop wakes and joins a real held child without discarding the final Screen") {
        check_equal(launch_worker(allocation_probe_allocator(&allocation), "hold", &managed), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(worker_until_text(managed, &state, 0u, "PTY-READY"), CLEARTTY_OK);
        check_equal(cleartty_termio_stop(managed), CLEARTTY_OK);
        check_equal(cleartty_termio_stop(managed), CLEARTTY_OK);
        cleartty_status execution = CLEARTTY_IO_ERROR;
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_OK);
        uint32_t code = 0u;
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_OK);
        check_equal(code, 128u + (uint32_t)SIGKILL);
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_true(matches(&state, 0u, "PTY-READY"));
        uint64_t sequence = 0u;
        check_equal(cleartty_posix_termio_worker_wait_activity(managed, 0u, &sequence), CLEARTTY_OK);
        check_greater(sequence, UINT64_C(0));
        uint64_t unchanged = 99u;
        check_equal(cleartty_posix_termio_worker_wait_activity(managed, sequence, &unchanged), CLEARTTY_CLOSED);
        check_equal(unchanged, UINT64_C(99));
    }

    it("selects independent native worker descriptors and consumes coalesced activity and completion") {
        /* Real independent terminal owners. The GUI borrows read descriptors
         * only for polling; all notification bytes are consumed by the service. */
        check_equal(launch_worker(cleartty_heap_allocator(), "control-input", &managed), CLEARTTY_OK);
        check_equal(launch_worker(cleartty_heap_allocator(), "control-input", &other), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &other_state, 24u, 80u), CLEARTTY_OK);
        int a_fd = -1, b_fd = -1;
        check_equal(cleartty_posix_termio_worker_activity_fd(managed, &a_fd), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_activity_fd(other, &b_fd), CLEARTTY_OK);
        check_greater(a_fd, 2); check_greater(b_fd, 2);
        check_true(a_fd != b_fd);
        const int a_flags = fcntl(a_fd, F_GETFD), b_flags = fcntl(b_fd, F_GETFD);
        const int a_mode = fcntl(a_fd, F_GETFL), b_mode = fcntl(b_fd, F_GETFL);
        check_true(a_flags >= 0 && (a_flags & FD_CLOEXEC) != 0);
        check_true(b_flags >= 0 && (b_flags & FD_CLOEXEC) != 0);
        check_true(a_mode >= 0 && (a_mode & O_NONBLOCK) != 0);
        check_true(b_mode >= 0 && (b_mode & O_NONBLOCK) != 0);
        check_equal(worker_until_text(managed, &state, 0u, "PTY-READY"), CLEARTTY_OK);
        check_equal(worker_until_text(other, &other_state, 0u, "PTY-READY"), CLEARTTY_OK);

        struct pollfd fds[2] = {{.fd = a_fd, .events = POLLIN},
                                {.fd = b_fd, .events = POLLIN}};
        check_equal(poll(fds, 2u, 0), 2);
        cleartty_posix_termio_notification a_event, b_event;
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &a_event), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_notification(other, 0u, &b_event), CLEARTTY_OK);
        check_false(a_event.finished); check_false(b_event.finished);
        check_greater(a_event.sequence, UINT64_C(0));
        check_greater(b_event.sequence, UINT64_C(0));
        const uint64_t a_initial = a_event.sequence, b_initial = b_event.sequence;
        check_equal(poll(fds, 2u, 0), 0);
        a_event.sequence = 99u;
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 15u, &a_event), CLEARTTY_TIMEOUT);
        check_equal(a_event.sequence, UINT64_C(99));
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &a_event), CLEARTTY_TIMEOUT);

        const uint8_t input[] = "xyz";
        check_equal(cleartty_termio_enqueue_input(other, input, sizeof(input) - 1u), CLEARTTY_OK);
        int ready;
        do { ready = poll(fds, 2u, 4000); } while (ready < 0 && errno == EINTR);
        check_equal(ready, 1);
        check_equal(fds[0].revents, (short)0);
        check_true((fds[1].revents & POLLIN) != 0);
        cleartty_status execution = CLEARTTY_IO_ERROR;
        check_equal(cleartty_posix_termio_worker_join(other, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_OK);
        /* Output plus worker completion coalesced into one pending event. */
        check_equal(cleartty_posix_termio_worker_wait_notification(other, 0u, &b_event), CLEARTTY_OK);
        check_true(b_event.finished);
        check_equal(b_event.execution, CLEARTTY_OK);
        check_greater(b_event.sequence, b_initial);
        check_equal(cleartty_termio_sync_render_state(other, &other_state, &copied), CLEARTTY_OK);
        check_true(matches(&other_state, 1u, "CONTROLLER-OK"));
        uint32_t code;
        check_equal(cleartty_posix_termio_worker_wait_exit(other, &code), CLEARTTY_OK);
        check_equal(code, 23u);
        check_equal(cleartty_posix_termio_worker_wait_notification(other, UINT32_MAX, &b_event), CLEARTTY_CLOSED);
        check_equal(poll(fds, 2u, 0), 0);
        int retained = -1;
        check_equal(cleartty_posix_termio_worker_activity_fd(other, &retained), CLEARTTY_OK);
        check_equal(retained, b_fd);

        /* Stopping an idle worker publishes terminal readiness even with no
         * newer activity sequence. Join does not invalidate the descriptor. */
        check_equal(cleartty_termio_stop(managed), CLEARTTY_OK);
        check_equal(poll(fds, 2u, 0), 1);
        check_true((fds[0].revents & POLLIN) != 0);
        check_equal(fds[1].revents, (short)0);
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &a_event), CLEARTTY_OK);
        check_true(a_event.finished);
        check_equal(a_event.execution, CLEARTTY_OK);
        check_equal(a_event.sequence, a_initial);
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_OK);
        check_equal(code, 128u + (uint32_t)SIGKILL);
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, UINT32_MAX, &a_event), CLEARTTY_CLOSED);
        check_equal(poll(fds, 2u, 0), 0);

        /* Deregister our local poll array before retiring the borrowed FD. */
        fds[0].fd = fds[1].fd = -1;
        cleartty_termio_destroy(other); other = NULL;
        const int b_retired = fcntl(b_fd, F_GETFD), b_errno = errno;
        check_equal(b_retired, -1);
        check_equal(b_errno, EBADF);
        cleartty_termio_destroy(managed); managed = NULL;
        const int a_retired = fcntl(a_fd, F_GETFD), a_errno = errno;
        check_equal(a_retired, -1);
        check_equal(a_errno, EBADF);
    }

    it("composes real independent POSIX terminals through the shared RenderSource and RenderScene") {
        check_equal(launch_worker(cleartty_heap_allocator(), "control-resize", &managed), CLEARTTY_OK);
        check_equal(launch_worker(cleartty_heap_allocator(), "render-source", &other), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &other_state, 24u, 80u), CLEARTTY_OK);
        check_equal(worker_until_text(managed, &state, 0u, "PTY-READY"), CLEARTTY_OK);
        check_equal(worker_until_text(other, &other_state, 1u, "SCENE-READY"), CLEARTTY_OK);
        /* Transfer the sole damage-consumer role to the shared scene. */
        cleartty_render_state_destroy(&state);
        cleartty_render_state_destroy(&other_state);
        cleartty_render_source_backend source = cleartty_native_render_source_backend(&scene);
        check_true(cleartty_render_source_backend_valid(&source));
        uint32_t rows = 0u, cols = 0u;
        check_equal(cleartty_render_source_backend_dimensions(&source, managed, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, 24u); check_equal(cols, 80u);
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &scene, source, managed), CLEARTTY_OK);
        const cleartty_render_layout layout = {.cols = 182u, .rows = 37u, .count = 2u, .focused = 1u,
            .panes = {{managed, 0u, 0u, 101u, 37u}, {other, 102u, 0u, 80u, 24u}}};
        check_equal(cleartty_render_scene_set_layout(&scene, &layout), CLEARTTY_OK);
        /* Only the actual native 101x37 resize lets the first child exit 23. */
        cleartty_status execution;
        uint32_t code;
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_exit(managed, &code), CLEARTTY_OK);
        check_equal(code, 23u);
        check_equal(cleartty_render_source_backend_dimensions(&source, managed, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, 37u); check_equal(cols, 101u);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 37u, 182u), CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_render_scene_sync(&scene, &state, 9u, 17u, &copied), CLEARTTY_OK);
        check_true(matches(&state, 36u, "RESIZE-OK"));
        check_equal(cleartty_render_state_cell(&state, 0u, 102u)->codepoint, (uint32_t)'B');
        check_equal(cleartty_render_state_cell(&state, 0u, 103u)->codepoint, (uint32_t)'C');
        check_equal(cleartty_render_state_cell(&state, 0u, 102u)->foreground, UINT32_C(0x00ff00ff));
        check_equal(state.background_color, UINT32_C(0x778899ff));
        check_equal(state.cursor_color, UINT32_C(0xaabbccff));
        check_true(state.background_override); check_true(state.cursor_override);
        cleartty_terminal_colors theme = cleartty_terminal_colors_defaults();
        theme.foreground = UINT32_C(0x102030ff);
        theme.background = UINT32_C(0x223344ff);
        theme.cursor = UINT32_C(0x556677ff);
        theme.palette.color1 = UINT32_C(0xff0000ff);
        check_equal(cleartty_render_source_backend_rebase_colors(&source, other, &theme), CLEARTTY_OK);
        cleartty_render_state_mark_clean(&state);
        check_equal(cleartty_render_scene_sync(&scene, &state, 9u, 17u, &copied), CLEARTTY_OK);
        check_greater(copied, (size_t)0u);
        check_equal(cleartty_render_state_cell(&state, 0u, 102u)->foreground, UINT32_C(0x00ff00ff));
        check_equal(cleartty_render_state_cell(&state, 0u, 103u)->foreground, UINT32_C(0x102030ff));
        check_equal(state.background_color, UINT32_C(0x778899ff));
        check_equal(state.cursor_color, UINT32_C(0xaabbccff));
        check_equal(cleartty_render_source_backend_cell_metrics(&source, other, 0u, 17u), CLEARTTY_INVALID_ARGUMENT);
        cleartty_render_state_mark_clean(&state);
        check_equal(cleartty_render_scene_sync(&scene, &state, 9u, 17u, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)0u);

        /* Start actual mode2026 through the peer, then explicitly release it
         * through the source facet. Wait on native activity, not a sleep.
         * The finite hold may also expire normally; the visible content and
         * peer-verified DSR are required regardless of scheduling. */
        cleartty_posix_termio_notification event;
        while (cleartty_posix_termio_worker_wait_notification(other, 0u, &event) == CLEARTTY_OK) {
            check_false(event.finished);
        }
        const uint8_t hold = 'h';
        check_equal(cleartty_termio_enqueue_input(other, &hold, 1u), CLEARTTY_OK);
        bool visible = false;
        for (unsigned turn = 0u; turn < 8u && !visible; ++turn) {
            check_equal(cleartty_posix_termio_worker_wait_notification(other, 4000u, &event), CLEARTTY_OK);
            check_false(event.finished);
            check_equal(cleartty_render_source_backend_end_synchronized_output(&source, other), CLEARTTY_OK);
            cleartty_render_state_mark_clean(&state);
            check_equal(cleartty_render_scene_sync(&scene, &state, 9u, 17u, &copied), CLEARTTY_OK);
            const cleartty_cell *cell = cleartty_render_state_cell(&state, 2u, 102u);
            visible = cell != NULL && cell->codepoint == (uint32_t)'H' &&
                cleartty_render_state_cell(&state, 2u, 103u)->codepoint == (uint32_t)'E' &&
                cleartty_render_state_cell(&state, 2u, 104u)->codepoint == (uint32_t)'L' &&
                cleartty_render_state_cell(&state, 2u, 105u)->codepoint == (uint32_t)'D';
        }
        check_true(visible);
        const uint8_t finish = '!';
        check_equal(cleartty_termio_enqueue_input(other, &finish, 1u), CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_join(other, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_exit(other, &code), CLEARTTY_OK);
        check_equal(code, 23u);
        check_equal(cleartty_render_scene_sync(&scene, &state, 9u, 17u, &copied), CLEARTTY_OK);
        check_equal(cleartty_render_state_cell(&state, 2u, 102u)->codepoint, (uint32_t)'H');
    }

    it("native notification wait publishes a real worker failure, not a false clean exit") {
        check_equal(launch_worker(cleartty_heap_allocator(), "invalid-vt-hold", &managed), CLEARTTY_OK);
        cleartty_status execution = CLEARTTY_OK;
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_INVALID_DATA);
        cleartty_posix_termio_notification event;
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, UINT32_MAX, &event), CLEARTTY_OK);
        check_true(event.finished);
        check_equal(event.execution, CLEARTTY_INVALID_DATA);
        event.sequence = 99u;
        check_equal(cleartty_posix_termio_worker_wait_notification(managed, 0u, &event), CLEARTTY_CLOSED);
        check_equal(event.sequence, UINT64_C(99));
        check_equal(cleartty_termio_stop(managed), CLEARTTY_OK);
    }

    it("managed execution failure is independent of successful child retirement and join") {
        check_equal(launch_worker(allocation_probe_allocator(&allocation), "invalid-vt-hold", &managed), CLEARTTY_OK);
        cleartty_status execution = CLEARTTY_OK;
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_INVALID_DATA);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u), CLEARTTY_OK);
        size_t copied = 99u;
        check_equal(cleartty_termio_sync_render_state(managed, &state, &copied), CLEARTTY_INVALID_DATA);
        check_equal(copied, (size_t)99u);
        char text[16] = "unchanged";
        size_t length = 99u;
        uint64_t generation = 99u;
        check_equal(cleartty_termio_copy_text(managed, text, sizeof(text), &length), CLEARTTY_INVALID_DATA);
        check_equal(text, "unchanged");
        check_equal(length, (size_t)99u);
        check_equal(cleartty_termio_copy_hyperlink(managed, 0u, 0u, text, sizeof(text), &length, &generation), CLEARTTY_INVALID_DATA);
        check_equal(text, "unchanged");
        check_equal(length, (size_t)99u);
        check_equal(generation, UINT64_C(99));
        check_equal(cleartty_termio_links_snapshot(managed, &links), CLEARTTY_INVALID_DATA);
        check_null(links);
        uint64_t sequence = 99u;
        check_equal(cleartty_posix_termio_worker_wait_activity(managed, 0u, &sequence), CLEARTTY_INVALID_DATA);
        check_equal(sequence, UINT64_C(99));
        const uint8_t byte = 'x';
        check_equal(cleartty_termio_enqueue_input(managed, &byte, 1u), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_termio_resize(managed, 101u, 37u), CLEARTTY_INVALID_DATA);
        uint32_t code = 99u;
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_TIMEOUT);
        check_equal(code, 99u);
        check_equal(cleartty_termio_stop(managed), CLEARTTY_OK);
        check_equal(cleartty_termio_poll_exit(managed, &code), CLEARTTY_OK);
        check_equal(code, 128u + (uint32_t)SIGKILL);
        check_equal(cleartty_posix_termio_worker_join(managed, &execution), CLEARTTY_OK);
        check_equal(execution, CLEARTTY_INVALID_DATA);
    }

    for (size_t fail_at = 1u; fail_at <= 2u; ++fail_at) {
    it("managed launch refuses selected allocator failure before publishing a worker allocation=%zu", fail_at) {
        /* The second selected allocation fails after native notification
         * descriptors are constructed, before a child is published. */
        allocation.fail_at = fail_at;
        check_equal(launch_worker(allocation_probe_allocator(&allocation), "hold", &managed), CLEARTTY_OUT_OF_MEMORY);
        check_null(managed);
        check_equal(allocation.calls, fail_at);
        check_equal(allocation.used, (size_t)0u);
    }
    }

    for (unsigned live = 1u; live <= 2u; ++live) {
    it("fences the first real parser failure without replaying the native bytes live_child=%u", (unsigned)(live == 1u)) {
        trace_retirement = true;
        const char *mode = live == 1u ? "invalid-vt-hold" : "invalid-vt";
        fprintf(stderr, "TermIO malformed-VT mode=%s: launch\n", mode);
        /* The child mode is a read-only string borrowed during exec. */
        cleartty_status status = launch(live == 1u ? "invalid-vt-hold" : "invalid-vt", &io);
        fprintf(stderr, "TermIO malformed-VT: launch status=%d\n", (int)status);
        check_equal(status, CLEARTTY_OK);
        status = cleartty_render_state_init(cleartty_heap_allocator(), &state, 24u, 80u);
        fprintf(stderr, "TermIO malformed-VT: snapshot init status=%d\n", (int)status);
        check_equal(status, CLEARTTY_OK);
        for (unsigned turn = 0u; turn < 100u && status == CLEARTTY_OK; ++turn) {
            cleartty_posix_termio_tick tick;
            status = cleartty_posix_termio_pump(io, 50u, &tick);
        }
        fprintf(stderr, "TermIO malformed-VT: first pump terminal status=%d\n", (int)status);
        check_equal(status, CLEARTTY_INVALID_DATA);
        size_t copied = 99u;
        status = cleartty_posix_termio_sync(io, &state, &copied);
        fprintf(stderr, "TermIO malformed-VT: fenced sync status=%d\n", (int)status);
        check_equal(status, CLEARTTY_INVALID_DATA);
        check_equal(copied, (size_t)99u);
        cleartty_posix_termio_tick tick = {.delay_ms = 99u};
        status = cleartty_posix_termio_pump(io, 0u, &tick);
        fprintf(stderr, "TermIO malformed-VT: fenced pump status=%d\n", (int)status);
        check_equal(status, CLEARTTY_INVALID_DATA);
        check_equal(tick.delay_ms, 99u);
        const uint8_t byte = 'x';
        check_equal(cleartty_posix_termio_enqueue_input(io, &byte, 1u), CLEARTTY_INVALID_DATA);
        check_equal(cleartty_posix_termio_request_stop(io), CLEARTTY_INVALID_DATA);
        uint64_t token = 99u;
        check_equal(cleartty_posix_termio_request_resize(io, 101u, 37u, &token), CLEARTTY_INVALID_DATA);
        check_equal(token, UINT64_C(99));
        if (live == 1u) {
            uint32_t code = 99u;
            check_equal(cleartty_posix_termio_poll_exit(io, &code), CLEARTTY_TIMEOUT);
            check_equal(code, 99u);
        }
        fprintf(stderr, "TermIO malformed-VT: stop begin\n");
        status = cleartty_posix_termio_stop(io);
        fprintf(stderr, "TermIO malformed-VT: stop status=%d\n", (int)status);
        check_equal(status, CLEARTTY_OK);

    }
    }
}


/* Same selected allocator spans the real native provider and Session registry.
 * Separate lock only in this test fixture, not a new production owner. */
typedef struct session_memory {
    mtx_t lock;
    allocation_probe probe;
} session_memory;
static stl_status session_allocate(void *context, size_t bytes, void **out) {
    session_memory *memory = context;
    if (mtx_lock(&memory->lock) != thrd_success) abort();
    stl_allocator allocator = allocation_probe_allocator(&memory->probe);
    const stl_status status = allocator.allocate(allocator.context, bytes, out);
    if (mtx_unlock(&memory->lock) != thrd_success) abort();
    return status;
}
static void session_deallocate(void *context, void *data, size_t bytes) {
    session_memory *memory = context;
    if (mtx_lock(&memory->lock) != thrd_success) abort();
    stl_allocator allocator = allocation_probe_allocator(&memory->probe);
    allocator.deallocate(allocator.context, data, bytes);
    if (mtx_unlock(&memory->lock) != thrd_success) abort();
}
/* Deliberately fail on access. A real child sends both OSC52 directions,
 * but a denied Session must never invoke either supplied host callback. */
static cleartty_status denied_read(void *context, stl_allocator allocator, size_t maximum, cleartty_owned_bytes *out) {
    (void)allocator; (void)maximum; (void)out;
    ++*(unsigned *)context;
    return CLEARTTY_IO_ERROR;
}
static cleartty_status denied_write(void *context, vstr text) {
    (void)text;
    ++*(unsigned *)context;
    return CLEARTTY_IO_ERROR;
}
CMETA_IMPLEMENTS(cleartty_clipboard_port, denied_clipboard, 0u, .read = denied_read, .write = denied_write);

/* The port is the only injected boundary. Actual PTY/parser, shared queue,
 * Session provider and worker ACK run unchanged. */
typedef struct clipboard_probe {
    thrd_t controller;
    unsigned reads, writes;
    bool wrong_thread, written;
    cleartty_status failure;
} clipboard_probe;
static cleartty_status clipboard_read(void *context, stl_allocator allocator, size_t maximum, cleartty_owned_bytes *out) {
    clipboard_probe *probe = context;
    ++probe->reads;
    if (!thrd_equal(probe->controller, thrd_current())) probe->wrong_thread = true;
    if (maximum != CLEARTTY_OSC52_MAX_TEXT_BYTES || !probe->written) return CLEARTTY_INVALID_DATA;
    return cleartty_owned_bytes_copy(allocator, vstr_from_cstr("\xe4\xb8\xad\xe6\x96\x87"), maximum, out);
}
static cleartty_status clipboard_write(void *context, vstr text) {
    clipboard_probe *probe = context;
    ++probe->writes;
    if (!thrd_equal(probe->controller, thrd_current())) probe->wrong_thread = true;
    probe->written = vstr_eq(text, vstr_from_cstr("\xe4\xb8\xad\xe6\x96\x87"));
    if (!probe->written) return CLEARTTY_INVALID_DATA;
    return probe->failure;
}
CMETA_IMPLEMENTS(cleartty_clipboard_port, clipboard_test_port, 0u, .read = clipboard_read, .write = clipboard_write);

suite("native POSIX Session provider without a graphics host") {
    static cleartty_count_budget sessions, threads;
    static cleartty_count_reservation session_group, thread_group;
    static cleartty_session_registry *registry;
    static cleartty_session *session;
    static cleartty_render_state state;
    static cleartty_session_link_list links;
    static cleartty_owned_bytes archive;
    static session_memory memory;
    static stl_allocator allocator;
    static int host_identity;
    static cleartty_session_backend backend;
    before_each() {
        memory.probe = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        if (mtx_init(&memory.lock, mtx_plain) != thrd_success) abort();
        allocator = (stl_allocator){&memory,session_allocate,session_deallocate};
        state = (cleartty_render_state){0};
        links = (cleartty_session_link_list){0};
        archive = (cleartty_owned_bytes){0};
        check_equal(cleartty_count_budget_init(&sessions,1u),CLEARTTY_OK);
        check_equal(cleartty_count_budget_init(&threads,CLEARTTY_TERMIO_RUNTIME_THREADS),CLEARTTY_OK);
        check_equal(cleartty_session_registry_create(&sessions,&allocator,&registry),CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&sessions,1u,&session_group),CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&threads,CLEARTTY_TERMIO_RUNTIME_THREADS,&thread_group),CLEARTTY_OK);
        backend = cleartty_native_session_backend(&host_identity);
    }
    after_each() {
        cleartty_session_links_reset(&links);
        cleartty_owned_bytes_destroy(&archive);
        cleartty_render_state_destroy(&state);
        cleartty_session_destroy(session); session = NULL;
        cleartty_count_reservation_cancel(&session_group);
        cleartty_count_reservation_cancel(&thread_group);
        cleartty_session_registry_destroy(registry); registry = NULL;
        check_equal(sessions.used, UINT64_C(0));
        check_equal(threads.used, UINT64_C(0));
        cleartty_count_budget_destroy(&sessions);
        cleartty_count_budget_destroy(&threads);
        check_equal(memory.probe.used, (size_t)0u);
        check_equal(memory.probe.live, (size_t)0u);
        mtx_destroy(&memory.lock);
    }
    it("admits one actual worker and routes real PTY operations through Session until retirement") {
        char *argv[] = {"cleartty-posix-child", "session-state", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const cleartty_session_options options = {
            .cols=80u,.rows=24u,.history_rows=32u,.cell_width=8u,.cell_height=16u,
            .directory=vstr_from_cstr("/"),.cursor_style=CLEARTTY_CURSOR_DEFAULT_STYLE,
            .colors=cleartty_terminal_colors_defaults(),.launch_kind=CLEARTTY_SESSION_LAUNCH_POSIX,
            .posix={CLEARTTY_POSIX_PTY_CHILD,argv,envp}
        };
        check_true(cleartty_session_backend_valid(&backend));
        uint64_t demand = 0u;
        check_equal(cleartty_session_backend_runtime_threads(&backend,&demand),CLEARTTY_OK);
        check_equal(demand,UINT64_C(1));
        cleartty_count_reservation_cancel(&thread_group);
        const size_t calls = memory.probe.calls;
        check_equal(cleartty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),CLEARTTY_INVALID_STATE);
        check_null(session);
        check_equal(memory.probe.calls,calls);
        check_equal(cleartty_session_registry_used(registry),(size_t)0u);
        check_equal(session_group.remaining,UINT64_C(1));
        check_equal(cleartty_count_budget_reserve(&threads,1u,&thread_group),CLEARTTY_OK);

        check_equal(cleartty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),CLEARTTY_OK);
        check_not_null(session);
        const cleartty_session_token id = cleartty_session_identity(session);
        cleartty_session *resolved = NULL;
        check_equal(cleartty_session_registry_lookup(registry,id,&resolved),CLEARTTY_OK);
        check_true(resolved==session);
        check_equal(sessions.used,UINT64_C(1)); check_equal(threads.used,UINT64_C(1));
        check_equal(cleartty_render_state_init(allocator,&state,24u,80u),CLEARTTY_OK);
        cleartty_termio *borrowed = cleartty_session_io(session);
        check_not_null(borrowed);
        check_equal(worker_until_text(borrowed,&state,0u,"SESSION-READY"),CLEARTTY_OK);
        char text[128];
        size_t length;
        uint64_t generation;
        check_equal(cleartty_session_copy_title(session,text,sizeof(text),&length,&generation),CLEARTTY_OK);
        check_equal(text,"POSIX Session");
        vstr directory;
        check_equal(cleartty_session_launch_directory(session,&directory),CLEARTTY_OK);
        check_true(vstr_eq(directory,vstr_from_cstr("/")));
        cleartty_shell_directory shell;
        check_equal(cleartty_session_directory(session,&shell),CLEARTTY_OK);
        check_equal(shell.path,"/session path");
        cleartty_progress progress;
        check_equal(cleartty_session_progress(session,&progress),CLEARTTY_OK);
        check_equal(progress.percent,(uint8_t)42);
        uint32_t row,col;
        check_equal(cleartty_session_dimensions(session,&row,&col),CLEARTTY_OK);
        check_equal(row,24u); check_equal(col,80u);
        check_equal(cleartty_session_selection_begin_unit(session,3u,1u,CLEARTTY_SELECT_WORD),CLEARTTY_OK);
        check_equal(cleartty_session_selection_end(session),CLEARTTY_OK);
        check_equal(cleartty_session_copy_for_clipboard(session,text,sizeof(text),&length),CLEARTTY_OK);
        check_equal(text,"LINK");
        check_equal(cleartty_session_copy_hyperlink(session,3u,0u,text,sizeof(text),&length,&generation),CLEARTTY_OK);
        check_equal(text,"https://example.org/osc");
        check_equal(cleartty_session_links_capture(session,&links),CLEARTTY_OK);
        check_equal(links.snapshot->count,(size_t)2u);
        cleartty_session_links_reset(&links);

        const uint8_t attributes[] = {0u,1u};
        check_equal(cleartty_session_preedit(session,vstr_from_cstr("ab"),attributes,2u,1u),CLEARTTY_OK);
        check_equal(cleartty_session_ime_cursor(session,&row,&col),CLEARTTY_OK);
        check_equal(row,0u); check_equal(col,14u);
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(borrowed,&state,&copied),CLEARTTY_OK);
        check_true(state.has_preedit);
        check_equal(cleartty_session_preedit(session,(vstr){0},NULL,0u,0u),CLEARTTY_OK);
        unsigned access = 0u;
        const cleartty_clipboard_port clipboard = denied_clipboard_as_cleartty_clipboard_port(&access);
        check_equal(cleartty_session_service_clipboard(session,&clipboard),CLEARTTY_OK);
        check_equal(access,0u);
        cleartty_notification notification = {.duration_ms=99u};
        check_equal(cleartty_session_notification(session,&notification),CLEARTTY_TIMEOUT);
        check_equal(notification.duration_ms,UINT64_C(99));
        uint32_t code = 99u;
        check_equal(cleartty_session_poll_exit(session,&code),CLEARTTY_TIMEOUT); check_equal(code,99u);
        cleartty_vt_input_modes modes;
        check_equal(cleartty_session_input_modes(session,&modes),CLEARTTY_OK); check_true(modes.bracketed_paste);
        check_equal(cleartty_session_enqueue_paste(session,vstr_from_cstr("xyz")),CLEARTTY_OK);
        check_equal(worker_until_text(borrowed,&state,1u,"PLAIN-READY"),CLEARTTY_OK);
        check_equal(cleartty_session_enqueue_input(session,vstr_from_cstr("abc")),CLEARTTY_OK);
        cleartty_status execution;
        check_equal(cleartty_posix_termio_worker_join(borrowed,&execution),CLEARTTY_OK);
        check_equal(execution,CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_exit(borrowed,&code),CLEARTTY_OK);
        check_equal(cleartty_session_poll_exit(session,&code),CLEARTTY_OK); check_equal(code,23u);
        check_equal(cleartty_session_copy_transcript(allocator,session,4096u,&archive),CLEARTTY_OK);
        check_true(strstr(archive.bytes.data,"SESSION-DONE")!=NULL);
        check_equal(cleartty_session_registry_used(registry),(size_t)1u);
        check_equal(sessions.used,UINT64_C(1)); check_equal(threads.used,UINT64_C(1));
        borrowed = NULL;
        cleartty_render_state_destroy(&state);
        cleartty_session_destroy(session); session = NULL;
        resolved = NULL;
        check_equal(cleartty_session_registry_lookup(registry,id,&resolved),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_session_registry_used(registry),(size_t)0u);
        check_equal(sessions.used,UINT64_C(0)); check_equal(threads.used,UINT64_C(0));
    }

    for (unsigned fail_port = 0u; fail_port < 2u; ++fail_port) {
    it("services actual OSC52 on the controller without paste framing or retry failure=%u", fail_port) {
        char *argv[] = {"cleartty-posix-child", "clipboard", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const cleartty_session_options options = {
            .cols=80u,.rows=24u,.history_rows=32u,.cell_width=8u,.cell_height=16u,
            .directory=vstr_from_cstr("/"),.cursor_style=CLEARTTY_CURSOR_DEFAULT_STYLE,
            .colors=cleartty_terminal_colors_defaults(),.launch_kind=CLEARTTY_SESSION_LAUNCH_POSIX,
            .posix={CLEARTTY_POSIX_PTY_CHILD,argv,envp},
            .clipboard_permissions=CLEARTTY_OSC52_READ | CLEARTTY_OSC52_WRITE
        };
        check_equal(cleartty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),CLEARTTY_OK);
        cleartty_termio *borrowed = cleartty_session_io(session);
        check_equal(cleartty_render_state_init(allocator,&state,24u,80u),CLEARTTY_OK);
        check_equal(worker_until_text(borrowed,&state,0u,"CLIP-READY"),CLEARTTY_OK);
        clipboard_probe probe = {.controller=thrd_current(),
            .failure=fail_port != 0u ? CLEARTTY_IO_ERROR : CLEARTTY_OK};
        const cleartty_clipboard_port port = clipboard_test_port_as_cleartty_clipboard_port(&probe);
        check_equal(cleartty_session_service_clipboard(session,&port),probe.failure);
        check_equal(probe.writes,1u); check_equal(probe.reads,0u);
        check_true(probe.written); check_false(probe.wrong_thread);
        if (fail_port != 0u) {
            check_equal(cleartty_session_service_clipboard(session,&port),CLEARTTY_IO_ERROR);
            check_equal(probe.writes,1u); check_equal(probe.reads,0u);
            check_equal(cleartty_session_enqueue_input(session,vstr_from_cstr("!")),CLEARTTY_IO_ERROR);
            cleartty_status execution;
            check_equal(cleartty_posix_termio_worker_join(borrowed,&execution),CLEARTTY_OK);
            check_equal(execution,CLEARTTY_IO_ERROR);
        } else {
            check_equal(cleartty_session_service_clipboard(session,&port),CLEARTTY_OK);
            check_equal(probe.reads,1u); check_false(probe.wrong_thread);
            check_equal(worker_until_text(borrowed,&state,1u,"CLIP-CHECKED"),CLEARTTY_OK);
            check_equal(cleartty_session_service_clipboard(session,&port),CLEARTTY_OK);
            check_equal(probe.reads,1u); check_equal(probe.writes,1u);
            check_equal(cleartty_session_enqueue_input(session,vstr_from_cstr("!")),CLEARTTY_OK);
            cleartty_status execution;
            uint32_t code;
            check_equal(cleartty_posix_termio_worker_join(borrowed,&execution),CLEARTTY_OK);
            check_equal(execution,CLEARTTY_OK);
            check_equal(cleartty_posix_termio_worker_wait_exit(borrowed,&code),CLEARTTY_OK);
            check_equal(code,23u);
        }
        /* Fixture teardown ends all borrows, joins/retires and checks the
         * selected allocator, including the still-pending query on failure. */
    }
    }


    it("delivers real OSC desktop and command notices in FIFO order through normal EOF") {
        char *argv[] = {"cleartty-posix-child", "notices", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const cleartty_session_options options = {
            .cols=80u,.rows=24u,.history_rows=32u,.cell_width=8u,.cell_height=16u,
            .directory=vstr_from_cstr("/"),.cursor_style=CLEARTTY_CURSOR_DEFAULT_STYLE,
            .colors=cleartty_terminal_colors_defaults(),.launch_kind=CLEARTTY_SESSION_LAUNCH_POSIX,
            .posix={CLEARTTY_POSIX_PTY_CHILD,argv,envp},
            .notifications={.desktop=true,.command_finished=CLEARTTY_NOTIFICATION_UNFOCUSED}
        };
        check_equal(cleartty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),CLEARTTY_OK);
        cleartty_termio *borrowed = cleartty_session_io(session);
        check_equal(cleartty_render_state_init(allocator,&state,24u,80u),CLEARTTY_OK);
        check_equal(worker_until_text(borrowed,&state,0u,"NOTICE-READY"),CLEARTTY_OK);
        cleartty_notification value;
        check_equal(cleartty_session_notification(session,&value),CLEARTTY_OK);
        check_equal(value.kind,CLEARTTY_NOTIFICATION_DESKTOP);
        check_equal(value.body,"first");
        check_false(value.unfocused_only);
        check_equal(cleartty_session_notification(session,&value),CLEARTTY_TIMEOUT);
        check_equal(value.body,"first");
        check_equal(cleartty_session_enqueue_input(session,vstr_from_cstr("!")),CLEARTTY_OK);
        cleartty_status execution;
        uint32_t code;
        check_equal(cleartty_posix_termio_worker_join(borrowed,&execution),CLEARTTY_OK);
        check_equal(execution,CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_exit(borrowed,&code),CLEARTTY_OK);
        check_equal(code,23u);
        check_equal(cleartty_session_notification(session,&value),CLEARTTY_OK);
        check_equal(value.kind,CLEARTTY_NOTIFICATION_DESKTOP);
        check_equal(value.title,"\xe4\xb8\xad\xf0\x9f\x98\x80");
        check_equal(value.body,"second;body");
        check_equal(cleartty_session_notification(session,&value),CLEARTTY_OK);
        check_equal(value.kind,CLEARTTY_NOTIFICATION_COMMAND);
        check_true(value.unfocused_only); check_true(value.exit_known);
        check_equal(value.exit_status,INT64_C(-7));
        check_equal(cleartty_session_notification(session,&value),CLEARTTY_TIMEOUT);
        check_equal(value.exit_status,INT64_C(-7));
        size_t copied;
        check_equal(cleartty_termio_sync_render_state(borrowed,&state,&copied),CLEARTTY_OK);
        check_true(matches(&state,3u,"NOTICE-DONE"));
    }


    for (unsigned enabled = 0u; enabled < 2u; ++enabled) {
    it("negotiates only the admitted Kitty capability and sends exact normalized events through a real Session enabled=%u", enabled) {
        char *argv[] = {"cleartty-posix-child", enabled != 0u ? "keyboard" : "keyboard-disabled", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const cleartty_session_options options = {
            .cols=80u,.rows=24u,.history_rows=32u,.cell_width=8u,.cell_height=16u,
            .directory=vstr_from_cstr("/"),.cursor_style=CLEARTTY_CURSOR_DEFAULT_STYLE,
            .colors=cleartty_terminal_colors_defaults(),.launch_kind=CLEARTTY_SESSION_LAUNCH_POSIX,
            .posix={CLEARTTY_POSIX_PTY_CHILD,argv,envp},
            .keyboard_protocol=enabled != 0u
        };
        check_equal(cleartty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),CLEARTTY_OK);
        cleartty_termio *borrowed = cleartty_session_io(session);
        check_equal(cleartty_render_state_init(allocator,&state,24u,80u),CLEARTTY_OK);
        check_equal(worker_until_text(borrowed,&state,0u,enabled != 0u ? "KEY-READY" : "KEY-DISABLED"),CLEARTTY_OK);
        cleartty_vt_input_modes modes;
        check_equal(cleartty_session_input_modes(session,&modes),CLEARTTY_OK);
        check_equal(modes.keyboard_flags,enabled != 0u ? (uint8_t)CLEARTTY_KBD_FLAGS : (uint8_t)0u);
        if (enabled != 0u) {
            check_true(modes.application_cursor); check_true(modes.bracketed_paste);
            char packet[128];
            cleartty_keyboard_result result;
            cleartty_keyboard_event event = {.key='a',.shifted_key='A',.base_key='a',
                .modifiers=CLEARTTY_KBD_SHIFT,.type=CLEARTTY_KBD_REPEAT,.text_key=true,.text=vstr_from_cstr("A")};
            check_equal(cleartty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),CLEARTTY_OK);
            check_equal(result.route,CLEARTTY_KBD_PACKET);
            check_equal(cleartty_session_enqueue_input(session,vstr_from_buf(packet,result.length)),CLEARTTY_OK);
            event.type = CLEARTTY_KBD_RELEASE; event.text = (vstr){0};
            check_equal(cleartty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),CLEARTTY_OK);
            check_equal(result.route,CLEARTTY_KBD_PACKET);
            check_equal(cleartty_session_enqueue_input(session,vstr_from_buf(packet,result.length)),CLEARTTY_OK);
            event = (cleartty_keyboard_event){.key=0u,.type=CLEARTTY_KBD_PRESS,.text_key=true,
                .text=vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80")};
            check_equal(cleartty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),CLEARTTY_OK);
            check_equal(result.route,CLEARTTY_KBD_PACKET);
            check_equal(cleartty_session_enqueue_input(session,vstr_from_buf(packet,result.length)),CLEARTTY_OK);
            check_equal(worker_until_text(borrowed,&state,1u,"KEY-EVENTS"),CLEARTTY_OK);
            check_equal(cleartty_termio_resize(borrowed,101u,37u),CLEARTTY_OK);
            check_equal(cleartty_session_input_modes(session,&modes),CLEARTTY_OK);
            check_equal(modes.keyboard_flags,(uint8_t)CLEARTTY_KBD_FLAGS);
            uint32_t rows,cols;
            check_equal(cleartty_session_dimensions(session,&rows,&cols),CLEARTTY_OK);
            check_equal(rows,37u); check_equal(cols,101u);
            cleartty_render_state_destroy(&state);
            check_equal(cleartty_render_state_init(allocator,&state,37u,101u),CLEARTTY_OK);
            check_equal(cleartty_session_enqueue_input(session,vstr_from_cstr("g")),CLEARTTY_OK);
            check_equal(worker_until_text(borrowed,&state,0u,"KEY-RESET"),CLEARTTY_OK);
            check_equal(cleartty_session_input_modes(session,&modes),CLEARTTY_OK);
            check_equal(modes.keyboard_flags,(uint8_t)0u);
        }
        check_equal(cleartty_session_enqueue_input(session,vstr_from_cstr("z")),CLEARTTY_OK);
        cleartty_status execution;
        uint32_t code;
        check_equal(cleartty_posix_termio_worker_join(borrowed,&execution),CLEARTTY_OK);
        check_equal(execution,CLEARTTY_OK);
        check_equal(cleartty_posix_termio_worker_wait_exit(borrowed,&code),CLEARTTY_OK);
        check_equal(code,23u);
    }
    }

}
