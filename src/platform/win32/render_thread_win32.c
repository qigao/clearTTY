#include <cleartty/render_thread.h>
#include <cleartty/render_pipeline.h>
#include <cleartty/render_request.h>
#include <cleartty/render_worker.h>
#include <cleartty/render_barrier.h>
#include "../../common/allocation_internal.h"

#include <limits.h>
#include <stdlib.h>
#include <windows.h>

enum {
    GTY_RECONFIG_IDLE = 0,
    GTY_RECONFIG_PENDING = 1,
    GTY_RECONFIG_TAKEN = 2
};

struct gty_render_thread {
    stl_allocator allocator; /* Copied; context survives worker join and destroy. */
    gty_render_scene scene;
    gty_render_requests requests; /* GUI-only source/layout facts committed after ACK. */
    gty_render_pipeline pipeline;
    gty_render_worker worker;
    uint32_t clear_rgba;
    HANDLE thread;
    HANDLE ready_event;
    HANDLE presented_event;
    volatile LONG lifecycle;
    volatile LONG force_redraw;
    volatile LONG enter_status;
    volatile LONG status;
    /* Single GUI controller publishes one request; worker commits and signals
     * ready_event. The blocking caller keeps both borrowed contexts alive. */
    gty_render_change next_change;
    volatile LONG reconfigure_pending;
    volatile LONG reconfigure_status;
    volatile LONG64 reconfigure_after_frame;
    volatile LONG64 wake_count;
    volatile LONG64 frames_presented;
    volatile LONG64 rows_rebuilt;
};

static void gty_render_thread_release_handle(HANDLE handle) {
    if (!CloseHandle(handle)) abort();
}

static gty_status gty_render_io_dimensions(void *context, gty_termio *io, uint32_t *rows, uint32_t *cols) {
    (void)context; return gty_termio_dimensions(io, rows, cols);
}
static gty_status gty_render_io_resize(void *context, gty_termio *io, uint16_t cols, uint16_t rows) {
    (void)context; return gty_termio_resize(io, cols, rows);
}
static gty_status gty_render_io_metrics(void *context, gty_termio *io, uint32_t width, uint32_t height) {
    (void)context; return gty_termio_set_cell_metrics(io, width, height);
}
static gty_status gty_render_io_sync(void *context, gty_termio *io, gty_render_state *state, size_t *copied) {
    (void)context; return gty_termio_sync_render_state(io, state, copied);
}
static gty_status gty_render_io_end_sync(void *context, gty_termio *io) {
    (void)context; return gty_termio_end_synchronized_output(io);
}
static gty_status gty_render_io_rebase(void *context, gty_termio *io, const gty_terminal_colors *colors) {
    (void)context; return gty_termio_rebase_colors(io,colors);
}
CMETA_IMPLEMENTS(gty_render_source_backend, gty_render_io, 0u,
    .dimensions = gty_render_io_dimensions, .resize = gty_render_io_resize,
    .cell_metrics = gty_render_io_metrics, .sync = gty_render_io_sync,
    .end_synchronized_output = gty_render_io_end_sync, .rebase_colors = gty_render_io_rebase);

static void gty_render_thread_fail(gty_render_thread *thread,
                                   gty_status status) {
    InterlockedCompareExchange(&thread->status, (LONG)status, (LONG)GTY_OK);
}

static bool gty_render_native_running(void *self) {
    gty_render_thread *thread = self;
    return InterlockedCompareExchange(&thread->lifecycle, 0, 0) == GTY_RENDER_WORKER_RUNNING;
}
static bool gty_render_native_take(void *self, gty_render_worker_change *out) {
    gty_render_thread *thread = self;
    if (InterlockedCompareExchange(&thread->reconfigure_pending,
        GTY_RECONFIG_TAKEN, GTY_RECONFIG_PENDING) != GTY_RECONFIG_PENDING) return false;
    out->change = thread->next_change;
    out->after_frame = (uint64_t)InterlockedCompareExchange64(&thread->frames_presented, 0, 0);
    return true;
}
static gty_status gty_render_native_ack(void *self, gty_status status, uint64_t after_frame) {
    gty_render_thread *thread = self;
    InterlockedExchange64(&thread->reconfigure_after_frame, (LONG64)after_frame);
    InterlockedExchange(&thread->reconfigure_status, (LONG)status);
    InterlockedExchange(&thread->reconfigure_pending, GTY_RECONFIG_IDLE);
    return SetEvent(thread->ready_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}
static void gty_render_native_redraw(void *self) {
    gty_render_thread *thread = self; InterlockedExchange(&thread->force_redraw, 1);
}
static bool gty_render_native_take_redraw(void *self) {
    gty_render_thread *thread = self; return InterlockedExchange(&thread->force_redraw, 0) != 0;
}
static gty_status gty_render_native_presented(void *self, const gty_render_frame_result *frame) {
    gty_render_thread *thread = self;
    (void)InterlockedIncrement64(&thread->frames_presented);
    (void)InterlockedAdd64(&thread->rows_rebuilt, (LONG64)frame->rows_rebuilt);
    return SetEvent(thread->presented_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}
static gty_status gty_render_native_ready(void *self, gty_status status) {
    gty_render_thread *thread = self;
    InterlockedExchange(&thread->enter_status, (LONG)status);
    return SetEvent(thread->ready_event) ? GTY_OK : GTY_DEPENDENCY_ERROR;
}
static gty_status gty_render_native_damage_wait(void *self, uint32_t wait_ms) {
    gty_render_thread *thread = self;
    gty_status status;
    if (thread->scene.layout.count != 0u) {
        gty_termio *sources[GTY_RENDER_MAX_PANES];
        for (uint32_t i = 0u; i < thread->scene.layout.count; ++i)
            sources[i] = thread->scene.layout.panes[i].termio;
        status = gty_termio_wait_any_damage(sources, thread->scene.layout.count, wait_ms);
    } else status = gty_termio_wait_damage(thread->scene.source, wait_ms);
    if (status == GTY_OK) (void)InterlockedIncrement64(&thread->wake_count);
    return status;
}
static void gty_render_native_fail(void *self, gty_status status) {
    gty_render_thread_fail(self, status);
}
static void gty_render_native_finish(void *self, gty_status startup_status, gty_status pending_status) {
    gty_render_thread *thread = self;
    /* End admission before retiring the slot. STOPPED means backend leave is
     * complete; only joining the handle proves final publication/termination.
     * Do not use controller-owned STOPPING for natural exit: a simultaneous
     * stop must join, not reject another controller's presumed active drive. */
    InterlockedExchange(&thread->lifecycle, GTY_RENDER_WORKER_STOPPED);
    InterlockedExchange(&thread->enter_status, (LONG)startup_status);
    if (InterlockedExchange(&thread->reconfigure_pending, GTY_RECONFIG_IDLE) != GTY_RECONFIG_IDLE)
        InterlockedExchange(&thread->reconfigure_status, (LONG)pending_status);
    /* Every waiter also observes the worker handle. No terminal re-signal or
     * retry of a failed ready/ACK/frame event publication is needed. */
}
CMETA_IMPLEMENTS(gty_render_worker_backend, gty_render_native_worker, 0u,
    .running = gty_render_native_running, .take = gty_render_native_take,
    .ack = gty_render_native_ack, .redraw = gty_render_native_redraw,
    .take_redraw = gty_render_native_take_redraw, .presented = gty_render_native_presented,
    .ready = gty_render_native_ready, .wait = gty_render_native_damage_wait,
    .fail = gty_render_native_fail, .finish = gty_render_native_finish);

static DWORD WINAPI gty_render_thread_main(void *context) {
    gty_render_thread *thread = context;
    (void)gty_render_worker_run(&thread->worker, &thread->pipeline, &thread->scene,
        thread->requests.layout ? &thread->next_change.layout : NULL, thread->clear_rgba,
        gty_render_worker_backend_bind(thread, &gty_render_native_worker_vtable));
    if (!thread->worker.started) abort(); /* Native construction must admit a complete drive. */
    return 0u;
}

static gty_status gty_render_native_wait_startup(gty_render_thread *thread) {
    HANDLE waits[2] = {thread->ready_event, thread->thread};
    DWORD result = WaitForMultipleObjects(2u, waits, FALSE, INFINITE);
    if (result == WAIT_OBJECT_0 + 1u) {
        gty_status status = gty_render_thread_last_status(thread);
        return status == GTY_OK ? GTY_INVALID_STATE : status;
    }
    if (result != WAIT_OBJECT_0) return GTY_DEPENDENCY_ERROR;
    return (gty_status)InterlockedCompareExchange(&thread->enter_status, 0, 0);
}

static gty_status gty_render_thread_create_impl(stl_allocator allocator, gty_termio *termio,const gty_render_layout *layout,
                                    const gty_render_thread_backend *backend,
                                    uint32_t clear_rgba,
                                    gty_render_thread **out_thread) {
    gty_render_thread *thread;
    uint32_t rows;
    uint32_t cols;
    gty_status status;
    if (out_thread == NULL || !gty_allocator_valid(allocator)) return GTY_INVALID_ARGUMENT;
    if (termio == NULL || gty_render_thread_backend_validate(backend) != GTY_OK)
        return GTY_INVALID_ARGUMENT;
    *out_thread = NULL;
    if (layout != NULL) {
        status = gty_render_layout_validate(layout); if (status != GTY_OK) return status;
        rows = layout->rows; cols = layout->cols;
    } else { status = gty_termio_dimensions(termio, &rows, &cols); if (status != GTY_OK) return status; }

    void *storage = NULL; size_t bytes;
    status = gty_array_allocate(allocator, 1u, sizeof(*thread), &storage, &bytes);
    if (status != GTY_OK) return status;
    thread = storage; thread->allocator = allocator;
    status = gty_render_scene_init(allocator, &thread->scene,
        gty_render_source_backend_bind(thread, &gty_render_io_vtable), termio);
    if (status != GTY_OK) goto cleanup;
    thread->requests.source = termio;
    if (layout != NULL) {
        thread->next_change.kind = GTY_RENDER_CHANGE_LAYOUT;
        thread->next_change.layout = *layout;
        thread->next_change.cols = (uint16_t)cols; thread->next_change.rows = (uint16_t)rows;
        thread->requests.layout = true;
    }
    thread->clear_rgba = clear_rgba;
    thread->enter_status = GTY_INVALID_STATE;
    thread->status = GTY_OK;
    thread->force_redraw = 1;
    status = gty_render_pipeline_init(allocator, &thread->pipeline, backend, rows, cols);
    if (status != GTY_OK) goto cleanup;
    thread->ready_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    thread->presented_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (thread->ready_event == NULL || thread->presented_event == NULL) {
        status = GTY_DEPENDENCY_ERROR;
        goto cleanup;
    }
    thread->lifecycle = GTY_RENDER_WORKER_RUNNING;
    thread->thread = CreateThread(NULL, 0u, gty_render_thread_main, thread,
                                  0u, NULL);
    if (thread->thread == NULL) {
        status = GTY_DEPENDENCY_ERROR;
        thread->lifecycle = GTY_RENDER_WORKER_STOPPED;
        goto cleanup;
    }
    status = gty_render_native_wait_startup(thread);
    if (status != GTY_OK) goto cleanup_running;
    *out_thread = thread;
    return GTY_OK;

cleanup_running:
    if (gty_render_thread_stop(thread) != GTY_OK) abort();
cleanup:
    if (thread->presented_event != NULL)
        gty_render_thread_release_handle(thread->presented_event);
    if (thread->ready_event != NULL) gty_render_thread_release_handle(thread->ready_event);
    gty_render_pipeline_destroy(&thread->pipeline);
    gty_render_scene_destroy(&thread->scene);
    allocator.deallocate(allocator.context, thread, sizeof(*thread));
    return status;
}

gty_status gty_render_thread_create(stl_allocator allocator, gty_termio *termio,const gty_render_thread_backend *backend,uint32_t clear_rgba,gty_render_thread **out_thread) {
    return gty_render_thread_create_impl(allocator,termio,NULL,backend,clear_rgba,out_thread);
}
gty_status gty_render_thread_create_layout(stl_allocator allocator, const gty_render_layout *layout,const gty_render_thread_backend *backend,uint32_t clear_rgba,gty_render_thread **out_thread) {
    if (!out_thread) return GTY_INVALID_ARGUMENT;
    *out_thread = NULL; gty_status status = gty_render_layout_validate(layout); if (status != GTY_OK) return status;
    return gty_render_thread_create_impl(allocator,layout->panes[layout->focused].termio,layout,backend,clear_rgba,out_thread);
}

static gty_status gty_render_thread_stop_impl(gty_render_thread *thread, gty_termio *candidate);

static gty_status gty_render_native_publish(void *self, const gty_render_change *change) {
    gty_render_thread *thread = self;
    if (InterlockedCompareExchange(&thread->lifecycle, 0, 0) != GTY_RENDER_WORKER_RUNNING ||
        InterlockedCompareExchange(&thread->reconfigure_pending, 0, 0) != GTY_RECONFIG_IDLE)
        return GTY_INVALID_STATE;
    if (!ResetEvent(thread->ready_event)) return GTY_DEPENDENCY_ERROR;
    thread->next_change = *change;
    InterlockedExchange(&thread->reconfigure_status, GTY_INVALID_STATE);
    InterlockedExchange(&thread->reconfigure_pending, GTY_RECONFIG_PENDING);
    return GTY_OK;
}
static gty_status gty_render_native_wake(void *self) {
    gty_render_thread *thread = self;
    return gty_termio_wake(thread->requests.source);
}
static bool gty_render_native_cancel(void *self) {
    gty_render_thread *thread = self;
    return InterlockedCompareExchange(&thread->reconfigure_pending,
        GTY_RECONFIG_IDLE, GTY_RECONFIG_PENDING) == GTY_RECONFIG_PENDING;
}
static gty_status gty_render_native_wait(void *self, gty_render_ack *out) {
    gty_render_thread *thread = self;
    HANDLE waits[2] = {thread->ready_event, thread->thread};
    DWORD result = WaitForMultipleObjects(2u, waits, FALSE, INFINITE);
    if (result == WAIT_OBJECT_0 + 1u) {
        gty_status status = gty_render_thread_last_status(thread);
        return status == GTY_OK ? GTY_INVALID_STATE : status;
    }
    if (result != WAIT_OBJECT_0) return GTY_DEPENDENCY_ERROR;
    out->status = (gty_status)InterlockedCompareExchange(&thread->reconfigure_status, 0, 0);
    out->after_frame = (uint64_t)InterlockedCompareExchange64(&thread->reconfigure_after_frame, 0, 0);
    return GTY_OK;
}
static void gty_render_native_quiesce(void *self, const gty_render_change *change) {
    gty_render_thread *thread = self;
    gty_termio *candidate = change->kind == GTY_RENDER_CHANGE_SOURCE ? change->source :
        change->kind == GTY_RENDER_CHANGE_LAYOUT || change->kind == GTY_RENDER_CHANGE_LAYOUT_RESOURCES ?
        change->layout.panes[change->layout.focused].termio : NULL;
    /* A lost ACK may follow a committed source switch. Fence before waking both
     * possible wait targets; returning while either is borrowed is unsafe. */
    if (gty_render_thread_stop_impl(thread, candidate) != GTY_OK) abort();
}
CMETA_IMPLEMENTS(gty_render_request_backend, gty_render_native_request, 0u,
    .publish = gty_render_native_publish, .wake = gty_render_native_wake,
    .cancel = gty_render_native_cancel, .wait = gty_render_native_wait,
    .quiesce = gty_render_native_quiesce);

static gty_status gty_render_thread_change(gty_render_thread *thread,
                                        uint16_t cols, uint16_t rows,
                                        const gty_render_thread_backend *backend,
                                        gty_termio *termio,
                                        const gty_render_layout *layout,
                                        bool update,
                                        const gty_render_theme *theme,
                                        uint64_t *out_after_frame) {
    if (thread == NULL || out_after_frame == NULL ||
        cols == 0u || rows == 0u || cols > 4096u || rows > 4096u ||
        (backend != NULL && gty_render_thread_backend_validate(backend) != GTY_OK))
        return GTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&thread->lifecycle, 0, 0) != GTY_RENDER_WORKER_RUNNING ||
        InterlockedCompareExchange(&thread->reconfigure_pending, 0, 0) != GTY_RECONFIG_IDLE)
        return GTY_INVALID_STATE;
    gty_render_change change = {0};
    change.kind = layout != NULL ? (update ? GTY_RENDER_CHANGE_LAYOUT_RESOURCES : GTY_RENDER_CHANGE_LAYOUT) :
        termio != NULL ? GTY_RENDER_CHANGE_SOURCE : update ? GTY_RENDER_CHANGE_RESOURCES :
        backend == NULL ? GTY_RENDER_CHANGE_SIZE : GTY_RENDER_CHANGE_BACKEND;
    change.cols = cols; change.rows = rows; change.source = termio;
    if (layout != NULL) change.layout = *layout;
    if (backend != NULL) change.backend = *backend;
    if (theme != NULL) change.theme = *theme;
    return gty_render_request_execute(&thread->requests,
        gty_render_request_backend_bind(thread, &gty_render_native_request_vtable),
        &thread->pipeline.backend, &change, out_after_frame);
}

gty_status gty_render_thread_reconfigure(gty_render_thread *thread,
                                        uint16_t cols, uint16_t rows,
                                        const gty_render_thread_backend *backend,
                                        uint64_t *out_after_frame) {
    if (backend == NULL) return GTY_INVALID_ARGUMENT;
    return gty_render_thread_change(thread, cols, rows, backend, NULL, NULL, false, NULL, out_after_frame);
}

gty_status gty_render_thread_resize(gty_render_thread *thread, uint16_t cols, uint16_t rows,
                                   uint64_t *out_after_frame) {
    return gty_render_thread_change(thread, cols, rows, NULL, NULL, NULL, false, NULL, out_after_frame);
}

gty_status gty_render_thread_select_terminal(gty_render_thread *thread, gty_termio *termio,
                                            uint16_t cols, uint16_t rows, uint64_t *out_after_frame) {
    if (thread == NULL || termio == NULL || (!thread->requests.layout && termio == thread->requests.source)) return GTY_INVALID_ARGUMENT;
    return gty_render_thread_change(thread, cols, rows, NULL, termio, NULL, false, NULL, out_after_frame);
}

gty_status gty_render_thread_set_layout(gty_render_thread *thread, const gty_render_layout *layout,
                                       const gty_render_thread_backend *candidate, uint64_t *out_after_frame) {
    gty_status status = gty_render_layout_validate(layout); if (status != GTY_OK) return status;
    return gty_render_thread_change(thread, (uint16_t)layout->cols, (uint16_t)layout->rows,
        candidate, NULL, layout, candidate != NULL, NULL, out_after_frame);
}

gty_status gty_render_thread_set_layout_theme(gty_render_thread *thread, const gty_render_layout *layout,
    const gty_render_thread_backend *candidate, const gty_render_theme *theme, uint64_t *out_after_frame) {
    if (candidate == NULL || theme == NULL || theme->count == 0u) return GTY_INVALID_ARGUMENT;
    gty_status status = gty_render_layout_validate(layout); if (status != GTY_OK) return status;
    return gty_render_thread_change(thread,(uint16_t)layout->cols,(uint16_t)layout->rows,
        candidate,NULL,layout,true,theme,out_after_frame);
}

gty_status gty_render_thread_update(gty_render_thread *thread, uint16_t cols, uint16_t rows,
                                   const gty_render_thread_backend *candidate,
                                   uint64_t *out_after_frame) {
    if (candidate == NULL) return GTY_INVALID_ARGUMENT;
    return gty_render_thread_change(thread, cols, rows, candidate, NULL, NULL, true, NULL, out_after_frame);
}

static gty_status gty_render_native_observe(void *self, gty_render_observation *out) {
    gty_render_thread *thread = self;
    out->frames = (uint64_t)InterlockedCompareExchange64(&thread->frames_presented, 0, 0);
    out->failure = (gty_status)InterlockedCompareExchange(&thread->status, 0, 0);
    out->phase = (gty_render_worker_phase)InterlockedCompareExchange(&thread->lifecycle, 0, 0);
    return GTY_OK;
}
static gty_status gty_render_native_clock(void *self, uint64_t *out_ms) {
    (void)self; *out_ms = GetTickCount64(); return GTY_OK;
}
static gty_status gty_render_native_barrier_wait(void *self, uint32_t timeout_ms) {
    gty_render_thread *thread = self;
    HANDLE waits[2] = {thread->presented_event, thread->thread};
    DWORD result = WaitForMultipleObjects(2u, waits, FALSE, timeout_ms);
    if (result == WAIT_OBJECT_0 || result == WAIT_OBJECT_0 + 1u) return GTY_OK;
    return result == WAIT_TIMEOUT ? GTY_TIMEOUT : GTY_DEPENDENCY_ERROR;
}
CMETA_IMPLEMENTS(gty_render_barrier_backend, gty_render_native_barrier, 0u,
    .observe = gty_render_native_observe, .clock = gty_render_native_clock,
    .wait = gty_render_native_barrier_wait);
CMETA_IMPLEMENTS(gty_render_redraw_backend, gty_render_native_redraw_request, 0u,
    .observe = gty_render_native_observe, .publish = gty_render_native_redraw,
    .wake = gty_render_native_wake);

gty_status gty_render_thread_request_frame(gty_render_thread *thread,
                                           uint64_t *out_after_frame) {
    if (thread == NULL) return GTY_INVALID_ARGUMENT;
    return gty_render_redraw_request(gty_render_redraw_backend_bind(thread,
        &gty_render_native_redraw_request_vtable), out_after_frame);
}

gty_status gty_render_thread_wait_presented(gty_render_thread *thread,
                                            uint64_t after_frame,
                                            uint32_t timeout_ms) {
    if (thread == NULL || thread->presented_event == NULL) return GTY_INVALID_ARGUMENT;
    return gty_render_barrier_wait(gty_render_barrier_backend_bind(thread,
        &gty_render_native_barrier_vtable), after_frame, timeout_ms);
}

gty_status gty_render_thread_last_status(gty_render_thread *thread) {
    if (thread == NULL) return GTY_INVALID_ARGUMENT;
    return (gty_status)InterlockedCompareExchange(&thread->status, 0, 0);
}

gty_status gty_render_thread_get_stats(gty_render_thread *thread,
                                       gty_render_thread_stats *out_stats) {
    if (thread == NULL || out_stats == NULL) return GTY_INVALID_ARGUMENT;
    out_stats->wake_count = (uint64_t)InterlockedCompareExchange64(
        &thread->wake_count, 0, 0);
    out_stats->frames_presented = (uint64_t)InterlockedCompareExchange64(
        &thread->frames_presented, 0, 0);
    out_stats->rows_rebuilt = (uint64_t)InterlockedCompareExchange64(
        &thread->rows_rebuilt, 0, 0);
    return GTY_OK;
}

typedef struct gty_render_native_stop_context {
    gty_render_thread *thread;
    gty_termio *candidate;
} gty_render_native_stop_context;
static gty_status gty_render_native_stop_fence(void *self, gty_render_worker_phase *previous) {
    gty_render_native_stop_context *context = self;
    *previous = (gty_render_worker_phase)InterlockedCompareExchange(&context->thread->lifecycle,
        GTY_RENDER_WORKER_STOPPING, GTY_RENDER_WORKER_RUNNING);
    return GTY_OK;
}
static gty_status gty_render_native_stop_wake(void *self) {
    gty_render_native_stop_context *context = self;
    gty_status status = gty_termio_wake(context->thread->requests.source);
    if (status != GTY_OK) return status;
    if (context->candidate != NULL && context->candidate != context->thread->requests.source)
        return gty_termio_wake(context->candidate);
    return GTY_OK;
}
static gty_status gty_render_native_stop_join(void *self) {
    gty_render_native_stop_context *context = self;
    if (context->thread->thread == NULL) return GTY_OK; /* Successfully retired handle. */
    return WaitForSingleObject(context->thread->thread, INFINITE) == WAIT_OBJECT_0 ?
        GTY_OK : GTY_DEPENDENCY_ERROR;
}
static void gty_render_native_stop_retire(void *self) {
    gty_render_native_stop_context *context = self;
    if (context->thread->thread != NULL) {
        gty_render_thread_release_handle(context->thread->thread);
        context->thread->thread = NULL;
    }
}
CMETA_IMPLEMENTS(gty_render_stop_backend, gty_render_native_stop, 0u,
    .fence = gty_render_native_stop_fence, .wake = gty_render_native_stop_wake,
    .join = gty_render_native_stop_join, .retire = gty_render_native_stop_retire);
static gty_status gty_render_thread_stop_impl(gty_render_thread *thread, gty_termio *candidate) {
    if (thread == NULL) return GTY_INVALID_ARGUMENT;
    gty_render_native_stop_context context = {thread, candidate};
    return gty_render_worker_stop(gty_render_stop_backend_bind(&context, &gty_render_native_stop_vtable));
}

gty_status gty_render_thread_stop(gty_render_thread *thread) {
    return gty_render_thread_stop_impl(thread, NULL);
}

void gty_render_thread_destroy(gty_render_thread *thread) {
    if (thread == NULL) return;
    if (gty_render_thread_stop(thread) != GTY_OK) abort();
    gty_render_scene_destroy(&thread->scene);
    if (thread->presented_event != NULL)
        gty_render_thread_release_handle(thread->presented_event);
    if (thread->ready_event != NULL) gty_render_thread_release_handle(thread->ready_event);
    gty_render_pipeline_destroy(&thread->pipeline);
    stl_allocator allocator = thread->allocator;
    allocator.deallocate(allocator.context, thread, sizeof(*thread));
}
