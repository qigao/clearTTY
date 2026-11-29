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

static gty_status launch_with(stl_allocator allocator, char *mode, gty_posix_termio **out) {
    char *argv[] = {"cleartty-posix-child", mode, "/", NULL};
    char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
    const gty_session_options options = {
        .cols = 80u, .rows = 24u, .history_rows = 32u, .cell_width = 8u, .cell_height = 16u,
        .directory = vstr_from_cstr("/"), .cursor_style = GTY_CURSOR_DEFAULT_STYLE,
        .colors = gty_terminal_colors_defaults(), .launch_kind = GTY_SESSION_LAUNCH_POSIX,
        .posix = {CLEARTTY_POSIX_PTY_CHILD, argv, envp}
    };
    return gty_posix_termio_launch(allocator, &options, out);
}

static gty_status launch(char *mode, gty_posix_termio **out) {
    return launch_with(gty_heap_allocator(), mode, out);
}

static gty_status launch_worker(stl_allocator allocator, char *mode,
    gty_termio **out) {
    char *argv[] = {"cleartty-posix-child", mode, "/", NULL};
    char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
    const gty_session_options options = {
        .cols = 80u, .rows = 24u, .history_rows = 32u, .cell_width = 8u, .cell_height = 16u,
        .directory = vstr_from_cstr("/"), .cursor_style = GTY_CURSOR_DEFAULT_STYLE,
        .colors = gty_terminal_colors_defaults(), .launch_kind = GTY_SESSION_LAUNCH_POSIX,
        .posix = {CLEARTTY_POSIX_PTY_CHILD, argv, envp}
    };
    return gty_termio_launch(allocator, &options, out);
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

/* Observe retained output through actual owner requests and activity events.
 * No sleep, repeated timed poll, or direct parser/PTY borrow. The CTest
 * deadline bounds a broken native notification or child protocol. */
static gty_status worker_until_text(gty_termio *worker,
    gty_render_state *state, uint32_t row, const char *expected) {
    uint64_t sequence = 0u;
    for (;;) {
        size_t copied;
        gty_status status = gty_termio_sync_render_state(worker, state, &copied);
        if (status != GTY_OK) return status;
        if (matches(state, row, expected)) return GTY_OK;
        gty_render_state_mark_clean(state);
        status = gty_posix_termio_worker_wait_activity(worker, sequence, &sequence);
        if (status == GTY_CLOSED) {
            /* A final activity can race with the snapshot preceding the wait. */
            status = gty_termio_sync_render_state(worker, state, &copied);
            return status == GTY_OK && !matches(state, row, expected) ? GTY_CLOSED : status;
        }
        if (status != GTY_OK) return status;
    }
}

/* Controller only publishes. All pump, stop and exit observation during
 * the run belong to this real Salts Core thread. Join transfers ownership
 * back to the test before any assertion can unwind or free the object. */
typedef struct control_run {
    gty_posix_termio *io;
    gty_status status, exit_status;
    uint32_t code;
    size_t written, resized;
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
        if (tick.resized) ++run->resized;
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
    static gty_termio *managed, *other;
    static gty_render_state state, other_state;
    static gty_render_scene scene;
    static gty_owned_bytes archive;
    static gty_link_snapshot *links;
    static gty_regex_capture_request regex_capture;
    static bool trace_retirement;
    static allocation_probe allocation;
    before_each() {
        io = NULL;
        managed = NULL;
        other = NULL;
        state = (gty_render_state){0};
        other_state = (gty_render_state){0};
        scene = (gty_render_scene){0};
        archive = (gty_owned_bytes){0};
        links = NULL;
        regex_capture = (gty_regex_capture_request){0};
        trace_retirement = false;
        allocation = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
    }
    after_each() {
        if (trace_retirement) fprintf(stderr, "TermIO malformed-VT: snapshot destroy begin\n");
        gty_render_scene_destroy(&scene);
        gty_owned_bytes_destroy(&archive);
        gty_link_snapshot_destroy(links);
        links = NULL;
        gty_regex_snapshot_destroy(regex_capture.snapshot);
        regex_capture = (gty_regex_capture_request){0};
        gty_render_state_destroy(&state);
        gty_render_state_destroy(&other_state);
        if (trace_retirement) fprintf(stderr, "TermIO malformed-VT: owner destroy begin\n");
        gty_posix_termio_destroy(io);
        io = NULL;
        gty_termio_destroy(managed);
        managed = NULL;
        gty_termio_destroy(other);
        other = NULL;
        check_equal(allocation.used, (size_t)0u);
        check_equal(allocation.live, (size_t)0u);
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

    it("serializes an exact resize ACK and rejects pending or unconsumed replacement") {
        check_equal(launch("control-resize", &io), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), GTY_OK);
        uint64_t token = 0u, rejected = 99u;
        check_equal(gty_posix_termio_request_resize(io, 0u, 24u, &rejected), GTY_INVALID_ARGUMENT);
        check_equal(rejected, UINT64_C(99));
        check_equal(gty_posix_termio_request_resize(io, 80u, 24u, &token), GTY_OK);
        check_greater(token, UINT64_C(0));
        gty_status ack = GTY_IO_ERROR;
        check_equal(gty_posix_termio_take_resize(io, token, &ack), GTY_TIMEOUT);
        check_equal(ack, GTY_IO_ERROR);
        check_equal(gty_posix_termio_take_resize(io, token + 1u, &ack), GTY_INVALID_STATE);
        check_equal(gty_posix_termio_request_resize(io, 101u, 37u, &rejected), GTY_CAPACITY_EXCEEDED);
        check_equal(rejected, UINT64_C(99));
        check_equal(gty_posix_termio_resize(io, 101u, 37u), GTY_INVALID_STATE);
        gty_posix_termio_tick tick;
        check_equal(gty_posix_termio_pump(io, UINT32_MAX, &tick), GTY_OK);
        check_false(tick.resized);
        check_equal(gty_posix_termio_request_resize(io, 101u, 37u, &rejected), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_posix_termio_take_resize(io, token, &ack), GTY_OK);
        check_equal(ack, GTY_OK);
        check_equal(gty_posix_termio_take_resize(io, token, &ack), GTY_INVALID_STATE);

        control_run run = {.io = io, .status = GTY_INVALID_STATE, .exit_status = GTY_INVALID_STATE};
        thrd_t thread;
        int created = thrd_create(&thread, drive_control_owner, &run);
        check_equal(created, thrd_success);
        if (created != thrd_success) return;
        uint64_t next = 0u;
        const gty_status posted = gty_posix_termio_request_resize(io, 101u, 37u, &next);
        if (posted != GTY_OK) (void)gty_posix_termio_request_stop(io);
        int result;
        if (thrd_join(thread, &result) != thrd_success) abort();
        check_equal(result, 0);
        check_equal(posted, GTY_OK);
        check_greater(next, token);
        check_equal(run.status, GTY_OK);
        check_true(run.eof);
        check_equal(run.resized, (size_t)1u);
        check_equal(run.exit_status, GTY_OK);
        check_equal(run.code, 23u);
        check_equal(gty_posix_termio_take_resize(io, token, &ack), GTY_INVALID_STATE);
        check_equal(gty_posix_termio_take_resize(io, next, &ack), GTY_OK);
        check_equal(ack, GTY_OK);
        check_equal(gty_posix_termio_request_resize(io, 80u, 24u, &rejected), GTY_CLOSED);
        gty_render_state_destroy(&state);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 37u, 101u), GTY_OK);
        size_t copied;
        check_equal(gty_posix_termio_sync(io, &state, &copied), GTY_OK);
        check_true(matches(&state, 36u, "RESIZE-OK"));
    }

    it("cancels an untaken resize before stop without changing the retained grid") {
        check_equal(launch("hold", &io), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), GTY_OK);
        uint64_t token = 0u;
        check_equal(gty_posix_termio_request_resize(io, 101u, 37u, &token), GTY_OK);
        check_equal(gty_posix_termio_request_stop(io), GTY_OK);
        gty_status ack = GTY_IO_ERROR;
        check_equal(gty_posix_termio_take_resize(io, token, &ack), GTY_OK);
        check_equal(ack, GTY_CLOSED);
        uint64_t rejected = 99u;
        check_equal(gty_posix_termio_request_resize(io, 80u, 24u, &rejected), GTY_CLOSED);
        check_equal(rejected, UINT64_C(99));
        gty_posix_termio_tick tick = {.delay_ms = 99u};
        check_equal(gty_posix_termio_pump(io, UINT32_MAX, &tick), GTY_CLOSED);
        check_equal(tick.delay_ms, 99u);
        size_t copied;
        check_equal(gty_posix_termio_sync(io, &state, &copied), GTY_OK);
        check_true(matches(&state, 0u, "PTY-READY"));
        uint32_t code = 0u;
        check_equal(gty_posix_termio_poll_exit(io, &code), GTY_OK);
        check_equal(code, 128u + (uint32_t)SIGKILL);
    }

    it("returns a precommit allocation failure in the exact resize ACK and retains the old grid") {
        check_equal(launch_with(allocation_probe_allocator(&allocation), "hold", &io), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(until_text(io, &state, 0u, "PTY-READY"), GTY_OK);
        uint64_t token = 0u;
        check_equal(gty_posix_termio_request_resize(io, 101u, 37u, &token), GTY_OK);
        const size_t retained = allocation.used;
        allocation.fail_at = allocation.calls + 1u;
        gty_posix_termio_tick tick;
        check_equal(gty_posix_termio_pump(io, UINT32_MAX, &tick), GTY_OK);
        check_false(tick.resized);
        gty_status ack = GTY_OK;
        check_equal(gty_posix_termio_take_resize(io, token, &ack), GTY_OK);
        check_equal(ack, GTY_OUT_OF_MEMORY);
        check_equal(allocation.calls, allocation.fail_at);
        check_equal(allocation.used, retained);
        size_t copied;
        check_equal(gty_posix_termio_sync(io, &state, &copied), GTY_OK);
        check_true(matches(&state, 0u, "PTY-READY"));
        const uint8_t byte = 'x';
        check_equal(gty_posix_termio_enqueue_input(io, &byte, 1u), GTY_OK);
        check_equal(gty_posix_termio_stop(io), GTY_OK);
    }

    it("launches a real POSIX Session representation and reads actual restored history and metadata") {
        char *argv[] = {"cleartty-posix-child", "session-state", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const char directory_view[] = {'/', 'x'}; /* Deliberately not NUL-terminated. */
        gty_session_options options = {
            .cols = 80u, .rows = 24u, .cell_width = 9u, .cell_height = 17u,
            .directory = vstr_from_buf(directory_view, 1u), .history_rows = 0u,
            .transcript = vstr_from_cstr("ARCHIVE\n"),
            .cursor_style = GTY_CURSOR_STEADY_BAR, .colors = gty_terminal_colors_defaults(),
            .launch_kind = GTY_SESSION_LAUNCH_POSIX,
            .posix = {CLEARTTY_POSIX_PTY_CHILD, argv, envp}
        };
        options.colors.foreground = UINT32_C(0x102030ff);
        options.colors.background = UINT32_C(0x223344ff);
        check_equal(gty_session_options_validate(&options), GTY_OK);
        check_equal(gty_termio_launch(gty_heap_allocator(), &options, &managed), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(worker_until_text(managed, &state, 0u, "SESSION-READY"), GTY_OK);
        check_equal(gty_render_state_cell(&state, 0u, 0u)->foreground, UINT32_C(0x102030ff));
        check_equal(state.background_color, UINT32_C(0x223344ff));
        check_equal(state.cursor_style, GTY_CURSOR_STEADY_BAR);
        gty_history_info history;
        check_equal(gty_termio_history_info(managed, &history), GTY_OK);
        check_equal(history.retained_rows, 1u);
        check_equal(history.capacity, 1u);
        check_equal(history.view_offset, 0u);
        char title[32] = "unchanged";
        size_t length = 99u;
        uint64_t generation = 99u;
        check_equal(gty_termio_copy_title(managed, title, 1u, &length, &generation), GTY_CAPACITY_EXCEEDED);
        check_equal(title, "unchanged");
        check_equal(length, sizeof("POSIX Session") - 1u);
        check_equal(generation, UINT64_C(1));
        check_equal(gty_termio_copy_title(managed, title, sizeof(title), &length, &generation), GTY_OK);
        check_equal(title, "POSIX Session");
        check_equal(generation, UINT64_C(1));
        gty_shell_directory directory;
        check_equal(gty_termio_directory(managed, &directory), GTY_OK);
        check_equal(directory.host, "localhost");
        check_equal(directory.path, "/session path");
        gty_progress progress;
        check_equal(gty_termio_progress(managed, &progress), GTY_OK);
        check_equal(progress.state, GTY_PROGRESS_NORMAL);
        check_equal(progress.percent, (uint8_t)42);
        gty_vt_input_modes modes;
        check_equal(gty_termio_input_modes(managed, &modes), GTY_OK);
        check_true(modes.bracketed_paste); check_true(modes.focus_events);
        uint32_t rows, cols, row, col;
        check_equal(gty_termio_dimensions(managed, &rows, &cols), GTY_OK);
        check_equal(rows, 24u); check_equal(cols, 80u);
        check_equal(gty_termio_cursor(managed, &row, &col), GTY_OK);
        check_equal(row, 0u); check_equal(col, 13u);
        gty_posix_termio_notification before, after;
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &before), GTY_OK);
        const uint8_t attributes[] = {0u, 1u};
        check_equal(gty_termio_preedit(managed, vstr_from_cstr("ab"), attributes, 2u, 1u), GTY_OK);
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &after), GTY_OK);
        check_greater(after.sequence, before.sequence);
        check_false(after.finished);
        check_equal(gty_termio_ime_cursor(managed, &row, &col), GTY_OK);
        check_equal(row, 0u); check_equal(col, 14u);
        check_equal(gty_termio_cursor(managed, &row, &col), GTY_OK);
        check_equal(row, 0u); check_equal(col, 13u);
        size_t preedit_rows;
        check_equal(gty_termio_sync_render_state(managed, &state, &preedit_rows), GTY_OK);
        check_true(state.has_preedit);
        check_equal(state.cursor_col, 14u);
        check_equal(gty_render_state_cell(&state, 0u, 13u)->codepoint, (uint32_t)'a');
        check_equal(gty_render_state_cell(&state, 0u, 14u)->codepoint, (uint32_t)'b');
        check_equal(gty_termio_preedit(managed, vstr_from_cstr("ab"), attributes, 1u, 1u), GTY_INVALID_DATA);
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &before), GTY_TIMEOUT);
        check_equal(gty_termio_ime_cursor(managed, &row, &col), GTY_OK);
        check_equal(col, 14u);
        char viewport[4096], uri[GTY_LINK_MAX_BYTES + 1u] = "unchanged";
        check_equal(gty_termio_copy_text(managed, viewport, sizeof(viewport), &length), GTY_OK);
        check_true(strstr(viewport, "SESSION-READYab") == NULL);
        check_equal(gty_termio_scroll_view(managed, 1), GTY_OK);
        check_equal(gty_termio_sync_render_state(managed, &state, &preedit_rows), GTY_OK);
        check_false(state.has_preedit); check_true(matches(&state, 0u, "ARCHIVE"));
        check_equal(gty_termio_scroll_view(managed, INT64_MIN), GTY_OK);
        check_equal(gty_termio_sync_render_state(managed, &state, &preedit_rows), GTY_OK);
        check_true(state.has_preedit);
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &before), GTY_OK);
        check_equal(gty_termio_preedit(managed, (vstr){0}, NULL, 0u, 0u), GTY_OK);
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &after), GTY_OK);
        check_greater(after.sequence, before.sequence);
        check_equal(gty_termio_sync_render_state(managed, &state, &preedit_rows), GTY_OK);
        check_false(state.has_preedit);
        check_equal(gty_render_state_cell(&state, 0u, 13u)->codepoint, (uint32_t)' ');
        check_equal(state.cursor_col, 13u);
        check_equal(gty_termio_copy_text(managed, viewport, sizeof(viewport), &length), GTY_OK);
        check_equal(length, strlen(viewport));
        check_true(strstr(viewport, "SESSION-READY") != NULL);
        check_true(strstr(viewport, "LINK") != NULL);
        check_true(strstr(viewport, "https://example.org/plain") != NULL);
        size_t required = length;
        check_equal(gty_termio_copy_text(managed, uri, 1u, &length), GTY_CAPACITY_EXCEEDED);
        check_equal(length, required);
        check_equal(uri, "unchanged");
        check_equal(gty_termio_copy_hyperlink(managed, 3u, 0u, uri, 1u, &length, &generation), GTY_CAPACITY_EXCEEDED);
        check_equal(uri, "unchanged");
        check_equal(length, sizeof("https://example.org/osc") - 1u);
        uint64_t link_generation = generation;
        check_equal(gty_termio_copy_hyperlink(managed, 3u, 0u, uri, sizeof(uri), &length, &generation), GTY_OK);
        check_equal(uri, "https://example.org/osc");
        check_equal(generation, link_generation);
        check_equal(gty_termio_copy_hyperlink(managed, 4u, 8u, uri, sizeof(uri), &length, &generation), GTY_OK);
        check_equal(uri, "https://example.org/plain");
        check_equal(gty_termio_links_snapshot(managed, &links), GTY_OK);
        check_equal(links->count, (size_t)2u);
        check_equal(links->generation, link_generation);
        check_true(vstr_eq(links->targets[0].uri, vstr_from_cstr("https://example.org/osc")));
        check_true(vstr_eq(links->targets[1].uri, vstr_from_cstr("https://example.org/plain")));
        bool current = false;
        check_equal(gty_termio_link_current(managed, links, 0u, &current), GTY_OK);
        check_true(current);
        check_equal(gty_termio_link_current(managed, links, 1u, &current), GTY_OK);
        check_true(current);
        check_equal(gty_termio_link_current(managed, links, 2u, &current), GTY_INVALID_ARGUMENT);
        check_true(current);
        gty_selection selected;
        check_equal(gty_termio_selection_begin(managed, 3u, 0u), GTY_OK);
        check_equal(gty_termio_selection_update(managed, 3u, 0u, true), GTY_OK);
        check_equal(gty_termio_selection_get(managed, &selected), GTY_OK);
        check_false(selected.active);
        check_equal(gty_termio_selection_begin_unit(managed, 3u, 1u, GTY_SELECT_WORD), GTY_OK);
        check_equal(gty_termio_selection_end(managed), GTY_OK);
        check_equal(gty_termio_selection_get(managed, &selected), GTY_OK);
        check_true(selected.active);
        check_equal(selected.first_row, 3u); check_equal(selected.first_col, 0u);
        check_equal(selected.last_col, 3u);
        char selection_text[128] = "unchanged";
        check_equal(gty_termio_copy_for_clipboard(managed, selection_text, 1u, &length), GTY_CAPACITY_EXCEEDED);
        check_equal(length, (size_t)4u); check_equal(selection_text, "unchanged");
        check_equal(gty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), GTY_OK);
        check_equal(selection_text, "LINK");
        size_t copied;
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_equal(gty_render_state_cell(&state, 3u, 0u)->foreground, options.colors.selection_foreground);
        check_equal(gty_render_state_cell(&state, 3u, 3u)->background, options.colors.selection_background);
        check_equal(gty_render_state_cell(&state, 3u, 4u)->background, options.colors.background);
        check_equal(gty_termio_scroll_view(managed, 1), GTY_OK);
        check_equal(gty_termio_selection_get(managed, &selected), GTY_OK);
        check_true(selected.active); check_equal(selected.first_row, 4u);
        check_equal(gty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), GTY_OK);
        check_equal(selection_text, "LINK");
        check_equal(gty_termio_link_current(managed, links, 0u, &current), GTY_OK);
        check_false(current);
        check_equal(gty_termio_history_info(managed, &history), GTY_OK);
        check_equal(history.view_offset, 1u);
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_true(matches(&state, 0u, "ARCHIVE"));
        check_equal(gty_render_state_cell(&state, 4u, 0u)->background, options.colors.selection_background);
        check_equal(gty_termio_scroll_view(managed, INT64_MIN), GTY_OK);
        check_equal(gty_termio_history_info(managed, &history), GTY_OK);
        check_equal(history.view_offset, 0u);
        bool cleared;
        check_equal(gty_termio_selection_clear(managed, &cleared), GTY_OK); check_true(cleared);
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_equal(gty_render_state_cell(&state, 3u, 0u)->foreground, options.colors.foreground);
        check_equal(gty_render_state_cell(&state, 3u, 0u)->background, options.colors.background);
        check_equal(gty_termio_selection_begin(managed, 3u, 3u), GTY_OK);
        check_equal(gty_termio_selection_drag(managed, 0, 3u, 0u, true, &cleared), GTY_OK);
        check_false(cleared);
        check_equal(gty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), GTY_OK);
        check_equal(selection_text, "LINK");
        check_equal(gty_termio_copy_transcript(gty_heap_allocator(), managed, 1u, &archive), GTY_CAPACITY_EXCEEDED);
        check_null(archive.bytes.data);
        check_equal(gty_termio_copy_transcript(gty_heap_allocator(), managed, 4096u, &archive), GTY_OK);
        check_true(strstr(archive.bytes.data, "ARCHIVE\n") != NULL);
        check_true(strstr(archive.bytes.data, "SESSION-READY") != NULL);
        gty_owned_bytes_destroy(&archive);
        const uint8_t byte = 'x';
        check_equal(gty_termio_enqueue_paste(managed, &byte, GTY_POSIX_TERMIO_QUEUE_BYTES), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_termio_enqueue_paste(managed, (const uint8_t *)"xyz", 3u), GTY_OK);
        check_equal(worker_until_text(managed, &state, 1u, "PLAIN-READY"), GTY_OK);
        check_equal(gty_termio_selection_get(managed, &selected), GTY_OK);
        check_false(selected.active);
        check_equal(gty_termio_selection_begin(managed, 1u, 0u), GTY_OK);
        check_equal(gty_termio_selection_update(managed, 1u, 10u, true), GTY_OK);
        check_equal(gty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), GTY_OK);
        check_equal(selection_text, "PLAIN-READY");
        check_equal(gty_termio_copy_hyperlink(managed, 3u, 0u, uri, sizeof(uri), &length, &generation), GTY_OK);
        check_equal(length, (size_t)0u);
        check_equal(uri, "");
        check_equal(gty_termio_link_current(managed, links, 0u, &current), GTY_OK);
        check_false(current);
        check_true(vstr_eq(links->targets[0].uri, vstr_from_cstr("https://example.org/osc")));
        check_equal(gty_termio_input_modes(managed, &modes), GTY_OK);
        check_false(modes.bracketed_paste);
        check_equal(gty_termio_enqueue_paste(managed, (const uint8_t *)"abc", 3u), GTY_OK);
        gty_status execution;
        uint32_t code;
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
        check_equal(execution, GTY_OK);
        check_equal(gty_posix_termio_worker_wait_exit(managed, &code), GTY_OK);
        check_equal(code, 23u);
        check_equal(gty_termio_copy_transcript(gty_heap_allocator(), managed, 4096u, &archive), GTY_OK);
        check_true(strstr(archive.bytes.data, "ARCHIVE\n") != NULL);
        check_true(strstr(archive.bytes.data, "SESSION-DONE") != NULL);
        check_equal(gty_termio_selection_get(managed, &selected), GTY_OK);
        check_true(selected.active); check_equal(selected.first_row, 1u);
        check_equal(gty_termio_copy_for_clipboard(managed, selection_text, sizeof(selection_text), &length), GTY_OK);
        check_equal(selection_text, "PLAIN-READY");
        check_equal(gty_termio_copy_text(managed, viewport, sizeof(viewport), &length), GTY_OK);
        check_true(strstr(viewport, "SESSION-DONE") != NULL);
        check_equal(gty_termio_copy_hyperlink(managed, 4u, 8u, uri, sizeof(uri), &length, &generation), GTY_OK);
        check_equal(uri, "https://example.org/plain");
        check_equal(gty_termio_copy_title(managed, title, sizeof(title), &length, &generation), GTY_OK);
        check_equal(title, "POSIX Session");
        check_equal(gty_termio_enqueue_paste(managed, &byte, 1u), GTY_CLOSED);
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &before), GTY_OK);
        check_true(before.finished);
        check_equal(gty_termio_preedit(managed, vstr_from_cstr("ab"), attributes, 2u, 1u), GTY_OK);
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &after), GTY_OK);
        check_true(after.finished); check_greater(after.sequence, before.sequence);
        check_equal(gty_termio_sync_render_state(managed, &state, &preedit_rows), GTY_OK);
        check_true(state.has_preedit);
        check_equal(gty_termio_preedit(managed, (vstr){0}, NULL, 0u, 0u), GTY_OK);
        check_equal(gty_termio_sync_render_state(managed, &state, &preedit_rows), GTY_OK);
        check_false(state.has_preedit);
    }

    it("rejects conflicting native launch or unimplemented host capabilities before allocating a worker") {
        char *argv[] = {"cleartty-posix-child", "hold", "/", NULL};
        char *envp[] = {NULL};
        gty_session_options options = {
            .cols = 80u, .rows = 24u, .cell_width = 8u, .cell_height = 16u,
            .cursor_style = GTY_CURSOR_DEFAULT_STYLE, .colors = gty_terminal_colors_defaults(),
            .launch_kind = GTY_SESSION_LAUNCH_POSIX, .posix = {CLEARTTY_POSIX_PTY_CHILD, argv, envp}
        };
        stl_allocator selected = allocation_probe_allocator(&allocation);
        check_equal(gty_session_options_validate(&options), GTY_OK);
        options.command_line = vstr_from_cstr("cmd.exe");
        check_equal(gty_termio_launch(selected, &options, &managed), GTY_INVALID_ARGUMENT);
        options.command_line = (vstr){0};
        options.directory = vstr_from_cstr("relative");
        check_equal(gty_termio_launch(selected, &options, &managed), GTY_INVALID_ARGUMENT);
        const char embedded_nul[] = {'/', '\0', 'x'};
        options.directory = vstr_from_buf(embedded_nul, sizeof(embedded_nul));
        check_equal(gty_session_options_validate(&options), GTY_INVALID_ARGUMENT);
        options.directory = (vstr){0};
        options.posix.envp = NULL;
        check_equal(gty_termio_launch(selected, &options, &managed), GTY_INVALID_ARGUMENT);
        options.posix.envp = envp;
        options.clipboard_permissions = GTY_OSC52_READ;
        check_equal(gty_posix_termio_launch(selected, &options, &io), GTY_INVALID_STATE);
        options.clipboard_permissions = 4u;
        check_equal(gty_termio_launch(selected, &options, &managed), GTY_INVALID_ARGUMENT);
        options.clipboard_permissions = 0u;
        options.keyboard_protocol = true;
        check_equal(gty_posix_termio_launch(selected, &options, &io), GTY_INVALID_STATE);
        options.keyboard_protocol = false;
        options.notifications.desktop = true;
        check_equal(gty_posix_termio_launch(selected, &options, &io), GTY_INVALID_STATE);
        options.notifications.command_finished = (gty_notification_mode)99;
        check_equal(gty_termio_launch(selected, &options, &managed), GTY_INVALID_ARGUMENT);
        options.notifications = (gty_notification_policy){0};
        options.launch_kind = GTY_SESSION_LAUNCH_WIN32;
        options.posix = (gty_session_posix_launch){0};
        options.command_line = vstr_from_cstr("cmd.exe");
        check_equal(gty_session_options_validate(&options), GTY_OK);
        check_equal(gty_termio_launch(selected, &options, &managed), GTY_INVALID_ARGUMENT);
        check_null(managed);
        check_equal(allocation.calls, (size_t)0u);
    }

    it("navigates real POSIX shell output and retains bounded regex captures across natural exit") {
        check_equal(launch_worker(gty_heap_allocator(), "navigation", &managed), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(worker_until_text(managed, &state, 4u, "$ NAV-READY"), GTY_OK);
        gty_search_match match;
        char text[128];
        size_t length;
        check_equal(gty_termio_find(managed, vstr_from_cstr("out-one"), false, true, &match), GTY_OK);
        check_true(match.found); check_equal(match.row, 1u);
        check_equal(gty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "out-one");
        check_equal(gty_termio_find(managed, vstr_from_cstr("absent"), false, true, &match), GTY_OK);
        check_false(match.found);
        check_equal(gty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "out-one");
        check_equal(gty_termio_find_regex(managed, vstr_from_cstr("out-(one|two)"), false, true, &match), GTY_OK);
        check_true(match.found); check_equal(match.row, 1u);
        check_equal(gty_termio_find_regex(managed, vstr_from_cstr("out-(one|two)"), false, false, &match), GTY_OK);
        check_true(match.found); check_equal(match.row, 3u);
        gty_browse_state browse;
        check_equal(gty_termio_browse(managed, &(gty_browse_request){.operation=GTY_BROWSE_ENTER}, &browse), GTY_OK);
        check_true(browse.cursor.active);
        check_equal(gty_termio_browse(managed, &(gty_browse_request){.operation=GTY_BROWSE_SEEK,.point={1u,0u}}, &browse), GTY_OK);
        check_equal(gty_termio_browse(managed, &(gty_browse_request){.operation=GTY_BROWSE_SELECT,.unit=GTY_SELECT_CHARACTER}, &browse), GTY_OK);
        check_true(browse.selecting);
        check_equal(gty_termio_browse(managed, &(gty_browse_request){.operation=GTY_BROWSE_MOVE,.motion=GTY_TEXT_RIGHT,.count=6u}, &browse), GTY_OK);
        check_equal(browse.cursor.point.col, 6u);
        check_equal(gty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "out-one");
        size_t copied;
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_equal(state.cursor_row, 1u); check_equal(state.cursor_col, 6u);
        uint32_t native_row, native_col;
        check_equal(gty_termio_cursor(managed, &native_row, &native_col), GTY_OK);
        check_equal(native_row, 4u); check_equal(native_col, 11u);
        check_equal(gty_termio_browse(managed, &(gty_browse_request){.operation=GTY_BROWSE_LEAVE}, &browse), GTY_OK);
        check_false(browse.cursor.active); check_false(browse.selecting);
        bool changed;
        check_equal(gty_termio_shell_action(managed, true, true, &changed), GTY_OK); check_true(changed);
        check_equal(gty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "out-two");
        check_equal(gty_termio_shell_action(managed, true, true, &changed), GTY_OK); check_true(changed);
        check_equal(gty_termio_copy_for_clipboard(managed, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "out-one");

        const uint32_t pattern[] = {'o','u','t','-','(','o','n','e','|','t','w','o',')'};
        regex_capture = (gty_regex_capture_request){.pattern=pattern,.length=sizeof(pattern)/sizeof(pattern[0]),
            .limits={8u,65536u,4096u,1024u*1024u}};
        check_equal(gty_termio_regex_capture(managed, &regex_capture), GTY_OK);
        check_equal(regex_capture.namespace_id, UINT64_C(1));
        check_equal(gty_regex_snapshot_count(regex_capture.snapshot), (size_t)2u);
        const gty_regex_target *target;
        check_equal(gty_regex_snapshot_at(regex_capture.snapshot, 0u, &target), GTY_OK);
        check_true(vstr_eq(target->text[1], vstr_from_cstr("one")));
        gty_regex_current_request current = {.snapshot=regex_capture.snapshot,.namespace_id=regex_capture.namespace_id};
        check_equal(gty_termio_regex_current(managed, &current), GTY_OK); check_true(current.state.current);
        const uint8_t finish = '!';
        check_equal(gty_termio_enqueue_input(managed, &finish, 1u), GTY_OK);
        gty_status execution;
        uint32_t code;
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK); check_equal(execution, GTY_OK);
        check_equal(gty_posix_termio_worker_wait_exit(managed, &code), GTY_OK); check_equal(code, 23u);
        check_equal(gty_termio_regex_current(managed, &current), GTY_OK); check_false(current.state.current);
        current.index = 1u;
        check_equal(gty_termio_regex_current(managed, &current), GTY_OK); check_true(current.state.current);
        check_true(vstr_eq(target->text[1], vstr_from_cstr("one")));
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_true(matches(&state, 1u, "REPLACED")); check_true(matches(&state, 5u, "NAV-DONE"));
    }

    it("managed worker handles real VT reply, synchronous snapshots and resize, then joins natural EOF") {
        check_equal(launch_worker(allocation_probe_allocator(&allocation), "terminal", &managed), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(worker_until_text(managed, &state, 1u, "READY"), GTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_equal(gty_render_state_cell(&state, 0u, 0u)->foreground, UINT32_C(0x0a141eff));
        gty_status execution = GTY_IO_ERROR;
        check_equal(gty_posix_termio_worker_poll(managed, &execution), GTY_TIMEOUT);
        check_equal(execution, GTY_IO_ERROR);
        uint32_t code = 99u;
        check_equal(gty_termio_poll_exit(managed, &code), GTY_TIMEOUT);
        check_equal(code, 99u);
        uint64_t sequence = 99u;
        check_equal(gty_posix_termio_worker_wait_activity(managed, UINT64_MAX, &sequence), GTY_INVALID_ARGUMENT);
        check_equal(sequence, UINT64_C(99));
        gty_selection selected;
        check_equal(gty_termio_selection_begin_unit(managed, 1u, 1u, GTY_SELECT_WORD), GTY_OK);
        check_equal(gty_termio_selection_end(managed), GTY_OK);
        const uint32_t pattern[] = {'R','E','A','D','Y'};
        regex_capture = (gty_regex_capture_request){.pattern=pattern,.length=5u,
            .limits={8u,65536u,4096u,1024u*1024u}};
        check_equal(gty_termio_regex_capture(managed, &regex_capture), GTY_OK);
        check_equal(gty_regex_snapshot_count(regex_capture.snapshot), (size_t)1u);
        gty_regex_current_request current = {.snapshot=regex_capture.snapshot,.namespace_id=regex_capture.namespace_id};
        check_equal(gty_termio_regex_current(managed, &current), GTY_OK); check_true(current.state.current);
        check_equal(gty_termio_resize(managed, 80u, 24u), GTY_OK);
        check_equal(gty_termio_selection_get(managed, &selected), GTY_OK); check_true(selected.active);
        check_equal(gty_termio_regex_current(managed, &current), GTY_OK); check_true(current.state.current);
        check_equal(gty_termio_resize(managed, 101u, 37u), GTY_OK);
        check_equal(gty_termio_selection_get(managed, &selected), GTY_OK); check_false(selected.active);
        check_equal(gty_termio_regex_current(managed, &current), GTY_OK); check_false(current.state.current);
        gty_render_state_destroy(&state);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 37u, 101u), GTY_OK);
        size_t copied;
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_true(matches(&state, 1u, "READY"));
        check_equal(gty_termio_selection_begin_unit(managed, 1u, 1u, GTY_SELECT_WORD), GTY_OK);
        const uint8_t input[] = "xyz";
        check_equal(gty_termio_enqueue_input(managed, input, sizeof(input) - 1u), GTY_OK);
        check_equal(worker_until_text(managed, &state, 0u, "ALT"), GTY_OK);
        check_equal(gty_termio_selection_get(managed, &selected), GTY_OK); check_false(selected.active);
        bool dragging = true;
        check_equal(gty_termio_selection_drag(managed, 0, 0u, 0u, false, &dragging), GTY_OK);
        check_false(dragging);
        const uint8_t finish = '!';
        check_equal(gty_termio_enqueue_input(managed, &finish, 1u), GTY_OK);
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
        check_equal(execution, GTY_OK);
        check_equal(gty_posix_termio_worker_poll(managed, &execution), GTY_OK);
        check_equal(execution, GTY_OK);
        check_equal(gty_posix_termio_worker_wait_exit(managed, &code), GTY_OK);
        check_equal(code, 23u);
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_true(matches(&state, 0u, "A"));
        check_true(matches(&state, 1u, "READY"));
        check_true(matches(&state, 2u, "DONE"));
        check_equal(gty_termio_resize(managed, 80u, 24u), GTY_CLOSED);
        check_equal(gty_termio_enqueue_input(managed, &finish, 1u), GTY_CLOSED);
        check_equal(gty_termio_stop(managed), GTY_OK);
        check_equal(gty_termio_poll_exit(managed, &code), GTY_OK);
        check_equal(code, 23u);
    }

    for (unsigned eof_first = 0u; eof_first < 2u; ++eof_first) {
    it("observes root exit without consuming it, independently of EOF, eof_first=%u", eof_first) {
        check_equal(launch_worker(gty_heap_allocator(), eof_first ? "eof-before-exit" : "exit-observe", &managed), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(worker_until_text(managed, &state, 2u, "EXIT-READY"), GTY_OK);
        char text[512];
        size_t length;
        check_equal(gty_termio_copy_text(managed, text, sizeof(text), &length), GTY_OK);
        const char *marker = strstr(text, "ROOT-PID:");
        check_not_null(marker);
        long pid_value = 0;
        check_equal(marker != NULL ? sscanf(marker, "ROOT-PID:%ld", &pid_value) : 0, 1);
        const pid_t child = (pid_t)pid_value;
        check_greater(child, (pid_t)0);
        check_equal((long)child, pid_value);
        if (child <= 0 || (long)child != pid_value) return;
        uint32_t code = 99u;
        check_equal(gty_termio_poll_exit(managed, &code), GTY_TIMEOUT);
        check_equal(code, 99u);
        const uint8_t finish = '!';
        check_equal(gty_termio_enqueue_input(managed, &finish, 1u), GTY_OK);
        gty_status execution;
        if (eof_first) {
            /* All slave FDs are closed, but the exact root is held in sigwait.
             * EOF completion must not be reported as root exit or kill it. */
            check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
            check_equal(execution, GTY_OK);
            check_equal(gty_termio_poll_exit(managed, &code), GTY_TIMEOUT);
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
        check_equal(gty_termio_poll_exit(managed, &code), GTY_OK); check_equal(code, 23u);
        check_equal(gty_termio_poll_exit(managed, &code), GTY_OK); check_equal(code, 23u);
        info = (siginfo_t){0};
        do { observed = waitid(P_PID, (id_t)child, &info, WEXITED | WNOHANG | WNOWAIT); }
        while (observed < 0 && errno == EINTR);
        check_equal(observed, 0); check_equal(info.si_pid, child);
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
        check_equal(execution, GTY_OK);
        size_t copied;
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_true(matches(&state, 3u, "EXIT-FINAL"));
        check_equal(gty_posix_termio_worker_wait_exit(managed, &code), GTY_OK); check_equal(code, 23u);
        info = (siginfo_t){0};
        do { observed = waitid(P_PID, (id_t)child, &info, WEXITED | WNOHANG | WNOWAIT); }
        while (observed < 0 && errno == EINTR);
        const int wait_error = errno;
        check_equal(observed, -1); check_equal(wait_error, ECHILD);
        check_equal(gty_termio_poll_exit(managed, &code), GTY_OK); check_equal(code, 23u);
        check_equal(gty_termio_stop(managed), GTY_OK);
    }
    }

    it("managed stop wakes and joins a real held child without discarding the final Screen") {
        check_equal(launch_worker(allocation_probe_allocator(&allocation), "hold", &managed), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(worker_until_text(managed, &state, 0u, "PTY-READY"), GTY_OK);
        check_equal(gty_termio_stop(managed), GTY_OK);
        check_equal(gty_termio_stop(managed), GTY_OK);
        gty_status execution = GTY_IO_ERROR;
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
        check_equal(execution, GTY_OK);
        uint32_t code = 0u;
        check_equal(gty_termio_poll_exit(managed, &code), GTY_OK);
        check_equal(code, 128u + (uint32_t)SIGKILL);
        size_t copied;
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_true(matches(&state, 0u, "PTY-READY"));
        uint64_t sequence = 0u;
        check_equal(gty_posix_termio_worker_wait_activity(managed, 0u, &sequence), GTY_OK);
        check_greater(sequence, UINT64_C(0));
        uint64_t unchanged = 99u;
        check_equal(gty_posix_termio_worker_wait_activity(managed, sequence, &unchanged), GTY_CLOSED);
        check_equal(unchanged, UINT64_C(99));
    }

    it("selects independent native worker descriptors and consumes coalesced activity and completion") {
        /* Real independent terminal owners. The GUI borrows read descriptors
         * only for polling; all notification bytes are consumed by the service. */
        check_equal(launch_worker(gty_heap_allocator(), "control-input", &managed), GTY_OK);
        check_equal(launch_worker(gty_heap_allocator(), "control-input", &other), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &other_state, 24u, 80u), GTY_OK);
        int a_fd = -1, b_fd = -1;
        check_equal(gty_posix_termio_worker_activity_fd(managed, &a_fd), GTY_OK);
        check_equal(gty_posix_termio_worker_activity_fd(other, &b_fd), GTY_OK);
        check_greater(a_fd, 2); check_greater(b_fd, 2);
        check_true(a_fd != b_fd);
        const int a_flags = fcntl(a_fd, F_GETFD), b_flags = fcntl(b_fd, F_GETFD);
        const int a_mode = fcntl(a_fd, F_GETFL), b_mode = fcntl(b_fd, F_GETFL);
        check_true(a_flags >= 0 && (a_flags & FD_CLOEXEC) != 0);
        check_true(b_flags >= 0 && (b_flags & FD_CLOEXEC) != 0);
        check_true(a_mode >= 0 && (a_mode & O_NONBLOCK) != 0);
        check_true(b_mode >= 0 && (b_mode & O_NONBLOCK) != 0);
        check_equal(worker_until_text(managed, &state, 0u, "PTY-READY"), GTY_OK);
        check_equal(worker_until_text(other, &other_state, 0u, "PTY-READY"), GTY_OK);

        struct pollfd fds[2] = {{.fd = a_fd, .events = POLLIN},
                                {.fd = b_fd, .events = POLLIN}};
        check_equal(poll(fds, 2u, 0), 2);
        gty_posix_termio_notification a_event, b_event;
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &a_event), GTY_OK);
        check_equal(gty_posix_termio_worker_wait_notification(other, 0u, &b_event), GTY_OK);
        check_false(a_event.finished); check_false(b_event.finished);
        check_greater(a_event.sequence, UINT64_C(0));
        check_greater(b_event.sequence, UINT64_C(0));
        const uint64_t a_initial = a_event.sequence, b_initial = b_event.sequence;
        check_equal(poll(fds, 2u, 0), 0);
        a_event.sequence = 99u;
        check_equal(gty_posix_termio_worker_wait_notification(managed, 15u, &a_event), GTY_TIMEOUT);
        check_equal(a_event.sequence, UINT64_C(99));
        size_t copied;
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_OK);
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &a_event), GTY_TIMEOUT);

        const uint8_t input[] = "xyz";
        check_equal(gty_termio_enqueue_input(other, input, sizeof(input) - 1u), GTY_OK);
        int ready;
        do { ready = poll(fds, 2u, 4000); } while (ready < 0 && errno == EINTR);
        check_equal(ready, 1);
        check_equal(fds[0].revents, (short)0);
        check_true((fds[1].revents & POLLIN) != 0);
        gty_status execution = GTY_IO_ERROR;
        check_equal(gty_posix_termio_worker_join(other, &execution), GTY_OK);
        check_equal(execution, GTY_OK);
        /* Output plus worker completion coalesced into one pending event. */
        check_equal(gty_posix_termio_worker_wait_notification(other, 0u, &b_event), GTY_OK);
        check_true(b_event.finished);
        check_equal(b_event.execution, GTY_OK);
        check_greater(b_event.sequence, b_initial);
        check_equal(gty_termio_sync_render_state(other, &other_state, &copied), GTY_OK);
        check_true(matches(&other_state, 1u, "CONTROLLER-OK"));
        uint32_t code;
        check_equal(gty_posix_termio_worker_wait_exit(other, &code), GTY_OK);
        check_equal(code, 23u);
        check_equal(gty_posix_termio_worker_wait_notification(other, UINT32_MAX, &b_event), GTY_CLOSED);
        check_equal(poll(fds, 2u, 0), 0);
        int retained = -1;
        check_equal(gty_posix_termio_worker_activity_fd(other, &retained), GTY_OK);
        check_equal(retained, b_fd);

        /* Stopping an idle worker publishes terminal readiness even with no
         * newer activity sequence. Join does not invalidate the descriptor. */
        check_equal(gty_termio_stop(managed), GTY_OK);
        check_equal(poll(fds, 2u, 0), 1);
        check_true((fds[0].revents & POLLIN) != 0);
        check_equal(fds[1].revents, (short)0);
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &a_event), GTY_OK);
        check_true(a_event.finished);
        check_equal(a_event.execution, GTY_OK);
        check_equal(a_event.sequence, a_initial);
        check_equal(gty_termio_poll_exit(managed, &code), GTY_OK);
        check_equal(code, 128u + (uint32_t)SIGKILL);
        check_equal(gty_posix_termio_worker_wait_notification(managed, UINT32_MAX, &a_event), GTY_CLOSED);
        check_equal(poll(fds, 2u, 0), 0);

        /* Deregister our local poll array before retiring the borrowed FD. */
        fds[0].fd = fds[1].fd = -1;
        gty_termio_destroy(other); other = NULL;
        const int b_retired = fcntl(b_fd, F_GETFD), b_errno = errno;
        check_equal(b_retired, -1);
        check_equal(b_errno, EBADF);
        gty_termio_destroy(managed); managed = NULL;
        const int a_retired = fcntl(a_fd, F_GETFD), a_errno = errno;
        check_equal(a_retired, -1);
        check_equal(a_errno, EBADF);
    }

    it("composes real independent POSIX terminals through the shared RenderSource and RenderScene") {
        check_equal(launch_worker(gty_heap_allocator(), "control-resize", &managed), GTY_OK);
        check_equal(launch_worker(gty_heap_allocator(), "render-source", &other), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &other_state, 24u, 80u), GTY_OK);
        check_equal(worker_until_text(managed, &state, 0u, "PTY-READY"), GTY_OK);
        check_equal(worker_until_text(other, &other_state, 1u, "SCENE-READY"), GTY_OK);
        /* Transfer the sole damage-consumer role to the shared scene. */
        gty_render_state_destroy(&state);
        gty_render_state_destroy(&other_state);
        gty_render_source_backend source = gty_native_render_source_backend(&scene);
        check_true(gty_render_source_backend_valid(&source));
        uint32_t rows = 0u, cols = 0u;
        check_equal(gty_render_source_backend_dimensions(&source, managed, &rows, &cols), GTY_OK);
        check_equal(rows, 24u); check_equal(cols, 80u);
        check_equal(gty_render_scene_init(gty_heap_allocator(), &scene, source, managed), GTY_OK);
        const gty_render_layout layout = {.cols = 182u, .rows = 37u, .count = 2u, .focused = 1u,
            .panes = {{managed, 0u, 0u, 101u, 37u}, {other, 102u, 0u, 80u, 24u}}};
        check_equal(gty_render_scene_set_layout(&scene, &layout), GTY_OK);
        /* Only the actual native 101x37 resize lets the first child exit 23. */
        gty_status execution;
        uint32_t code;
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
        check_equal(execution, GTY_OK);
        check_equal(gty_posix_termio_worker_wait_exit(managed, &code), GTY_OK);
        check_equal(code, 23u);
        check_equal(gty_render_source_backend_dimensions(&source, managed, &rows, &cols), GTY_OK);
        check_equal(rows, 37u); check_equal(cols, 101u);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 37u, 182u), GTY_OK);
        size_t copied;
        check_equal(gty_render_scene_sync(&scene, &state, 9u, 17u, &copied), GTY_OK);
        check_true(matches(&state, 36u, "RESIZE-OK"));
        check_equal(gty_render_state_cell(&state, 0u, 102u)->codepoint, (uint32_t)'B');
        check_equal(gty_render_state_cell(&state, 0u, 103u)->codepoint, (uint32_t)'C');
        check_equal(gty_render_state_cell(&state, 0u, 102u)->foreground, UINT32_C(0x00ff00ff));
        check_equal(state.background_color, UINT32_C(0x778899ff));
        check_equal(state.cursor_color, UINT32_C(0xaabbccff));
        check_true(state.background_override); check_true(state.cursor_override);
        gty_terminal_colors theme = gty_terminal_colors_defaults();
        theme.foreground = UINT32_C(0x102030ff);
        theme.background = UINT32_C(0x223344ff);
        theme.cursor = UINT32_C(0x556677ff);
        theme.palette.color1 = UINT32_C(0xff0000ff);
        check_equal(gty_render_source_backend_rebase_colors(&source, other, &theme), GTY_OK);
        gty_render_state_mark_clean(&state);
        check_equal(gty_render_scene_sync(&scene, &state, 9u, 17u, &copied), GTY_OK);
        check_greater(copied, (size_t)0u);
        check_equal(gty_render_state_cell(&state, 0u, 102u)->foreground, UINT32_C(0x00ff00ff));
        check_equal(gty_render_state_cell(&state, 0u, 103u)->foreground, UINT32_C(0x102030ff));
        check_equal(state.background_color, UINT32_C(0x778899ff));
        check_equal(state.cursor_color, UINT32_C(0xaabbccff));
        check_equal(gty_render_source_backend_cell_metrics(&source, other, 0u, 17u), GTY_INVALID_ARGUMENT);
        gty_render_state_mark_clean(&state);
        check_equal(gty_render_scene_sync(&scene, &state, 9u, 17u, &copied), GTY_OK);
        check_equal(copied, (size_t)0u);

        /* Start actual mode2026 through the peer, then explicitly release it
         * through the source facet. Wait on native activity, not a sleep.
         * The finite hold may also expire normally; the visible content and
         * peer-verified DSR are required regardless of scheduling. */
        gty_posix_termio_notification event;
        while (gty_posix_termio_worker_wait_notification(other, 0u, &event) == GTY_OK) {
            check_false(event.finished);
        }
        const uint8_t hold = 'h';
        check_equal(gty_termio_enqueue_input(other, &hold, 1u), GTY_OK);
        bool visible = false;
        for (unsigned turn = 0u; turn < 8u && !visible; ++turn) {
            check_equal(gty_posix_termio_worker_wait_notification(other, 4000u, &event), GTY_OK);
            check_false(event.finished);
            check_equal(gty_render_source_backend_end_synchronized_output(&source, other), GTY_OK);
            gty_render_state_mark_clean(&state);
            check_equal(gty_render_scene_sync(&scene, &state, 9u, 17u, &copied), GTY_OK);
            const gty_cell *cell = gty_render_state_cell(&state, 2u, 102u);
            visible = cell != NULL && cell->codepoint == (uint32_t)'H' &&
                gty_render_state_cell(&state, 2u, 103u)->codepoint == (uint32_t)'E' &&
                gty_render_state_cell(&state, 2u, 104u)->codepoint == (uint32_t)'L' &&
                gty_render_state_cell(&state, 2u, 105u)->codepoint == (uint32_t)'D';
        }
        check_true(visible);
        const uint8_t finish = '!';
        check_equal(gty_termio_enqueue_input(other, &finish, 1u), GTY_OK);
        check_equal(gty_posix_termio_worker_join(other, &execution), GTY_OK);
        check_equal(execution, GTY_OK);
        check_equal(gty_posix_termio_worker_wait_exit(other, &code), GTY_OK);
        check_equal(code, 23u);
        check_equal(gty_render_scene_sync(&scene, &state, 9u, 17u, &copied), GTY_OK);
        check_equal(gty_render_state_cell(&state, 2u, 102u)->codepoint, (uint32_t)'H');
    }

    it("native notification wait publishes a real worker failure, not a false clean exit") {
        check_equal(launch_worker(gty_heap_allocator(), "invalid-vt-hold", &managed), GTY_OK);
        gty_status execution = GTY_OK;
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
        check_equal(execution, GTY_INVALID_DATA);
        gty_posix_termio_notification event;
        check_equal(gty_posix_termio_worker_wait_notification(managed, UINT32_MAX, &event), GTY_OK);
        check_true(event.finished);
        check_equal(event.execution, GTY_INVALID_DATA);
        event.sequence = 99u;
        check_equal(gty_posix_termio_worker_wait_notification(managed, 0u, &event), GTY_CLOSED);
        check_equal(event.sequence, UINT64_C(99));
        check_equal(gty_termio_stop(managed), GTY_OK);
    }

    it("managed execution failure is independent of successful child retirement and join") {
        check_equal(launch_worker(allocation_probe_allocator(&allocation), "invalid-vt-hold", &managed), GTY_OK);
        gty_status execution = GTY_OK;
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
        check_equal(execution, GTY_INVALID_DATA);
        check_equal(gty_render_state_init(gty_heap_allocator(), &state, 24u, 80u), GTY_OK);
        size_t copied = 99u;
        check_equal(gty_termio_sync_render_state(managed, &state, &copied), GTY_INVALID_DATA);
        check_equal(copied, (size_t)99u);
        char text[16] = "unchanged";
        size_t length = 99u;
        uint64_t generation = 99u;
        check_equal(gty_termio_copy_text(managed, text, sizeof(text), &length), GTY_INVALID_DATA);
        check_equal(text, "unchanged");
        check_equal(length, (size_t)99u);
        check_equal(gty_termio_copy_hyperlink(managed, 0u, 0u, text, sizeof(text), &length, &generation), GTY_INVALID_DATA);
        check_equal(text, "unchanged");
        check_equal(length, (size_t)99u);
        check_equal(generation, UINT64_C(99));
        check_equal(gty_termio_links_snapshot(managed, &links), GTY_INVALID_DATA);
        check_null(links);
        uint64_t sequence = 99u;
        check_equal(gty_posix_termio_worker_wait_activity(managed, 0u, &sequence), GTY_INVALID_DATA);
        check_equal(sequence, UINT64_C(99));
        const uint8_t byte = 'x';
        check_equal(gty_termio_enqueue_input(managed, &byte, 1u), GTY_INVALID_DATA);
        check_equal(gty_termio_resize(managed, 101u, 37u), GTY_INVALID_DATA);
        uint32_t code = 99u;
        check_equal(gty_termio_poll_exit(managed, &code), GTY_TIMEOUT);
        check_equal(code, 99u);
        check_equal(gty_termio_stop(managed), GTY_OK);
        check_equal(gty_termio_poll_exit(managed, &code), GTY_OK);
        check_equal(code, 128u + (uint32_t)SIGKILL);
        check_equal(gty_posix_termio_worker_join(managed, &execution), GTY_OK);
        check_equal(execution, GTY_INVALID_DATA);
    }

    for (size_t fail_at = 1u; fail_at <= 2u; ++fail_at) {
    it("managed launch refuses selected allocator failure before publishing a worker allocation=%zu", fail_at) {
        /* The second selected allocation fails after native notification
         * descriptors are constructed, before a child is published. */
        allocation.fail_at = fail_at;
        check_equal(launch_worker(allocation_probe_allocator(&allocation), "hold", &managed), GTY_OUT_OF_MEMORY);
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
        uint64_t token = 99u;
        check_equal(gty_posix_termio_request_resize(io, 101u, 37u, &token), GTY_INVALID_DATA);
        check_equal(token, UINT64_C(99));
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
static gty_status denied_read(void *context, stl_allocator allocator, size_t maximum, gty_owned_bytes *out) {
    (void)allocator; (void)maximum; (void)out;
    ++*(unsigned *)context;
    return GTY_IO_ERROR;
}
static gty_status denied_write(void *context, vstr text) {
    (void)text;
    ++*(unsigned *)context;
    return GTY_IO_ERROR;
}
CMETA_IMPLEMENTS(gty_clipboard_port, denied_clipboard, 0u, .read = denied_read, .write = denied_write);

/* The port is the only injected boundary. Actual PTY/parser, shared queue,
 * Session provider and worker ACK run unchanged. */
typedef struct clipboard_probe {
    thrd_t controller;
    unsigned reads, writes;
    bool wrong_thread, written;
    gty_status failure;
} clipboard_probe;
static gty_status clipboard_read(void *context, stl_allocator allocator, size_t maximum, gty_owned_bytes *out) {
    clipboard_probe *probe = context;
    ++probe->reads;
    if (!thrd_equal(probe->controller, thrd_current())) probe->wrong_thread = true;
    if (maximum != GTY_OSC52_MAX_TEXT_BYTES || !probe->written) return GTY_INVALID_DATA;
    return gty_owned_bytes_copy(allocator, vstr_from_cstr("\xe4\xb8\xad\xe6\x96\x87"), maximum, out);
}
static gty_status clipboard_write(void *context, vstr text) {
    clipboard_probe *probe = context;
    ++probe->writes;
    if (!thrd_equal(probe->controller, thrd_current())) probe->wrong_thread = true;
    probe->written = vstr_eq(text, vstr_from_cstr("\xe4\xb8\xad\xe6\x96\x87"));
    if (!probe->written) return GTY_INVALID_DATA;
    return probe->failure;
}
CMETA_IMPLEMENTS(gty_clipboard_port, clipboard_test_port, 0u, .read = clipboard_read, .write = clipboard_write);

suite("native POSIX Session provider without a graphics host") {
    static gty_count_budget sessions, threads;
    static gty_count_reservation session_group, thread_group;
    static gty_session_registry *registry;
    static gty_session *session;
    static gty_render_state state;
    static gty_session_link_list links;
    static gty_owned_bytes archive;
    static session_memory memory;
    static stl_allocator allocator;
    static int host_identity;
    static gty_session_backend backend;
    before_each() {
        memory.probe = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        if (mtx_init(&memory.lock, mtx_plain) != thrd_success) abort();
        allocator = (stl_allocator){&memory,session_allocate,session_deallocate};
        state = (gty_render_state){0};
        links = (gty_session_link_list){0};
        archive = (gty_owned_bytes){0};
        check_equal(gty_count_budget_init(&sessions,1u),GTY_OK);
        check_equal(gty_count_budget_init(&threads,GTY_TERMIO_RUNTIME_THREADS),GTY_OK);
        check_equal(gty_session_registry_create(&sessions,&allocator,&registry),GTY_OK);
        check_equal(gty_count_budget_reserve(&sessions,1u,&session_group),GTY_OK);
        check_equal(gty_count_budget_reserve(&threads,GTY_TERMIO_RUNTIME_THREADS,&thread_group),GTY_OK);
        backend = gty_native_session_backend(&host_identity);
    }
    after_each() {
        gty_session_links_reset(&links);
        gty_owned_bytes_destroy(&archive);
        gty_render_state_destroy(&state);
        gty_session_destroy(session); session = NULL;
        gty_count_reservation_cancel(&session_group);
        gty_count_reservation_cancel(&thread_group);
        gty_session_registry_destroy(registry); registry = NULL;
        check_equal(sessions.used, UINT64_C(0));
        check_equal(threads.used, UINT64_C(0));
        gty_count_budget_destroy(&sessions);
        gty_count_budget_destroy(&threads);
        check_equal(memory.probe.used, (size_t)0u);
        check_equal(memory.probe.live, (size_t)0u);
        mtx_destroy(&memory.lock);
    }
    it("admits one actual worker and routes real PTY operations through Session until retirement") {
        char *argv[] = {"cleartty-posix-child", "session-state", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const gty_session_options options = {
            .cols=80u,.rows=24u,.history_rows=32u,.cell_width=8u,.cell_height=16u,
            .directory=vstr_from_cstr("/"),.cursor_style=GTY_CURSOR_DEFAULT_STYLE,
            .colors=gty_terminal_colors_defaults(),.launch_kind=GTY_SESSION_LAUNCH_POSIX,
            .posix={CLEARTTY_POSIX_PTY_CHILD,argv,envp}
        };
        check_true(gty_session_backend_valid(&backend));
        uint64_t demand = 0u;
        check_equal(gty_session_backend_runtime_threads(&backend,&demand),GTY_OK);
        check_equal(demand,UINT64_C(1));
        gty_count_reservation_cancel(&thread_group);
        const size_t calls = memory.probe.calls;
        check_equal(gty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),GTY_INVALID_STATE);
        check_null(session);
        check_equal(memory.probe.calls,calls);
        check_equal(gty_session_registry_used(registry),(size_t)0u);
        check_equal(session_group.remaining,UINT64_C(1));
        check_equal(gty_count_budget_reserve(&threads,1u,&thread_group),GTY_OK);

        check_equal(gty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),GTY_OK);
        check_not_null(session);
        const gty_session_token id = gty_session_identity(session);
        gty_session *resolved = NULL;
        check_equal(gty_session_registry_lookup(registry,id,&resolved),GTY_OK);
        check_true(resolved==session);
        check_equal(sessions.used,UINT64_C(1)); check_equal(threads.used,UINT64_C(1));
        check_equal(gty_render_state_init(allocator,&state,24u,80u),GTY_OK);
        gty_termio *borrowed = gty_session_io(session);
        check_not_null(borrowed);
        check_equal(worker_until_text(borrowed,&state,0u,"SESSION-READY"),GTY_OK);
        char text[128];
        size_t length;
        uint64_t generation;
        check_equal(gty_session_copy_title(session,text,sizeof(text),&length,&generation),GTY_OK);
        check_equal(text,"POSIX Session");
        vstr directory;
        check_equal(gty_session_launch_directory(session,&directory),GTY_OK);
        check_true(vstr_eq(directory,vstr_from_cstr("/")));
        gty_shell_directory shell;
        check_equal(gty_session_directory(session,&shell),GTY_OK);
        check_equal(shell.path,"/session path");
        gty_progress progress;
        check_equal(gty_session_progress(session,&progress),GTY_OK);
        check_equal(progress.percent,(uint8_t)42);
        uint32_t row,col;
        check_equal(gty_session_dimensions(session,&row,&col),GTY_OK);
        check_equal(row,24u); check_equal(col,80u);
        check_equal(gty_session_selection_begin_unit(session,3u,1u,GTY_SELECT_WORD),GTY_OK);
        check_equal(gty_session_selection_end(session),GTY_OK);
        check_equal(gty_session_copy_for_clipboard(session,text,sizeof(text),&length),GTY_OK);
        check_equal(text,"LINK");
        check_equal(gty_session_copy_hyperlink(session,3u,0u,text,sizeof(text),&length,&generation),GTY_OK);
        check_equal(text,"https://example.org/osc");
        check_equal(gty_session_links_capture(session,&links),GTY_OK);
        check_equal(links.snapshot->count,(size_t)2u);
        gty_session_links_reset(&links);

        const uint8_t attributes[] = {0u,1u};
        check_equal(gty_session_preedit(session,vstr_from_cstr("ab"),attributes,2u,1u),GTY_OK);
        check_equal(gty_session_ime_cursor(session,&row,&col),GTY_OK);
        check_equal(row,0u); check_equal(col,14u);
        size_t copied;
        check_equal(gty_termio_sync_render_state(borrowed,&state,&copied),GTY_OK);
        check_true(state.has_preedit);
        check_equal(gty_session_preedit(session,(vstr){0},NULL,0u,0u),GTY_OK);
        unsigned access = 0u;
        const gty_clipboard_port clipboard = denied_clipboard_as_gty_clipboard_port(&access);
        check_equal(gty_session_service_clipboard(session,&clipboard),GTY_OK);
        check_equal(access,0u);
        gty_notification notification = {.duration_ms=99u};
        check_equal(gty_session_notification(session,&notification),GTY_TIMEOUT);
        check_equal(notification.duration_ms,UINT64_C(99));
        uint32_t code = 99u;
        check_equal(gty_session_poll_exit(session,&code),GTY_TIMEOUT); check_equal(code,99u);
        gty_vt_input_modes modes;
        check_equal(gty_session_input_modes(session,&modes),GTY_OK); check_true(modes.bracketed_paste);
        check_equal(gty_session_enqueue_paste(session,vstr_from_cstr("xyz")),GTY_OK);
        check_equal(worker_until_text(borrowed,&state,1u,"PLAIN-READY"),GTY_OK);
        check_equal(gty_session_enqueue_input(session,vstr_from_cstr("abc")),GTY_OK);
        gty_status execution;
        check_equal(gty_posix_termio_worker_join(borrowed,&execution),GTY_OK);
        check_equal(execution,GTY_OK);
        check_equal(gty_posix_termio_worker_wait_exit(borrowed,&code),GTY_OK);
        check_equal(gty_session_poll_exit(session,&code),GTY_OK); check_equal(code,23u);
        check_equal(gty_session_copy_transcript(allocator,session,4096u,&archive),GTY_OK);
        check_true(strstr(archive.bytes.data,"SESSION-DONE")!=NULL);
        check_equal(gty_session_registry_used(registry),(size_t)1u);
        check_equal(sessions.used,UINT64_C(1)); check_equal(threads.used,UINT64_C(1));
        borrowed = NULL;
        gty_render_state_destroy(&state);
        gty_session_destroy(session); session = NULL;
        resolved = NULL;
        check_equal(gty_session_registry_lookup(registry,id,&resolved),GTY_INVALID_STATE);
        check_equal(gty_session_registry_used(registry),(size_t)0u);
        check_equal(sessions.used,UINT64_C(0)); check_equal(threads.used,UINT64_C(0));
    }

    for (unsigned fail_port = 0u; fail_port < 2u; ++fail_port) {
    it("services actual OSC52 on the controller without paste framing or retry failure=%u", fail_port) {
        char *argv[] = {"cleartty-posix-child", "clipboard", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const gty_session_options options = {
            .cols=80u,.rows=24u,.history_rows=32u,.cell_width=8u,.cell_height=16u,
            .directory=vstr_from_cstr("/"),.cursor_style=GTY_CURSOR_DEFAULT_STYLE,
            .colors=gty_terminal_colors_defaults(),.launch_kind=GTY_SESSION_LAUNCH_POSIX,
            .posix={CLEARTTY_POSIX_PTY_CHILD,argv,envp},
            .clipboard_permissions=GTY_OSC52_READ | GTY_OSC52_WRITE
        };
        check_equal(gty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),GTY_OK);
        gty_termio *borrowed = gty_session_io(session);
        check_equal(gty_render_state_init(allocator,&state,24u,80u),GTY_OK);
        check_equal(worker_until_text(borrowed,&state,0u,"CLIP-READY"),GTY_OK);
        clipboard_probe probe = {.controller=thrd_current(),
            .failure=fail_port != 0u ? GTY_IO_ERROR : GTY_OK};
        const gty_clipboard_port port = clipboard_test_port_as_gty_clipboard_port(&probe);
        check_equal(gty_session_service_clipboard(session,&port),probe.failure);
        check_equal(probe.writes,1u); check_equal(probe.reads,0u);
        check_true(probe.written); check_false(probe.wrong_thread);
        if (fail_port != 0u) {
            check_equal(gty_session_service_clipboard(session,&port),GTY_IO_ERROR);
            check_equal(probe.writes,1u); check_equal(probe.reads,0u);
            check_equal(gty_session_enqueue_input(session,vstr_from_cstr("!")),GTY_IO_ERROR);
            gty_status execution;
            check_equal(gty_posix_termio_worker_join(borrowed,&execution),GTY_OK);
            check_equal(execution,GTY_IO_ERROR);
        } else {
            check_equal(gty_session_service_clipboard(session,&port),GTY_OK);
            check_equal(probe.reads,1u); check_false(probe.wrong_thread);
            check_equal(worker_until_text(borrowed,&state,1u,"CLIP-CHECKED"),GTY_OK);
            check_equal(gty_session_service_clipboard(session,&port),GTY_OK);
            check_equal(probe.reads,1u); check_equal(probe.writes,1u);
            check_equal(gty_session_enqueue_input(session,vstr_from_cstr("!")),GTY_OK);
            gty_status execution;
            uint32_t code;
            check_equal(gty_posix_termio_worker_join(borrowed,&execution),GTY_OK);
            check_equal(execution,GTY_OK);
            check_equal(gty_posix_termio_worker_wait_exit(borrowed,&code),GTY_OK);
            check_equal(code,23u);
        }
        /* Fixture teardown ends all borrows, joins/retires and checks the
         * selected allocator, including the still-pending query on failure. */
    }
    }


    it("delivers real OSC desktop and command notices in FIFO order through normal EOF") {
        char *argv[] = {"cleartty-posix-child", "notices", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const gty_session_options options = {
            .cols=80u,.rows=24u,.history_rows=32u,.cell_width=8u,.cell_height=16u,
            .directory=vstr_from_cstr("/"),.cursor_style=GTY_CURSOR_DEFAULT_STYLE,
            .colors=gty_terminal_colors_defaults(),.launch_kind=GTY_SESSION_LAUNCH_POSIX,
            .posix={CLEARTTY_POSIX_PTY_CHILD,argv,envp},
            .notifications={.desktop=true,.command_finished=GTY_NOTIFICATION_UNFOCUSED}
        };
        check_equal(gty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),GTY_OK);
        gty_termio *borrowed = gty_session_io(session);
        check_equal(gty_render_state_init(allocator,&state,24u,80u),GTY_OK);
        check_equal(worker_until_text(borrowed,&state,0u,"NOTICE-READY"),GTY_OK);
        gty_notification value;
        check_equal(gty_session_notification(session,&value),GTY_OK);
        check_equal(value.kind,GTY_NOTIFICATION_DESKTOP);
        check_equal(value.body,"first");
        check_false(value.unfocused_only);
        check_equal(gty_session_notification(session,&value),GTY_TIMEOUT);
        check_equal(value.body,"first");
        check_equal(gty_session_enqueue_input(session,vstr_from_cstr("!")),GTY_OK);
        gty_status execution;
        uint32_t code;
        check_equal(gty_posix_termio_worker_join(borrowed,&execution),GTY_OK);
        check_equal(execution,GTY_OK);
        check_equal(gty_posix_termio_worker_wait_exit(borrowed,&code),GTY_OK);
        check_equal(code,23u);
        check_equal(gty_session_notification(session,&value),GTY_OK);
        check_equal(value.kind,GTY_NOTIFICATION_DESKTOP);
        check_equal(value.title,"\xe4\xb8\xad\xf0\x9f\x98\x80");
        check_equal(value.body,"second;body");
        check_equal(gty_session_notification(session,&value),GTY_OK);
        check_equal(value.kind,GTY_NOTIFICATION_COMMAND);
        check_true(value.unfocused_only); check_true(value.exit_known);
        check_equal(value.exit_status,INT64_C(-7));
        check_equal(gty_session_notification(session,&value),GTY_TIMEOUT);
        check_equal(value.exit_status,INT64_C(-7));
        size_t copied;
        check_equal(gty_termio_sync_render_state(borrowed,&state,&copied),GTY_OK);
        check_true(matches(&state,3u,"NOTICE-DONE"));
    }


    for (unsigned enabled = 0u; enabled < 2u; ++enabled) {
    it("negotiates only the admitted Kitty capability and sends exact normalized events through a real Session enabled=%u", enabled) {
        char *argv[] = {"cleartty-posix-child", enabled != 0u ? "keyboard" : "keyboard-disabled", "/", NULL};
        char *envp[] = {"CLEARTTY_PTY_MARKER=explicit environment", "TERM=xterm-256color", NULL};
        const gty_session_options options = {
            .cols=80u,.rows=24u,.history_rows=32u,.cell_width=8u,.cell_height=16u,
            .directory=vstr_from_cstr("/"),.cursor_style=GTY_CURSOR_DEFAULT_STYLE,
            .colors=gty_terminal_colors_defaults(),.launch_kind=GTY_SESSION_LAUNCH_POSIX,
            .posix={CLEARTTY_POSIX_PTY_CHILD,argv,envp},
            .keyboard_protocol=enabled != 0u
        };
        check_equal(gty_session_create(allocator,registry,&session_group,&thread_group,
            backend,&options,&session),GTY_OK);
        gty_termio *borrowed = gty_session_io(session);
        check_equal(gty_render_state_init(allocator,&state,24u,80u),GTY_OK);
        check_equal(worker_until_text(borrowed,&state,0u,enabled != 0u ? "KEY-READY" : "KEY-DISABLED"),GTY_OK);
        gty_vt_input_modes modes;
        check_equal(gty_session_input_modes(session,&modes),GTY_OK);
        check_equal(modes.keyboard_flags,enabled != 0u ? (uint8_t)GTY_KBD_FLAGS : (uint8_t)0u);
        if (enabled != 0u) {
            check_true(modes.application_cursor); check_true(modes.bracketed_paste);
            char packet[128];
            gty_keyboard_result result;
            gty_keyboard_event event = {.key='a',.shifted_key='A',.base_key='a',
                .modifiers=GTY_KBD_SHIFT,.type=GTY_KBD_REPEAT,.text_key=true,.text=vstr_from_cstr("A")};
            check_equal(gty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),GTY_OK);
            check_equal(result.route,GTY_KBD_PACKET);
            check_equal(gty_session_enqueue_input(session,vstr_from_buf(packet,result.length)),GTY_OK);
            event.type = GTY_KBD_RELEASE; event.text = (vstr){0};
            check_equal(gty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),GTY_OK);
            check_equal(result.route,GTY_KBD_PACKET);
            check_equal(gty_session_enqueue_input(session,vstr_from_buf(packet,result.length)),GTY_OK);
            event = (gty_keyboard_event){.key=0u,.type=GTY_KBD_PRESS,.text_key=true,
                .text=vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80")};
            check_equal(gty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),GTY_OK);
            check_equal(result.route,GTY_KBD_PACKET);
            check_equal(gty_session_enqueue_input(session,vstr_from_buf(packet,result.length)),GTY_OK);
            check_equal(worker_until_text(borrowed,&state,1u,"KEY-EVENTS"),GTY_OK);
            check_equal(gty_termio_resize(borrowed,101u,37u),GTY_OK);
            check_equal(gty_session_input_modes(session,&modes),GTY_OK);
            check_equal(modes.keyboard_flags,(uint8_t)GTY_KBD_FLAGS);
            uint32_t rows,cols;
            check_equal(gty_session_dimensions(session,&rows,&cols),GTY_OK);
            check_equal(rows,37u); check_equal(cols,101u);
            gty_render_state_destroy(&state);
            check_equal(gty_render_state_init(allocator,&state,37u,101u),GTY_OK);
            check_equal(gty_session_enqueue_input(session,vstr_from_cstr("g")),GTY_OK);
            check_equal(worker_until_text(borrowed,&state,0u,"KEY-RESET"),GTY_OK);
            check_equal(gty_session_input_modes(session,&modes),GTY_OK);
            check_equal(modes.keyboard_flags,(uint8_t)0u);
        }
        check_equal(gty_session_enqueue_input(session,vstr_from_cstr("z")),GTY_OK);
        gty_status execution;
        uint32_t code;
        check_equal(gty_posix_termio_worker_join(borrowed,&execution),GTY_OK);
        check_equal(execution,GTY_OK);
        check_equal(gty_posix_termio_worker_wait_exit(borrowed,&code),GTY_OK);
        check_equal(code,23u);
    }
    }

}
