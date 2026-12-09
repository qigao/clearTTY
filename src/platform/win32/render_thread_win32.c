#include <cleartty/render_thread.h>
#include <cleartty/render_source_native.h>
#include <cleartty/render_pipeline.h>
#include <cleartty/render_request.h>
#include <cleartty/render_worker.h>
#include <cleartty/render_barrier.h>
#include "../../common/allocation_internal.h"

#include <limits.h>
#include <stdlib.h>
#include <windows.h>

enum {
    RECONFIG_IDLE = 0,
    RECONFIG_PENDING = 1,
    RECONFIG_TAKEN = 2
};

struct cleartty_render_thread {
    stl_allocator allocator; /* Copied; context survives worker join and destroy. */
    cleartty_render_scene scene;
    cleartty_render_requests requests; /* GUI-only source/layout facts committed after ACK. */
    cleartty_render_pipeline pipeline;
    cleartty_render_worker worker;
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
    cleartty_render_change next_change;
    volatile LONG reconfigure_pending;
    volatile LONG reconfigure_status;
    volatile LONG64 reconfigure_after_frame;
    volatile LONG64 wake_count;
    volatile LONG64 frames_presented;
    volatile LONG64 rows_rebuilt;
};

static void render_thread_release_handle(HANDLE handle) {
    if (!CloseHandle(handle)) abort();
}

static void render_thread_fail(cleartty_render_thread *thread,
                                   cleartty_status status) {
    InterlockedCompareExchange(&thread->status, (LONG)status, (LONG)CLEARTTY_OK);
}

static bool render_native_running(void *self) {
    cleartty_render_thread *thread = self;
    return InterlockedCompareExchange(&thread->lifecycle, 0, 0) == CLEARTTY_RENDER_WORKER_RUNNING;
}
static bool render_native_take(void *self, cleartty_render_worker_change *out) {
    cleartty_render_thread *thread = self;
    if (InterlockedCompareExchange(&thread->reconfigure_pending,
        RECONFIG_TAKEN, RECONFIG_PENDING) != RECONFIG_PENDING) return false;
    out->change = thread->next_change;
    out->after_frame = (uint64_t)InterlockedCompareExchange64(&thread->frames_presented, 0, 0);
    return true;
}
static cleartty_status render_native_ack(void *self, cleartty_status status, uint64_t after_frame) {
    cleartty_render_thread *thread = self;
    InterlockedExchange64(&thread->reconfigure_after_frame, (LONG64)after_frame);
    InterlockedExchange(&thread->reconfigure_status, (LONG)status);
    InterlockedExchange(&thread->reconfigure_pending, RECONFIG_IDLE);
    return SetEvent(thread->ready_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}
static void render_native_redraw(void *self) {
    cleartty_render_thread *thread = self; InterlockedExchange(&thread->force_redraw, 1);
}
static bool render_native_take_redraw(void *self) {
    cleartty_render_thread *thread = self; return InterlockedExchange(&thread->force_redraw, 0) != 0;
}
static cleartty_status render_native_presented(void *self, const cleartty_render_frame_result *frame) {
    cleartty_render_thread *thread = self;
    (void)InterlockedIncrement64(&thread->frames_presented);
    (void)InterlockedAdd64(&thread->rows_rebuilt, (LONG64)frame->rows_rebuilt);
    return SetEvent(thread->presented_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}
static cleartty_status render_native_ready(void *self, cleartty_status status) {
    cleartty_render_thread *thread = self;
    InterlockedExchange(&thread->enter_status, (LONG)status);
    return SetEvent(thread->ready_event) ? CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}
static cleartty_status render_native_damage_wait(void *self, uint32_t wait_ms) {
    cleartty_render_thread *thread = self;
    cleartty_status status;
    if (thread->scene.layout.count != 0u) {
        cleartty_termio *sources[CLEARTTY_RENDER_MAX_PANES];
        for (uint32_t i = 0u; i < thread->scene.layout.count; ++i)
            sources[i] = thread->scene.layout.panes[i].termio;
        status = cleartty_termio_wait_any_damage(sources, thread->scene.layout.count, wait_ms);
    } else status = cleartty_termio_wait_damage(thread->scene.source, wait_ms);
    if (status == CLEARTTY_OK) (void)InterlockedIncrement64(&thread->wake_count);
    return status;
}
static void render_native_fail(void *self, cleartty_status status) {
    render_thread_fail(self, status);
}
static void render_native_finish(void *self, cleartty_status startup_status, cleartty_status pending_status) {
    cleartty_render_thread *thread = self;
    /* End admission before retiring the slot. STOPPED means backend leave is
     * complete; only joining the handle proves final publication/termination.
     * Do not use controller-owned STOPPING for natural exit: a simultaneous
     * stop must join, not reject another controller's presumed active drive. */
    InterlockedExchange(&thread->lifecycle, CLEARTTY_RENDER_WORKER_STOPPED);
    InterlockedExchange(&thread->enter_status, (LONG)startup_status);
    if (InterlockedExchange(&thread->reconfigure_pending, RECONFIG_IDLE) != RECONFIG_IDLE)
        InterlockedExchange(&thread->reconfigure_status, (LONG)pending_status);
    /* Every waiter also observes the worker handle. No terminal re-signal or
     * retry of a failed ready/ACK/frame event publication is needed. */
}
CMETA_IMPLEMENTS(cleartty_render_worker_backend, render_native_worker, 0u,
    .running = render_native_running, .take = render_native_take,
    .ack = render_native_ack, .redraw = render_native_redraw,
    .take_redraw = render_native_take_redraw, .presented = render_native_presented,
    .ready = render_native_ready, .wait = render_native_damage_wait,
    .fail = render_native_fail, .finish = render_native_finish);

static DWORD WINAPI render_thread_main(void *context) {
    cleartty_render_thread *thread = context;
    (void)cleartty_render_worker_run(&thread->worker, &thread->pipeline, &thread->scene,
        thread->requests.layout ? &thread->next_change.layout : NULL, thread->clear_rgba,
        render_native_worker_as_cleartty_render_worker_backend(thread));
    if (!thread->worker.started) abort(); /* Native construction must admit a complete drive. */
    return 0u;
}

static cleartty_status render_native_wait_startup(cleartty_render_thread *thread) {
    HANDLE waits[2] = {thread->ready_event, thread->thread};
    DWORD result = WaitForMultipleObjects(2u, waits, FALSE, INFINITE);
    if (result == WAIT_OBJECT_0 + 1u) {
        cleartty_status status = cleartty_render_thread_last_status(thread);
        return status == CLEARTTY_OK ? CLEARTTY_INVALID_STATE : status;
    }
    if (result != WAIT_OBJECT_0) return CLEARTTY_DEPENDENCY_ERROR;
    return (cleartty_status)InterlockedCompareExchange(&thread->enter_status, 0, 0);
}

static cleartty_status render_thread_create_impl(stl_allocator allocator, cleartty_termio *termio,const cleartty_render_layout *layout,
                                    const cleartty_render_thread_backend *backend,
                                    uint32_t clear_rgba,
                                    cleartty_render_thread **out_thread) {
    cleartty_render_thread *thread;
    uint32_t rows;
    uint32_t cols;
    cleartty_status status;
    if (out_thread == NULL || !allocator_valid(allocator)) return CLEARTTY_INVALID_ARGUMENT;
    if (termio == NULL || cleartty_render_thread_backend_validate(backend) != CLEARTTY_OK)
        return CLEARTTY_INVALID_ARGUMENT;
    *out_thread = NULL;
    if (layout != NULL) {
        status = cleartty_render_layout_validate(layout); if (status != CLEARTTY_OK) return status;
        rows = layout->rows; cols = layout->cols;
    } else { status = cleartty_termio_dimensions(termio, &rows, &cols); if (status != CLEARTTY_OK) return status; }

    void *storage = NULL; size_t bytes;
    status = array_allocate(allocator, 1u, sizeof(*thread), &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    thread = storage; thread->allocator = allocator;
    status = cleartty_render_scene_init(allocator, &thread->scene,
        cleartty_native_render_source_backend(thread), termio);
    if (status != CLEARTTY_OK) goto cleanup;
    thread->requests.source = termio;
    if (layout != NULL) {
        thread->next_change.kind = CLEARTTY_RENDER_CHANGE_LAYOUT;
        thread->next_change.layout = *layout;
        thread->next_change.cols = (uint16_t)cols; thread->next_change.rows = (uint16_t)rows;
        thread->requests.layout = true;
    }
    thread->clear_rgba = clear_rgba;
    thread->enter_status = CLEARTTY_INVALID_STATE;
    thread->status = CLEARTTY_OK;
    thread->force_redraw = 1;
    status = cleartty_render_pipeline_init(allocator, &thread->pipeline, backend, rows, cols);
    if (status != CLEARTTY_OK) goto cleanup;
    thread->ready_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    thread->presented_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (thread->ready_event == NULL || thread->presented_event == NULL) {
        status = CLEARTTY_DEPENDENCY_ERROR;
        goto cleanup;
    }
    thread->lifecycle = CLEARTTY_RENDER_WORKER_RUNNING;
    thread->thread = CreateThread(NULL, 0u, render_thread_main, thread,
                                  0u, NULL);
    if (thread->thread == NULL) {
        status = CLEARTTY_DEPENDENCY_ERROR;
        thread->lifecycle = CLEARTTY_RENDER_WORKER_STOPPED;
        goto cleanup;
    }
    status = render_native_wait_startup(thread);
    if (status != CLEARTTY_OK) goto cleanup_running;
    *out_thread = thread;
    return CLEARTTY_OK;

cleanup_running:
    if (cleartty_render_thread_stop(thread) != CLEARTTY_OK) abort();
cleanup:
    if (thread->presented_event != NULL)
        render_thread_release_handle(thread->presented_event);
    if (thread->ready_event != NULL) render_thread_release_handle(thread->ready_event);
    cleartty_render_pipeline_destroy(&thread->pipeline);
    cleartty_render_scene_destroy(&thread->scene);
    allocator.deallocate(allocator.context, thread, sizeof(*thread));
    return status;
}

cleartty_status cleartty_render_thread_create(stl_allocator allocator, cleartty_termio *termio,const cleartty_render_thread_backend *backend,uint32_t clear_rgba,cleartty_render_thread **out_thread) {
    return render_thread_create_impl(allocator,termio,NULL,backend,clear_rgba,out_thread);
}
cleartty_status cleartty_render_thread_create_layout(stl_allocator allocator, const cleartty_render_layout *layout,const cleartty_render_thread_backend *backend,uint32_t clear_rgba,cleartty_render_thread **out_thread) {
    if (!out_thread) return CLEARTTY_INVALID_ARGUMENT;
    *out_thread = NULL; cleartty_status status = cleartty_render_layout_validate(layout); if (status != CLEARTTY_OK) return status;
    return render_thread_create_impl(allocator,layout->panes[layout->focused].termio,layout,backend,clear_rgba,out_thread);
}

static cleartty_status render_thread_stop_impl(cleartty_render_thread *thread, cleartty_termio *candidate);

static cleartty_status render_native_publish(void *self, const cleartty_render_change *change) {
    cleartty_render_thread *thread = self;
    if (InterlockedCompareExchange(&thread->lifecycle, 0, 0) != CLEARTTY_RENDER_WORKER_RUNNING ||
        InterlockedCompareExchange(&thread->reconfigure_pending, 0, 0) != RECONFIG_IDLE)
        return CLEARTTY_INVALID_STATE;
    if (!ResetEvent(thread->ready_event)) return CLEARTTY_DEPENDENCY_ERROR;
    thread->next_change = *change;
    InterlockedExchange(&thread->reconfigure_status, CLEARTTY_INVALID_STATE);
    InterlockedExchange(&thread->reconfigure_pending, RECONFIG_PENDING);
    return CLEARTTY_OK;
}
static cleartty_status render_native_wake(void *self) {
    cleartty_render_thread *thread = self;
    return cleartty_termio_wake(thread->requests.source);
}
static bool render_native_cancel(void *self) {
    cleartty_render_thread *thread = self;
    return InterlockedCompareExchange(&thread->reconfigure_pending,
        RECONFIG_IDLE, RECONFIG_PENDING) == RECONFIG_PENDING;
}
static cleartty_status render_native_wait(void *self, cleartty_render_ack *out) {
    cleartty_render_thread *thread = self;
    HANDLE waits[2] = {thread->ready_event, thread->thread};
    DWORD result = WaitForMultipleObjects(2u, waits, FALSE, INFINITE);
    if (result == WAIT_OBJECT_0 + 1u) {
        cleartty_status status = cleartty_render_thread_last_status(thread);
        return status == CLEARTTY_OK ? CLEARTTY_INVALID_STATE : status;
    }
    if (result != WAIT_OBJECT_0) return CLEARTTY_DEPENDENCY_ERROR;
    out->status = (cleartty_status)InterlockedCompareExchange(&thread->reconfigure_status, 0, 0);
    out->after_frame = (uint64_t)InterlockedCompareExchange64(&thread->reconfigure_after_frame, 0, 0);
    return CLEARTTY_OK;
}
static void render_native_quiesce(void *self, const cleartty_render_change *change) {
    cleartty_render_thread *thread = self;
    cleartty_termio *candidate = change->kind == CLEARTTY_RENDER_CHANGE_SOURCE ? change->source :
        change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT || change->kind == CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES ?
        change->layout.panes[change->layout.focused].termio : NULL;
    /* A lost ACK may follow a committed source switch. Fence before waking both
     * possible wait targets; returning while either is borrowed is unsafe. */
    if (render_thread_stop_impl(thread, candidate) != CLEARTTY_OK) abort();
}
CMETA_IMPLEMENTS(cleartty_render_request_backend, render_native_request, 0u,
    .publish = render_native_publish, .wake = render_native_wake,
    .cancel = render_native_cancel, .wait = render_native_wait,
    .quiesce = render_native_quiesce);

static cleartty_status render_thread_change(cleartty_render_thread *thread,
                                        uint16_t cols, uint16_t rows,
                                        const cleartty_render_thread_backend *backend,
                                        cleartty_termio *termio,
                                        const cleartty_render_layout *layout,
                                        bool update,
                                        const cleartty_render_theme *theme,
                                        uint64_t *out_after_frame) {
    if (thread == NULL || out_after_frame == NULL ||
        cols == 0u || rows == 0u || cols > 4096u || rows > 4096u ||
        (backend != NULL && cleartty_render_thread_backend_validate(backend) != CLEARTTY_OK))
        return CLEARTTY_INVALID_ARGUMENT;
    if (InterlockedCompareExchange(&thread->lifecycle, 0, 0) != CLEARTTY_RENDER_WORKER_RUNNING ||
        InterlockedCompareExchange(&thread->reconfigure_pending, 0, 0) != RECONFIG_IDLE)
        return CLEARTTY_INVALID_STATE;
    cleartty_render_change change = {0};
    change.kind = layout != NULL ? (update ? CLEARTTY_RENDER_CHANGE_LAYOUT_RESOURCES : CLEARTTY_RENDER_CHANGE_LAYOUT) :
        termio != NULL ? CLEARTTY_RENDER_CHANGE_SOURCE : update ? CLEARTTY_RENDER_CHANGE_RESOURCES :
        backend == NULL ? CLEARTTY_RENDER_CHANGE_SIZE : CLEARTTY_RENDER_CHANGE_BACKEND;
    change.cols = cols; change.rows = rows; change.source = termio;
    if (layout != NULL) change.layout = *layout;
    if (backend != NULL) change.backend = *backend;
    if (theme != NULL) change.theme = *theme;
    return cleartty_render_request_execute(&thread->requests,
        render_native_request_as_cleartty_render_request_backend(thread),
        &thread->pipeline.backend, &change, out_after_frame);
}

cleartty_status cleartty_render_thread_reconfigure(cleartty_render_thread *thread,
                                        uint16_t cols, uint16_t rows,
                                        const cleartty_render_thread_backend *backend,
                                        uint64_t *out_after_frame) {
    if (backend == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return render_thread_change(thread, cols, rows, backend, NULL, NULL, false, NULL, out_after_frame);
}

cleartty_status cleartty_render_thread_resize(cleartty_render_thread *thread, uint16_t cols, uint16_t rows,
                                   uint64_t *out_after_frame) {
    return render_thread_change(thread, cols, rows, NULL, NULL, NULL, false, NULL, out_after_frame);
}

cleartty_status cleartty_render_thread_select_terminal(cleartty_render_thread *thread, cleartty_termio *termio,
                                            uint16_t cols, uint16_t rows, uint64_t *out_after_frame) {
    if (thread == NULL || termio == NULL || (!thread->requests.layout && termio == thread->requests.source)) return CLEARTTY_INVALID_ARGUMENT;
    return render_thread_change(thread, cols, rows, NULL, termio, NULL, false, NULL, out_after_frame);
}

cleartty_status cleartty_render_thread_set_layout(cleartty_render_thread *thread, const cleartty_render_layout *layout,
                                       const cleartty_render_thread_backend *candidate, uint64_t *out_after_frame) {
    cleartty_status status = cleartty_render_layout_validate(layout); if (status != CLEARTTY_OK) return status;
    return render_thread_change(thread, (uint16_t)layout->cols, (uint16_t)layout->rows,
        candidate, NULL, layout, candidate != NULL, NULL, out_after_frame);
}

cleartty_status cleartty_render_thread_set_layout_theme(cleartty_render_thread *thread, const cleartty_render_layout *layout,
    const cleartty_render_thread_backend *candidate, const cleartty_render_theme *theme, uint64_t *out_after_frame) {
    if (candidate == NULL || theme == NULL || theme->count == 0u) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = cleartty_render_layout_validate(layout); if (status != CLEARTTY_OK) return status;
    return render_thread_change(thread,(uint16_t)layout->cols,(uint16_t)layout->rows,
        candidate,NULL,layout,true,theme,out_after_frame);
}

cleartty_status cleartty_render_thread_update(cleartty_render_thread *thread, uint16_t cols, uint16_t rows,
                                   const cleartty_render_thread_backend *candidate,
                                   uint64_t *out_after_frame) {
    if (candidate == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return render_thread_change(thread, cols, rows, candidate, NULL, NULL, true, NULL, out_after_frame);
}

static cleartty_status render_native_observe(void *self, cleartty_render_observation *out) {
    cleartty_render_thread *thread = self;
    out->frames = (uint64_t)InterlockedCompareExchange64(&thread->frames_presented, 0, 0);
    out->failure = (cleartty_status)InterlockedCompareExchange(&thread->status, 0, 0);
    out->phase = (cleartty_render_worker_phase)InterlockedCompareExchange(&thread->lifecycle, 0, 0);
    return CLEARTTY_OK;
}
static cleartty_status render_native_clock(void *self, uint64_t *out_ms) {
    (void)self; *out_ms = GetTickCount64(); return CLEARTTY_OK;
}
static cleartty_status render_native_barrier_wait(void *self, uint32_t timeout_ms) {
    cleartty_render_thread *thread = self;
    HANDLE waits[2] = {thread->presented_event, thread->thread};
    DWORD result = WaitForMultipleObjects(2u, waits, FALSE, timeout_ms);
    if (result == WAIT_OBJECT_0 || result == WAIT_OBJECT_0 + 1u) return CLEARTTY_OK;
    return result == WAIT_TIMEOUT ? CLEARTTY_TIMEOUT : CLEARTTY_DEPENDENCY_ERROR;
}
CMETA_IMPLEMENTS(cleartty_render_barrier_backend, render_native_barrier, 0u,
    .observe = render_native_observe, .clock = render_native_clock,
    .wait = render_native_barrier_wait);
CMETA_IMPLEMENTS(cleartty_render_redraw_backend, render_native_redraw_request, 0u,
    .observe = render_native_observe, .publish = render_native_redraw,
    .wake = render_native_wake);

cleartty_status cleartty_render_thread_request_frame(cleartty_render_thread *thread,
                                           uint64_t *out_after_frame) {
    if (thread == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_render_redraw_request(render_native_redraw_request_as_cleartty_render_redraw_backend(thread), out_after_frame);
}

cleartty_status cleartty_render_thread_wait_presented(cleartty_render_thread *thread,
                                            uint64_t after_frame,
                                            uint32_t timeout_ms) {
    if (thread == NULL || thread->presented_event == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_render_barrier_wait(render_native_barrier_as_cleartty_render_barrier_backend(thread), after_frame, timeout_ms);
}

cleartty_status cleartty_render_thread_last_status(cleartty_render_thread *thread) {
    if (thread == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return (cleartty_status)InterlockedCompareExchange(&thread->status, 0, 0);
}

cleartty_status cleartty_render_thread_get_stats(cleartty_render_thread *thread,
                                       cleartty_render_thread_stats *out_stats) {
    if (thread == NULL || out_stats == NULL) return CLEARTTY_INVALID_ARGUMENT;
    out_stats->wake_count = (uint64_t)InterlockedCompareExchange64(
        &thread->wake_count, 0, 0);
    out_stats->frames_presented = (uint64_t)InterlockedCompareExchange64(
        &thread->frames_presented, 0, 0);
    out_stats->rows_rebuilt = (uint64_t)InterlockedCompareExchange64(
        &thread->rows_rebuilt, 0, 0);
    return CLEARTTY_OK;
}

typedef struct render_native_stop_context {
    cleartty_render_thread *thread;
    cleartty_termio *candidate;
} render_native_stop_context;
static cleartty_status render_native_stop_fence(void *self, cleartty_render_worker_phase *previous) {
    render_native_stop_context *context = self;
    *previous = (cleartty_render_worker_phase)InterlockedCompareExchange(&context->thread->lifecycle,
        CLEARTTY_RENDER_WORKER_STOPPING, CLEARTTY_RENDER_WORKER_RUNNING);
    return CLEARTTY_OK;
}
static cleartty_status render_native_stop_wake(void *self) {
    render_native_stop_context *context = self;
    cleartty_status status = cleartty_termio_wake(context->thread->requests.source);
    if (status != CLEARTTY_OK) return status;
    if (context->candidate != NULL && context->candidate != context->thread->requests.source)
        return cleartty_termio_wake(context->candidate);
    return CLEARTTY_OK;
}
static cleartty_status render_native_stop_join(void *self) {
    render_native_stop_context *context = self;
    if (context->thread->thread == NULL) return CLEARTTY_OK; /* Successfully retired handle. */
    return WaitForSingleObject(context->thread->thread, INFINITE) == WAIT_OBJECT_0 ?
        CLEARTTY_OK : CLEARTTY_DEPENDENCY_ERROR;
}
static void render_native_stop_retire(void *self) {
    render_native_stop_context *context = self;
    if (context->thread->thread != NULL) {
        render_thread_release_handle(context->thread->thread);
        context->thread->thread = NULL;
    }
}
CMETA_IMPLEMENTS(cleartty_render_stop_backend, render_native_stop, 0u,
    .fence = render_native_stop_fence, .wake = render_native_stop_wake,
    .join = render_native_stop_join, .retire = render_native_stop_retire);
static cleartty_status render_thread_stop_impl(cleartty_render_thread *thread, cleartty_termio *candidate) {
    if (thread == NULL) return CLEARTTY_INVALID_ARGUMENT;
    render_native_stop_context context = {thread, candidate};
    return cleartty_render_worker_stop(render_native_stop_as_cleartty_render_stop_backend(&context));
}

cleartty_status cleartty_render_thread_stop(cleartty_render_thread *thread) {
    return render_thread_stop_impl(thread, NULL);
}

void cleartty_render_thread_destroy(cleartty_render_thread *thread) {
    if (thread == NULL) return;
    if (cleartty_render_thread_stop(thread) != CLEARTTY_OK) abort();
    cleartty_render_scene_destroy(&thread->scene);
    if (thread->presented_event != NULL)
        render_thread_release_handle(thread->presented_event);
    if (thread->ready_event != NULL) render_thread_release_handle(thread->ready_event);
    cleartty_render_pipeline_destroy(&thread->pipeline);
    stl_allocator allocator = thread->allocator;
    allocator.deallocate(allocator.context, thread, sizeof(*thread));
}
