/* Exercise the real worker and its private native request port; fault adapters
 * below only replace completion notification, never worker execution. */
#include "../src/platform/win32/render_thread_win32.c"
#include <tinytest.h>
#include <windows.h>
#include <string.h>
#include "allocation_fixture.h"
#include "sync_output_fixture.h"
#include "../src/platform/win32/termio_win32.c"
#include "termio_output_fixture.h"

typedef struct render_probe {
    size_t enter_count;
    size_t exit_count;
    size_t begin_count;
    size_t submit_count;
    size_t present_count;
    size_t fail_after_present;
    size_t upload_count;
    volatile LONG64 uploads_seen; /* Safe live observation; other counters need join. */
    size_t last_cell_count;
    cleartty_status enter_status;
    bool healthy;
    DWORD owner_thread;
    uint32_t snapshot_rows, snapshot_cols;
    size_t resize_count;
    DWORD resize_owner;
    cleartty_status resize_status;
    size_t update_count, updated_snapshots;
    DWORD update_owner;
    cleartty_status update_status;
    cleartty_pass last_pass;
    cleartty_cell composite_left, composite_gap, composite_right;
    uint32_t composite_cursor_col;
    cleartty_cell before_caret;
    volatile LONG image_colors;
    volatile LONG published_first;
} render_probe;

static cleartty_status probe_enter(void *context) {
    render_probe *probe = (render_probe *)context;
    ++probe->enter_count;
    probe->owner_thread = GetCurrentThreadId();
    return probe->enter_status;
}

static void probe_exit(void *context) {
    render_probe *probe = (render_probe *)context;
    ++probe->exit_count;
}

static cleartty_status probe_upload(void *context, const cleartty_cell_text *cells,
                               size_t count) {
    render_probe *probe = (render_probe *)context;
    ++probe->upload_count;
    InterlockedIncrement64(&probe->uploads_seen);
    probe->last_cell_count = count;
    if (count != 0u && cells == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return CLEARTTY_OK;
}

static bool probe_begin(void *context) {
    render_probe *probe = (render_probe *)context;
    ++probe->begin_count;
    return probe->healthy && (probe->fail_after_present == 0u ||
        probe->present_count < probe->fail_after_present);
}

static bool wait_for_ready_copy(cleartty_termio *termio) {
    static const char expected[] = "cleartty-ready";
    ULONGLONG deadline = GetTickCount64() + 5000u;
    /* Non-destructive read: the render worker remains the sole damage consumer. */
    do {
        char text[256];
        size_t length = 0u, index;
        if (cleartty_termio_copy_text(termio, text, sizeof(text), &length) != CLEARTTY_OK) return false;
        for (index = 0u; length >= sizeof(expected) - 1u &&
             index <= length - (sizeof(expected) - 1u); ++index) {
            if (memcmp(text + index, expected, sizeof(expected) - 1u) == 0) return true;
        }
        Sleep(5u);
    } while (GetTickCount64() < deadline);
    return false;
}

static bool wait_for_render_quiet(cleartty_render_thread *thread, uint32_t quiet_ms) {
    ULONGLONG deadline = GetTickCount64() + 5000u;
    /* Resize can make ConPTY repaint asynchronously after the control ack.
     * Observe that real damage rather than assuming a quiet pipe immediately. */
    do {
        cleartty_render_thread_stats stats;
        cleartty_status status;
        if (cleartty_render_thread_get_stats(thread, &stats) != CLEARTTY_OK) return false;
        status = cleartty_render_thread_wait_presented(thread, stats.frames_presented, quiet_ms);
        if (status == CLEARTTY_TIMEOUT) return true;
        if (status != CLEARTTY_OK) return false;
    } while (GetTickCount64() < deadline);
    return false;
}

static void probe_submit(void *context, const cleartty_pass *pass) {
    render_probe *probe = (render_probe *)context;
    ++probe->submit_count;
    probe->last_pass = *pass;
}

static void probe_present(void *context) {
    render_probe *probe = (render_probe *)context;
    ++probe->present_count;
}

static cleartty_status probe_snapshot(void *context, const cleartty_render_state *state) {
    render_probe *probe = context;
    probe->snapshot_rows = state->rows;
    probe->snapshot_cols = state->cols;
    for (size_t i = 0u; i < state->images.count; ++i) {
        uint32_t width, height;
        const uint8_t *pixels = cleartty_image_pixels_data(state->images.draws[i].pixels, &width, &height);
        if (pixels == NULL || width != 1u || height != 1u) return CLEARTTY_INVALID_DATA;
        LONG color = pixels[0] == 255u ? 1L : pixels[1] == 255u ? 2L : pixels[2] == 255u ? 4L : 0L;
        InterlockedOr(&probe->image_colors, color);
    }
    probe->before_caret = state->cells[(size_t)state->cursor_row * state->cols +
        (state->cursor_col == 0u ? 0u : state->cursor_col - 1u)];
    if (state->cols == 161u) {
        probe->composite_left = state->cells[0];
        probe->composite_gap = state->cells[80];
        probe->composite_right = state->cells[81];
        probe->composite_cursor_col = state->cursor_col;
    }
    InterlockedExchange(&probe->published_first,(LONG)state->cells[0].codepoint);
    return CLEARTTY_OK;
}



static cleartty_status probe_resize(void *context, uint32_t cols, uint32_t rows) {
    render_probe *probe = context;
    (void)cols; (void)rows;
    ++probe->resize_count;
    probe->resize_owner = GetCurrentThreadId();
    return probe->resize_status;
}

static cleartty_status probe_update(void *context, void *candidate, uint32_t cols, uint32_t rows) {
    render_probe *probe = context;
    (void)candidate; (void)cols; (void)rows;
    ++probe->update_count;
    probe->update_owner = GetCurrentThreadId();
    return probe->update_status;
}

static cleartty_status probe_updated_snapshot(void *context, const cleartty_render_state *state) {
    render_probe *probe = context;
    ++probe->updated_snapshots;
    return probe_snapshot(context, state);
}

static uint32_t probe_deadline(void *context) {
    const render_probe *probe = context;
    return probe->present_count < 4u ? 5u : UINT32_MAX;
}

static uint32_t probe_invalid_deadline(void *context) { (void)context; return 0u; }

static cleartty_status request_fault_wait(void *self, cleartty_render_ack *out) {
    cleartty_status status = render_native_wait(self, out);
    if (status != CLEARTTY_OK) return status;
    return out->status == CLEARTTY_OK ? CLEARTTY_DEPENDENCY_ERROR : out->status;
}
static cleartty_status request_fault_wake_after_ack(void *self) {
    cleartty_render_ack ack;
    cleartty_status status = render_native_wake(self);
    if (status != CLEARTTY_OK) return status;
    status = render_native_wait(self, &ack);
    if (status != CLEARTTY_OK) return status;
    return ack.status == CLEARTTY_OK ? CLEARTTY_IO_ERROR : ack.status;
}

suite("native worker explicit allocation") {
    static allocation_probe storage;
    static render_probe probe;
    static cleartty_render_thread_backend backend;
    static cleartty_render_thread *worker;
    static cleartty_termio *io;
    before_each() {
        storage = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        probe = (render_probe){.healthy = true}; worker = NULL; io = NULL;
        backend = (cleartty_render_thread_backend){
            .frame = {&probe, probe_begin, probe_submit, probe_present},
            .thread_enter = probe_enter, .thread_exit = probe_exit, .resize = probe_resize};
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &io), CLEARTTY_OK);
    }
    after_each() {
        cleartty_render_thread_destroy(worker); worker = NULL;
        cleartty_termio_destroy(io); io = NULL;
        check_equal(storage.used, (size_t)0u); check_equal(storage.live, (size_t)0u);
    }
    for (size_t failure = 1u; failure <= 10u; ++failure) {
    it("joins and releases selected storage after startup allocation failure point=%zu", failure) {
        storage.fail_at = failure;
        const cleartty_render_layout layout = {.cols = 80u, .rows = 24u, .count = 1u,
            .panes = {{io, 0u, 0u, 80u, 24u}}};
        check_equal(cleartty_render_thread_create_layout(allocation_probe_allocator(&storage), &layout,
            &backend, 0u, &worker), CLEARTTY_OUT_OF_MEMORY);
        check_null(worker); check_equal(storage.calls, failure);
        check_equal(storage.used, (size_t)0u); check_equal(storage.live, (size_t)0u);
        check_equal(probe.enter_count, probe.exit_count);
    }
    }
    it("copies the allocator and retains its context through actual worker resize and join") {
        stl_allocator selected = allocation_probe_allocator(&storage);
        const cleartty_render_layout layout = {.cols = 80u, .rows = 24u, .count = 1u,
            .panes = {{io, 0u, 0u, 80u, 24u}}};
        check_equal(cleartty_render_thread_create_layout(selected, &layout, &backend, 0u, &worker), CLEARTTY_OK);
        selected = (stl_allocator){0}; /* The descriptor itself is not borrowed. */
        uint64_t frame;
        const cleartty_render_layout resized = {.cols = 81u, .rows = 25u, .count = 1u,
            .panes = {{io, 0u, 0u, 81u, 25u}}};
        check_equal(cleartty_render_thread_set_layout(worker, &resized, NULL, &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_stop(worker), CLEARTTY_OK);
        check_greater(storage.calls, (size_t)10u); check_greater(storage.used, (size_t)0u);
        check_equal(probe.enter_count, (size_t)1u); check_equal(probe.exit_count, (size_t)1u);
        cleartty_render_thread_destroy(worker); worker = NULL;
        check_equal(storage.used, (size_t)0u);
    }
}

suite("native worker notification failure") {
    static cleartty_render_thread *worker;
    static cleartty_termio *io;
    static render_probe probe;
    static cleartty_render_thread_backend backend;
    before_each() {
        worker = NULL; io = NULL;
        probe = (render_probe){.healthy = true};
        backend = (cleartty_render_thread_backend){
            .frame = {&probe, probe_begin, probe_submit, probe_present},
            .thread_enter = probe_enter, .thread_exit = probe_exit};
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &io), CLEARTTY_OK);
        check_true(wait_for_ready_copy(io));
        worker = calloc(1u, sizeof(*worker)); check_not_null(worker);
        worker->allocator = cleartty_heap_allocator();
        worker->requests.source = io; worker->enter_status = CLEARTTY_INVALID_STATE;
        worker->force_redraw = 1;
        check_equal(cleartty_render_scene_init(cleartty_heap_allocator(), &worker->scene,
            cleartty_native_render_source_backend(worker), io), CLEARTTY_OK);
        check_equal(cleartty_render_pipeline_init(cleartty_heap_allocator(), &worker->pipeline, &backend, 24u, 80u), CLEARTTY_OK);
    }
    after_each() {
        if (worker != NULL && worker->thread == NULL)
            InterlockedExchange(&worker->lifecycle, CLEARTTY_RENDER_WORKER_STOPPED);
        cleartty_render_thread_destroy(worker); worker = NULL;
        cleartty_termio_destroy(io); io = NULL;
    }
    it("returns the actual failed ready signal through worker termination without a second signal") {
        /* A semaphore is a valid unsignalled wait target but SetEvent rejects it.
         * Both handles remain owned/alive; no invalid-handle close race or shim. */
        worker->ready_event = CreateSemaphoreW(NULL, 0, 1, NULL);
        worker->presented_event = CreateEventW(NULL, FALSE, FALSE, NULL);
        check_not_null(worker->ready_event); check_not_null(worker->presented_event);
        worker->lifecycle = CLEARTTY_RENDER_WORKER_RUNNING;
        worker->thread = CreateThread(NULL, 0u, render_thread_main, worker, 0u, NULL);
        check_not_null(worker->thread);
        check_equal(render_native_wait_startup(worker), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(cleartty_render_thread_stop(worker), CLEARTTY_OK); check_null(worker->thread);
        check_true(worker->worker.started); check_false(worker->worker.ready);
        check_equal(cleartty_render_thread_last_status(worker), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(probe.enter_count, (size_t)1u); check_equal(probe.exit_count, (size_t)1u);
        check_equal(probe.present_count, (size_t)0u);
        check_equal(WaitForSingleObject(worker->ready_event, 0u), (DWORD)WAIT_TIMEOUT);
    }
    for (unsigned cold = 0u; cold < 2u; ++cold) {
    it("ends startup or presentation wait after an actual frame signal failure, cold=%u", cold) {
        worker->ready_event = CreateEventW(NULL, TRUE, FALSE, NULL);
        worker->presented_event = CreateSemaphoreW(NULL, 0, 1, NULL);
        check_not_null(worker->ready_event); check_not_null(worker->presented_event);
        if (cold != 0u) {
            worker->requests.layout = true;
            worker->next_change.layout = (cleartty_render_layout){.cols = 80u, .rows = 24u, .count = 1u};
            worker->next_change.layout.panes[0] = (cleartty_render_pane){io, 0u, 0u, 80u, 24u};
        }
        worker->lifecycle = CLEARTTY_RENDER_WORKER_RUNNING;
        worker->thread = CreateThread(NULL, 0u, render_thread_main, worker, 0u, NULL);
        check_not_null(worker->thread);
        check_equal(render_native_wait_startup(worker), cold != 0u ? CLEARTTY_DEPENDENCY_ERROR : CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(worker, UINT64_MAX, 5000u), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(cleartty_render_thread_stop(worker), CLEARTTY_OK); check_null(worker->thread);
        check_equal(cleartty_render_thread_last_status(worker), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(probe.enter_count, (size_t)1u); check_equal(probe.exit_count, (size_t)1u);
        check_equal(probe.present_count, (size_t)1u);
        cleartty_render_thread_stats stats; check_equal(cleartty_render_thread_get_stats(worker, &stats), CLEARTTY_OK);
        check_equal(stats.frames_presented, UINT64_C(1)); /* Completed frame stays a fact. */
        check_equal(worker->worker.ready, cold == 0u);
        check_equal(WaitForSingleObject(worker->presented_event, 0u), (DWORD)WAIT_TIMEOUT);
    }
    }
}

suite("persistent render worker reconfiguration") {
    static cleartty_termio *termio;
    static cleartty_termio *other;
    static cleartty_render_state clean;
    static cleartty_render_thread *thread;
    static render_probe probes[3];
    static cleartty_render_thread_backend backends[3];

    before_each() {
        size_t index;
        for (index = 0u; index < 3u; ++index) {
            probes[index] = (render_probe){.enter_status = CLEARTTY_OK, .healthy = true};
            backends[index] = (cleartty_render_thread_backend){
                .frame = {&probes[index], probe_begin, probe_submit, probe_present},
                .upload_cells = probe_upload, .thread_enter = probe_enter,
                .thread_exit = probe_exit, .upload_snapshot = probe_snapshot,
                .resize = probe_resize, .update = probe_update
            };
        }
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &termio), CLEARTTY_OK);
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backends[0],
            UINT32_C(0x000000ff), &thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, 0u, 5000u), CLEARTTY_OK);
    }
    after_each() {
        cleartty_render_thread_destroy(thread); thread = NULL;
        cleartty_render_state_destroy(&clean);
        cleartty_termio_destroy(other); other = NULL;
        cleartty_termio_destroy(termio); termio = NULL;
    }

    for (unsigned completion = 0u; completion < 2u; ++completion) {
    for (unsigned layout = 0u; layout < 2u; ++layout) {
    it("joins a committed source switch before returning a completion fault, wake=%u layout=%u", completion, layout) {
        uint64_t after = UINT64_C(987654);
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &other), CLEARTTY_OK);
        check_true(wait_for_ready_copy(termio)); check_true(wait_for_ready_copy(other));
        cleartty_render_change change = {.kind = CLEARTTY_RENDER_CHANGE_SOURCE,
            .cols = 80u, .rows = 24u, .source = other};
        if (layout != 0u) {
            change.kind = CLEARTTY_RENDER_CHANGE_LAYOUT;
            change.layout = (cleartty_render_layout){.cols = 80u, .rows = 24u, .count = 1u};
            change.layout.panes[0] = (cleartty_render_pane){other, 0u, 0u, 80u, 24u};
        }
        cleartty_render_request_backend_vtable table = render_native_request_vtable;
        if (completion != 0u) table.wake = request_fault_wake_after_ack;
        else table.wait = request_fault_wait;
        check_equal(cleartty_render_request_execute(&thread->requests,
            cleartty_render_request_backend_bind(thread, &table), &thread->pipeline.backend,
            &change, &after), completion != 0u ? CLEARTTY_IO_ERROR : CLEARTTY_DEPENDENCY_ERROR);
        check_equal(after, UINT64_C(987654)); check_null(thread->thread);
        check_equal(InterlockedCompareExchange(&thread->lifecycle, 0, 0), (LONG)CLEARTTY_RENDER_WORKER_STOPPED);
        check_equal((void *)thread->scene.source, (void *)other); /* Real apply completed before the injected error. */
        check_equal((void *)thread->requests.source, (void *)termio); check_false(thread->requests.layout);
        check_false(thread->requests.active); check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        cleartty_render_thread_destroy(thread); thread = NULL;
        check_equal(probes[0].exit_count, (size_t)1u);
        check_true(wait_for_ready_copy(other)); /* Candidate IO is still owned by this fixture. */
        cleartty_termio_destroy(other); other = NULL;
    }
    }
    }

    it("keeps observed completed frames valid after stop but rejects unfulfilled barriers") {
        cleartty_render_thread_stats stats;
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_get_stats(thread, &stats), CLEARTTY_OK);
        check_greater(stats.frames_presented, UINT64_C(0));
        check_equal(cleartty_render_thread_wait_presented(thread, stats.frames_presented - 1u, 0u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, stats.frames_presented, 0u), CLEARTTY_INVALID_STATE);
        uint64_t after = UINT64_C(987654);
        check_equal(cleartty_render_thread_request_frame(thread, &after), CLEARTTY_INVALID_STATE);
        check_equal(after, UINT64_C(987654)); check_null(thread->thread);
    }
    it("rejects redraw on a recorded error before native stopped publication") {
        check_true(wait_for_ready_copy(termio)); check_true(wait_for_render_quiet(thread, 40u));
        check_equal(InterlockedCompareExchange(&thread->lifecycle, 0, 0), (LONG)CLEARTTY_RENDER_WORKER_RUNNING);
        render_thread_fail(thread, CLEARTTY_IO_ERROR); /* Existing atomic first-error authority. */
        uint64_t after = UINT64_C(987654);
        check_equal(cleartty_render_thread_request_frame(thread, &after), CLEARTTY_IO_ERROR);
        check_equal(after, UINT64_C(987654));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_last_status(thread), CLEARTTY_IO_ERROR);
        check_equal(probes[0].exit_count, (size_t)1u);
    }

    it("joins exactly once before destruction and leaves the borrowed terminal owned by its caller") {
        check_true(wait_for_ready_copy(termio));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].enter_count, (size_t)1u); check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        cleartty_render_thread_destroy(thread); thread = NULL;
        check_equal(probes[0].exit_count, (size_t)1u);
        uint32_t rows, cols; check_equal(cleartty_termio_dimensions(termio, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(24)); check_equal(cols, UINT32_C(80));
        check_true(wait_for_ready_copy(termio));
    }

    for (unsigned failing = 0u; failing < 2u; ++failing) {
    it("starts with the complete composite layout before any frame and joins failed entry failing=%u",failing) {
        cleartty_render_thread_destroy(thread); thread = NULL; check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u,24u,vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""),&other),CLEARTTY_OK); check_true(wait_for_ready_copy(termio)); check_true(wait_for_ready_copy(other));
        cleartty_render_layout layout = {.cols = 161u,.rows = 24u,.count = 2u,.focused = 1u}; layout.panes[0] = (cleartty_render_pane){termio,0u,0u,80u,24u}; layout.panes[1] = (cleartty_render_pane){other,81u,0u,80u,24u}; probes[1].enter_status = failing ? CLEARTTY_DEPENDENCY_ERROR : CLEARTTY_OK;
        check_equal(cleartty_render_thread_create_layout(cleartty_heap_allocator(), &layout,&backends[1],UINT32_C(0x000000ff),&thread),failing ? CLEARTTY_DEPENDENCY_ERROR : CLEARTTY_OK);
        if (failing) { check_null(thread); check_equal(probes[1].enter_count,(size_t)1u); check_equal(probes[1].exit_count,(size_t)0u); check_equal(probes[1].begin_count,(size_t)0u); }
        else { cleartty_render_thread_stats stats; check_equal(cleartty_render_thread_get_stats(thread,&stats),CLEARTTY_OK); check_true(stats.frames_presented > 0u); check_equal(cleartty_render_thread_stop(thread),CLEARTTY_OK); check_equal(probes[1].snapshot_cols,161u); check_equal(probes[1].snapshot_rows,24u); check_equal(probes[1].enter_count,(size_t)1u); check_equal(probes[1].exit_count,(size_t)1u); check_not_equal(probes[1].owner_thread,GetCurrentThreadId()); }
        uint32_t rows,cols; check_equal(cleartty_termio_dimensions(other,&rows,&cols),CLEARTTY_OK); check_equal(rows,24u); check_equal(cols,80u); check_equal(cleartty_termio_last_status(other),CLEARTTY_OK);
    }
    }
    it("joins an unpublished initial-layout worker when its first frame fails") {
        cleartty_render_thread_destroy(thread); thread = NULL;
        cleartty_render_layout layout = {.cols = 80u, .rows = 24u, .count = 1u, .focused = 0u};
        layout.panes[0] = (cleartty_render_pane){termio, 0u, 0u, 80u, 24u};
        probes[1].healthy = false;
        check_equal(cleartty_render_thread_create_layout(cleartty_heap_allocator(), &layout, &backends[1], UINT32_C(0x000000ff), &thread), CLEARTTY_INVALID_STATE);
        check_null(thread); check_equal(probes[1].enter_count, (size_t)1u);
        check_equal(probes[1].exit_count, (size_t)1u); check_equal(probes[1].present_count, (size_t)0u);
    }
    it("rejects invalid initial composite ownership before backend entry or termio mutation") {
        cleartty_render_layout layout = {.cols = 161u,.rows = 24u,.count = 2u,.focused = 0u}; layout.panes[0] = (cleartty_render_pane){termio,0u,0u,80u,24u}; layout.panes[1] = (cleartty_render_pane){termio,81u,0u,80u,24u}; cleartty_render_thread *candidate = (cleartty_render_thread *)(uintptr_t)0x1234u;
        check_equal(cleartty_render_thread_create_layout(cleartty_heap_allocator(), &layout,&backends[1],UINT32_C(0x000000ff),&candidate),CLEARTTY_INVALID_ARGUMENT); check_null(candidate); check_equal(probes[1].enter_count,(size_t)0u); check_equal(cleartty_render_thread_last_status(thread),CLEARTTY_OK);
    }
    it("wakes for Kitty frames without pipe output in single and composite layouts then becomes idle") {
        uint64_t frame;
        check_equal(cleartty_termio_create_with_metrics(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), 32u, 1u, 1u, &other), CLEARTTY_OK);
        check_true(wait_for_ready_copy(other));
        check_equal(termio_fixture_feed_output(other,
            "\x1b[?25l\x1b_Ga=T,i=7,q=2,C=1,c=1,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=f,i=7,q=2,z=120,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=f,i=7,q=2,z=120,f=24,s=1,v=1;AAD/\x1b\\"
            "\x1b_Ga=a,i=7,r=1,z=120,s=1\x1b\\"), CLEARTTY_OK);
        check_equal(cleartty_render_thread_select_terminal(thread, other, 80u, 24u, &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
        for (unsigned composite = 0u; composite < 2u; ++composite) {
            if (composite != 0u) {
                cleartty_render_layout layout = {.cols = 161u, .rows = 24u, .count = 2u, .focused = 0u};
                layout.panes[0] = (cleartty_render_pane){termio,0u,0u,80u,24u};
                layout.panes[1] = (cleartty_render_pane){other,81u,0u,80u,24u};
                check_equal(cleartty_render_thread_set_layout(thread, &layout, NULL, &frame), CLEARTTY_OK);
                check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
            }
            InterlockedExchange(&probes[0].image_colors, 0L);
            check_equal(termio_fixture_feed_output(other, "\x1b_Ga=a,i=7,c=1,s=3,v=4\x1b\\"), CLEARTTY_OK);
            ULONGLONG deadline = GetTickCount64() + 5000u;
            while (InterlockedCompareExchange(&probes[0].image_colors, 0L, 0L) != 7L && GetTickCount64() < deadline)
                Sleep(5u);
            check_equal(cleartty_termio_last_status(other), CLEARTTY_OK);
            check_equal(cleartty_render_thread_last_status(thread), CLEARTTY_OK);
            check_equal(InterlockedCompareExchange(&probes[0].image_colors, 0L, 0L), 7L);
            /* Every live gap is120ms. A300ms quiet interval proves that finite
             * playback disarmed the image deadline, with no periodic backend. */
            check_true(wait_for_render_quiet(thread, 300u));
            check_equal(cleartty_termio_last_status(other), CLEARTTY_OK);
        }
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].enter_count, (size_t)1u);
        check_equal(probes[0].exit_count, (size_t)1u);
    }
    it("composites a focused preedit through existing pane row caches and translates its caret") {
        const uint8_t attrs[] = {1u}; uint64_t frame;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &other), CLEARTTY_OK);
        check_true(wait_for_ready_copy(termio)); check_true(wait_for_ready_copy(other));
        check_equal(cleartty_termio_preedit(other, vstr_from_cstr("Q"), attrs, 1u, 1u), CLEARTTY_OK);
        cleartty_render_layout layout = {.cols = 161u, .rows = 24u, .count = 2u, .focused = 1u};
        layout.panes[0] = (cleartty_render_pane){termio,0u,0u,80u,24u};
        layout.panes[1] = (cleartty_render_pane){other,81u,0u,80u,24u};
        check_equal(cleartty_render_thread_set_layout(thread, &layout, NULL, &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].before_caret.codepoint, (uint32_t)'Q');
        check_equal(probes[0].before_caret.background, UINT32_C(0x264f78ff));
        check_true((probes[0].before_caret.attrs & CLEARTTY_ATTR_UNDERLINE) != 0u);
        check_equal(probes[0].composite_cursor_col, UINT32_C(82));
    }
    it("composes clean sources and wakes for output from the unfocused pane on one owner") {
        cleartty_render_layout layout = {.cols = 161u, .rows = 24u, .count = 2u, .focused = 1u};
        cleartty_render_thread_stats before;
        cleartty_selection selection;
        uint64_t frame;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &other), CLEARTTY_OK);
        check_true(wait_for_ready_copy(termio)); check_true(wait_for_ready_copy(other));
        check_true(wait_for_render_quiet(thread, 40u));
        check_equal(cleartty_termio_selection_begin(termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(termio, 0u, 4u, true), CLEARTTY_OK);
        layout.panes[0] = (cleartty_render_pane){termio, 0u, 0u, 80u, 24u};
        layout.panes[1] = (cleartty_render_pane){other, 81u, 0u, 80u, 24u};
        check_equal(cleartty_render_thread_set_layout(thread, &layout, NULL, &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_get(termio, &selection), CLEARTTY_OK); check_true(selection.active);
        check_true(wait_for_render_quiet(thread, 40u));
        check_equal(cleartty_render_thread_get_stats(thread, &before), CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(termio, (const uint8_t *)"pane-output\r\n", 13u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, before.frames_presented, 5000u), CLEARTTY_OK);
        check_true(wait_for_render_quiet(thread, 40u));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].composite_left.codepoint, (uint32_t)'c');
        check_equal(probes[0].composite_right.codepoint, (uint32_t)'c');
        check_equal(probes[0].composite_gap.background, UINT32_C(0x404040ff));
        check_greater_equal(probes[0].composite_cursor_col, 81u);
        check_equal(probes[0].enter_count, (size_t)1u); check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(probes[0].resize_owner, probes[0].owner_thread);
    }

    it("rejects overlapping duplicate and overflowing layouts before mutation") {
        uint64_t frame = 12345u;
        cleartty_render_layout layout = {.cols = 80u, .rows = 24u, .count = 2u, .focused = 0u};
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &other), CLEARTTY_OK);
        layout.panes[0] = (cleartty_render_pane){termio, 0u, 0u, 40u, 24u};
        layout.panes[1] = (cleartty_render_pane){other, 39u, 0u, 40u, 24u};
        check_equal(cleartty_render_thread_set_layout(thread, &layout, NULL, &frame), CLEARTTY_INVALID_ARGUMENT);
        layout.panes[1].col = 40u; layout.panes[1].termio = termio;
        check_equal(cleartty_render_thread_set_layout(thread, &layout, NULL, &frame), CLEARTTY_INVALID_ARGUMENT);
        layout.panes[1].termio = other; layout.panes[1].cols = UINT32_MAX;
        check_equal(cleartty_render_thread_set_layout(thread, &layout, NULL, &frame), CLEARTTY_INVALID_ARGUMENT);
        check_equal(frame, UINT64_C(12345));
        layout.panes[1].cols = 40u;
        check_equal(cleartty_render_thread_set_layout(thread, &layout, NULL, &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_resize(thread, 80u, 24u, &frame), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_thread_update(thread, 80u, 24u, &backends[1], &frame), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_thread_select_terminal(thread, termio, 80u, 24u, &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_resize(thread, 80u, 24u, &frame), CLEARTTY_OK);
    }

    it("joins a failed layout resource commit before either source is released") {
        uint64_t frame = 12345u;
        cleartty_render_layout layout = {.cols = 80u, .rows = 24u, .count = 2u, .focused = 0u};
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &other), CLEARTTY_OK);
        layout.panes[0] = (cleartty_render_pane){termio, 0u, 0u, 39u, 24u};
        layout.panes[1] = (cleartty_render_pane){other, 40u, 0u, 40u, 24u};
        probes[0].update_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_render_thread_set_layout(thread, &layout, &backends[1], &frame), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(frame, UINT64_C(12345));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].enter_count, (size_t)1u); check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(cleartty_render_thread_last_status(thread), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(cleartty_render_thread_request_frame(thread, &frame), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(frame, UINT64_C(12345));
    }

    it("switches terminal sources with full snapshots and preserves matching-size selection") {
        uint64_t frame;
        cleartty_selection selected;
        cleartty_render_thread_stats before, after;
        size_t copied;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &other), CLEARTTY_OK);
        check_true(wait_for_ready_copy(termio)); check_true(wait_for_ready_copy(other));
        check_true(wait_for_render_quiet(thread, 40u));
        check_equal(cleartty_termio_selection_begin(termio, 0u, 0u), CLEARTTY_OK);
        check_equal(cleartty_termio_selection_update(termio, 0u, 5u, true), CLEARTTY_OK);
        /* Consume the candidate's damage once; switching still needs a full snapshot. */
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &clean, 24u, 80u), CLEARTTY_OK);
        check_equal(cleartty_termio_sync_render_state(other, &clean, &copied), CLEARTTY_OK);
        cleartty_render_state_destroy(&clean);
        check_equal(cleartty_render_thread_get_stats(thread, &before), CLEARTTY_OK);
        for (unsigned index = 0u; index < 6u; ++index) {
            check_equal(cleartty_render_thread_select_terminal(thread, other, 80u, 24u, &frame), CLEARTTY_OK);
            check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
            check_equal(cleartty_render_thread_select_terminal(thread, termio, 80u, 24u, &frame), CLEARTTY_OK);
            check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
        }
        check_equal(cleartty_termio_selection_get(termio, &selected), CLEARTTY_OK); check_true(selected.active);
        check_equal(cleartty_render_thread_get_stats(thread, &after), CLEARTTY_OK);
        check_greater_equal(after.rows_rebuilt - before.rows_rebuilt, UINT64_C(12) * 24u);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].enter_count, (size_t)1u); check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(probes[0].resize_count, (size_t)12u);
        check_equal(probes[0].resize_owner, probes[0].owner_thread);
    }

    it("rejects invalid terminal selection and joins before releasing an execution failure") {
        uint64_t frame = UINT64_C(12345);
        uint32_t rows, cols;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &other), CLEARTTY_OK);
        check_equal(cleartty_render_thread_select_terminal(thread, NULL, 80u, 24u, &frame), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_select_terminal(thread, termio, 80u, 24u, &frame), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_select_terminal(thread, other, 0u, 24u, &frame), CLEARTTY_INVALID_ARGUMENT);
        check_equal(frame, UINT64_C(12345));
        probes[0].resize_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_render_thread_select_terminal(thread, other, 40u, 12u, &frame), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(frame, UINT64_C(12345));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(cleartty_termio_dimensions(other, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(12)); check_equal(cols, UINT32_C(40));
        check_equal(cleartty_termio_dimensions(termio, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(24)); check_equal(cols, UINT32_C(80));
        check_equal(probes[0].enter_count, (size_t)1u); check_equal(probes[0].exit_count, (size_t)1u);
    }

    it("uses the earliest dynamic deadline and stops ticking when it is disarmed") {
        uint64_t frame;
        check_true(wait_for_ready_copy(termio));
        backends[1].idle_frame_interval_ms = 60000u;
        backends[1].next_frame_delay = probe_deadline;
        check_equal(cleartty_render_thread_reconfigure(thread, 80u, 24u, &backends[1], &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame + 3u, 5000u), CLEARTTY_OK);
        check_true(wait_for_render_quiet(thread, 60u));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_greater_equal(probes[1].present_count, (size_t)4u);
    }

    it("rejects an invalid zero dynamic deadline and closes the owner once") {
        uint64_t frame;
        backends[1].next_frame_delay = probe_invalid_deadline;
        check_equal(cleartty_render_thread_reconfigure(thread, 80u, 24u, &backends[1], &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame + 100u, 5000u), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[1].exit_count, (size_t)1u);
    }

    it("redraws idle frames from creation without rebuilding or uploading unchanged rows") {
        cleartty_render_thread_stats before, after;
        LONG64 uploads_before;
        check_true(wait_for_ready_copy(termio));
        cleartty_render_thread_destroy(thread); thread = NULL;
        backends[1].idle_frame_interval_ms = 5u;
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backends[1],
            UINT32_C(0x000000ff), &thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, 3u, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_get_stats(thread, &before), CLEARTTY_OK);
        uploads_before = InterlockedCompareExchange64(&probes[1].uploads_seen, 0, 0);
        check_greater(uploads_before, (LONG64)0);
        check_equal(cleartty_render_thread_wait_presented(thread, before.frames_presented + 3u, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_get_stats(thread, &after), CLEARTTY_OK);
        check_greater(after.frames_presented, before.frames_presented);
        check_equal(after.rows_rebuilt, before.rows_rebuilt);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[1].upload_count, (size_t)uploads_before);
        check_equal(probes[1].enter_count, (size_t)1u);
        check_equal(probes[1].exit_count, (size_t)1u);
        check_equal(cleartty_render_thread_last_status(thread), CLEARTTY_OK);
    }

    it("switches idle redraw on and off at the resource acknowledgement boundary") {
        uint64_t frame;
        check_true(wait_for_ready_copy(termio));
        backends[1].idle_frame_interval_ms = 5u;
        check_equal(cleartty_render_thread_update(thread, 80u, 24u, &backends[1], &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame + 3u, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_resize(thread, 40u, 12u, &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame + 3u, 5000u), CLEARTTY_OK);
        backends[2].idle_frame_interval_ms = 0u;
        check_equal(cleartty_render_thread_update(thread, 40u, 12u, &backends[2], &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
        check_true(wait_for_render_quiet(thread, 60u));
        check_equal(cleartty_render_thread_request_frame(thread, &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].enter_count, (size_t)1u);
        check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(probes[0].update_count, (size_t)2u);
        check_equal(probes[1].enter_count, (size_t)0u);
        check_equal(probes[2].enter_count, (size_t)0u);
    }

    it("publishes an idle-frame backend fault and releases its owner once") {
        uint64_t frame;
        check_true(wait_for_ready_copy(termio));
        probes[1].fail_after_present = 3u;
        backends[1].idle_frame_interval_ms = 5u;
        check_equal(cleartty_render_thread_reconfigure(thread, 80u, 24u, &backends[1], &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame + 100u, 5000u), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_thread_last_status(thread), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[1].present_count, (size_t)3u);
        check_equal(probes[1].exit_count, (size_t)1u);
    }

    it("interrupts a long finite idle wait when stopping") {
        uint64_t frame;
        check_true(wait_for_ready_copy(termio));
        backends[1].idle_frame_interval_ms = 60000u;
        check_equal(cleartty_render_thread_reconfigure(thread, 80u, 24u, &backends[1], &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
        Sleep(20u);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[1].exit_count, (size_t)1u);
    }

    it("rejects the infinite-wait sentinel as a finite interval without changing live state") {
        uint64_t frame = UINT64_C(12345);
        uint32_t rows, cols;
        backends[1].idle_frame_interval_ms = UINT32_MAX;
        check_equal(cleartty_render_thread_reconfigure(thread, 40u, 12u, &backends[1], &frame), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_update(thread, 40u, 12u, &backends[1], &frame), CLEARTTY_INVALID_ARGUMENT);
        check_equal(frame, UINT64_C(12345));
        check_equal(cleartty_termio_dimensions(termio, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(24)); check_equal(cols, UINT32_C(80));
        cleartty_render_thread_destroy(thread); thread = NULL;
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backends[1], 0u, &thread), CLEARTTY_INVALID_ARGUMENT);
        check_null(thread);
        check_equal(probes[1].enter_count, (size_t)0u);
    }

    it("resizes and replaces backends on one OS thread with fresh monotonic frames") {
        uint64_t first, second;
        uint32_t rows, cols;
        check_equal(cleartty_render_thread_reconfigure(thread, 30u, 8u, &backends[1], &first), CLEARTTY_OK);
        check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(probes[0].owner_thread, probes[1].owner_thread);
        check_equal(cleartty_render_thread_wait_presented(thread, first, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_reconfigure(thread, 40u, 12u, &backends[2], &second), CLEARTTY_OK);
        check_true(second > first);
        check_equal(probes[1].exit_count, (size_t)1u);
        check_equal(probes[0].owner_thread, probes[2].owner_thread);
        check_equal(cleartty_render_thread_wait_presented(thread, second, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[2].exit_count, (size_t)1u);
        check_equal(probes[2].snapshot_rows, UINT32_C(12));
        check_equal(probes[2].snapshot_cols, UINT32_C(40));
        check_equal(cleartty_termio_dimensions(termio, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(12));
        check_equal(cols, UINT32_C(40));
        check_true(probes[1].present_count > 0u && probes[2].present_count > 0u);
    }

    it("failed new backend admission releases the old backend and stops rendering") {
        uint64_t after = UINT64_C(12345);
        probes[1].enter_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_render_thread_reconfigure(thread, 30u, 8u, &backends[1], &after), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(after, UINT64_C(12345));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_last_status(thread), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(probes[1].enter_count, (size_t)1u);
        check_equal(probes[1].exit_count, (size_t)0u);
        check_equal(probes[1].present_count, (size_t)0u);
        check_equal(cleartty_render_thread_reconfigure(thread, 40u, 12u, &backends[2], &after), CLEARTTY_INVALID_STATE);
    }

    it("invalid requests leave dimensions, backend and output intact") {
        uint64_t after = UINT64_C(12345);
        uint32_t rows, cols;
        check_equal(cleartty_render_thread_reconfigure(thread, 0u, 8u, &backends[1], &after), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_reconfigure(thread, 4097u, 8u, &backends[1], &after), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_reconfigure(thread, 30u, 8u, NULL, &after), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_reconfigure(thread, 30u, 8u, &backends[1], NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_dimensions(termio, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(24));
        check_equal(cols, UINT32_C(80));
        check_equal(after, UINT64_C(12345));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].enter_count, (size_t)1u);
        check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(probes[1].enter_count, (size_t)0u);
    }

    it("in-place grid changes preserve backend admission and render ownership") {
        uint64_t first, second;
        check_equal(cleartty_render_thread_resize(thread, 30u, 8u, &first), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, first, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_resize(thread, 40u, 12u, &second), CLEARTTY_OK);
        check_true(second > first);
        check_equal(cleartty_render_thread_wait_presented(thread, second, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].enter_count, (size_t)1u);
        check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(probes[0].resize_count, (size_t)2u);
        check_equal(probes[0].resize_owner, probes[0].owner_thread);
        check_equal(probes[0].snapshot_rows, UINT32_C(12));
        check_equal(probes[0].snapshot_cols, UINT32_C(40));
    }

    it("an in-place backend failure stops and releases the active backend once") {
        uint64_t after = UINT64_C(12345);
        probes[0].resize_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_render_thread_resize(thread, 30u, 8u, &after), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(after, UINT64_C(12345));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_last_status(thread), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(probes[0].resize_count, (size_t)1u);
        check_equal(probes[0].enter_count, (size_t)1u);
        check_equal(probes[0].exit_count, (size_t)1u);
    }

    it("unsupported and invalid in-place requests leave the current grid intact") {
        uint64_t frame, after = UINT64_C(12345);
        uint32_t rows, cols;
        backends[1].resize = NULL;
        check_equal(cleartty_render_thread_reconfigure(thread, 30u, 8u, &backends[1], &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_resize(thread, 40u, 12u, &after), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_thread_resize(thread, 0u, 12u, &after), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_resize(thread, 40u, 4097u, &after), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_resize(thread, 40u, 12u, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(after, UINT64_C(12345));
        check_equal(cleartty_termio_dimensions(termio, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(8));
        check_equal(cols, UINT32_C(30));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[1].enter_count, (size_t)1u);
        check_equal(probes[1].exit_count, (size_t)1u);
    }

    it("resource update installs candidate callbacks on the retained active context") {
        uint64_t after;
        backends[1].upload_snapshot = probe_updated_snapshot;
        check_equal(cleartty_render_thread_update(thread, 30u, 8u, &backends[1], &after), CLEARTTY_OK);
        /* The candidate context borrow has ended. A retained candidate pointer
         * would make subsequent begin_frame fail instead of using active. */
        probes[1].healthy = false;
        check_equal(cleartty_render_thread_wait_presented(thread, after, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probes[0].update_count, (size_t)1u);
        check_equal(probes[0].update_owner, probes[0].owner_thread);
        check_true(probes[0].updated_snapshots > 0u);
        check_equal(probes[0].snapshot_rows, UINT32_C(8));
        check_equal(probes[0].snapshot_cols, UINT32_C(30));
        check_equal(probes[0].enter_count, (size_t)1u);
        check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(probes[1].enter_count, (size_t)0u);
        check_equal(probes[1].exit_count, (size_t)0u);
        check_equal(probes[1].updated_snapshots, (size_t)0u);
    }

    it("failed resource update releases active backend and does not admit the candidate") {
        uint64_t after = UINT64_C(12345);
        probes[0].update_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_render_thread_update(thread, 30u, 8u, &backends[1], &after), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(after, UINT64_C(12345));
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_last_status(thread), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(probes[0].update_count, (size_t)1u);
        check_equal(probes[0].exit_count, (size_t)1u);
        check_equal(probes[1].enter_count, (size_t)0u);
        check_equal(probes[1].exit_count, (size_t)0u);
    }

    it("rejects incompatible, self and unsupported resource updates before committing dimensions") {
        uint64_t after = UINT64_C(12345), frame;
        uint32_t rows, cols;
        backends[1].update = NULL;
        check_equal(cleartty_render_thread_update(thread, 30u, 8u, &backends[1], &after), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_update(thread, 30u, 8u, &backends[0], &after), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_update(thread, 30u, 8u, NULL, &after), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_render_thread_update(thread, 0u, 8u, &backends[2], &after), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_dimensions(termio, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(24));
        check_equal(cols, UINT32_C(80));
        check_equal(cleartty_render_thread_reconfigure(thread, 30u, 8u, &backends[1], &frame), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, frame, 5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_update(thread, 40u, 12u, &backends[2], &after), CLEARTTY_INVALID_STATE);
        check_equal(after, UINT64_C(12345));
        check_equal(cleartty_termio_dimensions(termio, &rows, &cols), CLEARTTY_OK);
        check_equal(rows, UINT32_C(8));
        check_equal(cols, UINT32_C(30));
    }
}

suite("native synchronized render publication") {
    static cleartty_termio *io;
    static cleartty_render_thread *thread;
    static render_probe probe;
    static cleartty_render_thread_backend backend;
    before_each() {
        probe = (render_probe){.healthy = true};
        backend = (cleartty_render_thread_backend){
            .frame = {&probe,probe_begin,probe_submit,probe_present},
            .thread_enter = probe_enter,.thread_exit = probe_exit,.upload_cells = probe_upload,
            .upload_snapshot = probe_snapshot,.cell_width = 8u,.cell_height = 16u};
        check_equal(sync_output_launch(&io),CLEARTTY_OK);
        check_equal(sync_output_wait_title(io,"sync-initial"),CLEARTTY_OK);
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(),io,&backend,UINT32_C(0x000000ff),&thread),CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread,0u,3000u),CLEARTTY_OK);
        check_equal(InterlockedCompareExchange(&probe.published_first,0,0),(LONG)'O');
    }
    after_each() {
        cleartty_render_thread_destroy(thread); thread = NULL; cleartty_termio_destroy(io); io = NULL;
    }
    for (unsigned timeout = 0u; timeout < 2u; ++timeout) {
    it("redraws the published frame during hold and publishes on end or idle timeout variant=%u",timeout) {
        check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"g",1u),CLEARTTY_OK);
        check_equal(sync_output_wait_title(io,"sync-held"),CLEARTTY_OK);
        LONG64 uploads = InterlockedCompareExchange64(&probe.uploads_seen,0,0);
        uint64_t after;
        check_equal(cleartty_render_thread_request_frame(thread,&after),CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread,after,3000u),CLEARTTY_OK);
        check_equal(InterlockedCompareExchange(&probe.published_first,0,0),(LONG)'O');
        check_equal(InterlockedCompareExchange64(&probe.uploads_seen,0,0),uploads);
        if (!timeout) {
            check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"e",1u),CLEARTTY_OK);
            check_equal(sync_output_wait_title(io,"sync-ended"),CLEARTTY_OK);
        }
        ULONGLONG until = GetTickCount64()+3000u;
        while (InterlockedCompareExchange(&probe.published_first,0,0) != (LONG)'N' && GetTickCount64() < until) {
            check_equal(cleartty_render_thread_last_status(thread),CLEARTTY_OK); Sleep(2u);
        }
        check_equal(InterlockedCompareExchange(&probe.published_first,0,0),(LONG)'N');
        check_true(InterlockedCompareExchange64(&probe.uploads_seen,0,0) > uploads);
        if (timeout) {
            check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"q",1u),CLEARTTY_OK);
            check_equal(sync_output_wait_title(io,"sync-query-ok"),CLEARTTY_OK);
        }
        check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"z",1u),CLEARTTY_OK);
        check_equal(cleartty_render_thread_stop(thread),CLEARTTY_OK);
        check_equal(probe.exit_count,(size_t)1u);
    }
    }
    it("stops the render owner while input and synchronized output remain live") {
        check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"g",1u),CLEARTTY_OK);
        check_equal(sync_output_wait_title(io,"sync-held"),CLEARTTY_OK);
        check_equal(cleartty_render_thread_stop(thread),CLEARTTY_OK);
        check_equal(probe.exit_count,(size_t)1u);
        check_equal(cleartty_termio_end_synchronized_output(io),CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"q",1u),CLEARTTY_OK);
        check_equal(sync_output_wait_title(io,"sync-query-ok"),CLEARTTY_OK);
        check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"z",1u),CLEARTTY_OK);
    }
}

suite("damage-driven render thread") {
    it("owns backend affinity, caches rows, and supports forced redraw") {
        static const char input[] = "marker\r";
        render_probe probe = {.enter_status = CLEARTTY_OK, .healthy = true};
        cleartty_render_thread_backend backend = {
            .frame = {&probe, probe_begin, probe_submit, probe_present},
            .upload_cells = probe_upload,
            .thread_enter = probe_enter,
            .thread_exit = probe_exit
        };
        cleartty_termio *termio = NULL;
        cleartty_render_thread *thread = NULL;
        cleartty_render_thread_stats before = {0};
        cleartty_render_thread_stats after = {0};
        uint64_t after_frame = 0u;
        size_t uploads_before;
        unsigned attempt;
        size_t written = 0u;
        cleartty_status status = cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &termio);

        check_equal(status, CLEARTTY_OK);
        check_not_null(termio);
        if (status != CLEARTTY_OK || termio == NULL) return;
        status = cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backend,
                                          UINT32_C(0x101820ff), &thread);
        check_equal(status, CLEARTTY_OK);
        check_not_null(thread);
        if (status != CLEARTTY_OK || thread == NULL) {
            cleartty_termio_destroy(termio);
            return;
        }

        check_equal(cleartty_render_thread_wait_presented(thread, 0u, 5000u),
                    CLEARTTY_OK);
        check_equal(cleartty_render_thread_get_stats(thread, &before), CLEARTTY_OK);
        check_equal(probe.enter_count, (size_t)1u);
        check_true(before.frames_presented >= UINT64_C(1));
        check_true(before.rows_rebuilt >= UINT64_C(24));
        for (attempt = 0u; attempt < 8u && probe.last_cell_count == 0u;
             ++attempt) {
            check_equal(cleartty_render_thread_wait_presented(
                            thread, before.frames_presented, 5000u), CLEARTTY_OK);
            check_equal(cleartty_render_thread_get_stats(thread, &before), CLEARTTY_OK);
        }
        check_true(probe.upload_count >= (size_t)1u);
        check_true(probe.last_cell_count >= (size_t)1u);
        check_equal(probe.last_pass.step_count, UINT32_C(3));
        uploads_before = probe.upload_count;

        check_equal(cleartty_render_thread_request_frame(thread, &after_frame),
                    CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, after_frame,
                                                     5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_get_stats(thread, &after), CLEARTTY_OK);
        check_true(after.frames_presented > before.frames_presented);
        check_equal(after.rows_rebuilt, before.rows_rebuilt);
        check_equal(probe.upload_count, uploads_before);

        check_equal(cleartty_termio_write(termio, (const uint8_t *)input,
                                     sizeof(input) - 1u, &written), CLEARTTY_OK);
        check_equal(written, sizeof(input) - 1u);
        after_frame = after.frames_presented;
        check_equal(cleartty_render_thread_wait_presented(thread, after_frame,
                                                     5000u), CLEARTTY_OK);
        check_equal(cleartty_render_thread_get_stats(thread, &after), CLEARTTY_OK);
        check_true(after.rows_rebuilt > before.rows_rebuilt);
        check_equal(cleartty_render_thread_last_status(thread), CLEARTTY_OK);

        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(probe.exit_count, (size_t)1u);
        cleartty_render_thread_destroy(thread);
        cleartty_termio_destroy(termio);
    }

    it("fails creation deterministically when backend thread entry fails") {
        render_probe probe = {
            .enter_status = CLEARTTY_DEPENDENCY_ERROR,
            .healthy = true
        };
        cleartty_render_thread_backend backend = {
            .frame = {&probe, probe_begin, probe_submit, probe_present},
            .upload_cells = probe_upload,
            .thread_enter = probe_enter,
            .thread_exit = probe_exit
        };
        cleartty_termio *termio = NULL;
        cleartty_render_thread *thread = NULL;
        cleartty_status status = cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &termio);

        check_equal(status, CLEARTTY_OK);
        if (status != CLEARTTY_OK) return;
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backend,
                    UINT32_C(0x000000ff), &thread), CLEARTTY_DEPENDENCY_ERROR);
        check_true(thread == NULL);
        check_equal(probe.enter_count, (size_t)1u);
        check_equal(probe.exit_count, (size_t)0u);
        check_equal(probe.begin_count, (size_t)0u);
        cleartty_termio_destroy(termio);
    }

    it("publishes a first-frame backend failure after successful entry") {
        render_probe probe = {.enter_status = CLEARTTY_OK, .healthy = false};
        cleartty_render_thread_backend backend = {
            .frame = {&probe, probe_begin, probe_submit, probe_present},
            .upload_cells = probe_upload,
            .thread_enter = probe_enter,
            .thread_exit = probe_exit
        };
        cleartty_termio *termio = NULL;
        cleartty_render_thread *thread = NULL;
        cleartty_status status = cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""), &termio);

        check_equal(status, CLEARTTY_OK);
        if (status != CLEARTTY_OK) return;
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backend,
                    UINT32_C(0x000000ff), &thread), CLEARTTY_OK);
        check_not_null(thread);
        if (thread != NULL) {
            check_equal(cleartty_render_thread_wait_presented(thread, 0u, 5000u),
                        CLEARTTY_INVALID_STATE);
            check_equal(cleartty_render_thread_last_status(thread),
                        CLEARTTY_INVALID_STATE);
            check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
            check_equal(probe.enter_count, (size_t)1u);
            check_equal(probe.exit_count, (size_t)1u);
            check_equal(probe.present_count, (size_t)0u);
            cleartty_render_thread_destroy(thread);
        }
        cleartty_termio_destroy(termio);
    }

    it("stops on the first unhealthy frame without recreating the backend") {
        render_probe probe = {.enter_status = CLEARTTY_OK, .healthy = false};
        cleartty_render_thread_backend backend = {
            .frame = {&probe, probe_begin, probe_submit, probe_present},
            .upload_cells = probe_upload,
            .thread_enter = probe_enter,
            .thread_exit = probe_exit
        };
        cleartty_termio *termio = NULL;
        cleartty_render_thread *thread = NULL;
        cleartty_render_thread_stats stats;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --empty"), &termio), CLEARTTY_OK);
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backend,
            UINT32_C(0x000000ff), &thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, 0u, 5000u), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_get_stats(thread, &stats), CLEARTTY_OK);
        check_equal(probe.begin_count, (size_t)1u);
        check_equal(probe.upload_count, (size_t)1u);
        cleartty_render_thread_destroy(thread);
        cleartty_termio_destroy(termio);
    }

    it("does not present a frame after a backend error") {
        render_probe probe = {.enter_status = CLEARTTY_OK, .healthy = false};
        cleartty_render_thread_backend backend = {
            .frame = {&probe, probe_begin, probe_submit, probe_present},
            .upload_cells = probe_upload,
            .thread_enter = probe_enter,
            .thread_exit = probe_exit
        };
        cleartty_termio *termio = NULL;
        cleartty_render_thread *thread = NULL;
        cleartty_render_thread_stats stats;
        check_equal(cleartty_termio_create(cleartty_heap_allocator(), 80u, 24u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --empty"), &termio), CLEARTTY_OK);
        check_equal(cleartty_render_thread_create(cleartty_heap_allocator(), termio, &backend,
            UINT32_C(0x000000ff), &thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_wait_presented(thread, 0u, 5000u),
                    CLEARTTY_INVALID_STATE);
        check_equal(cleartty_render_thread_stop(thread), CLEARTTY_OK);
        check_equal(cleartty_render_thread_get_stats(thread, &stats), CLEARTTY_OK);
        check_equal(probe.present_count, (size_t)0u);
        cleartty_render_thread_destroy(thread);
        cleartty_termio_destroy(termio);
    }
}
