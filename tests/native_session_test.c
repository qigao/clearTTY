#include <cleartty/session_native.h>
#include <cleartty/render_source_native.h>
#include <cleartty/termio.h>
#include <tinytest.h>
#include "allocation_fixture.h"
#include <windows.h>
#include <string.h>

/* Observe the production Session dispatch and real child without a native
 * window, GL Context, app graph, or alternate terminal owner. */
static cleartty_status wait_title(cleartty_session *session, const char *expected) {
    const ULONGLONG deadline = GetTickCount64()+3000u;
    do {
        char title[CLEARTTY_VT_MAX_TITLE_BYTES+1u]; size_t length; uint64_t generation;
        cleartty_status status = cleartty_session_copy_title(session,title,sizeof(title),&length,&generation);
        if (status != CLEARTTY_OK) return status;
        if (strcmp(title,expected)==0) return CLEARTTY_OK;
        Sleep(2u);
    } while (GetTickCount64()<deadline);
    return CLEARTTY_TIMEOUT;
}
static cleartty_status wait_exit(cleartty_session *session, uint32_t *code) {
    const ULONGLONG deadline = GetTickCount64()+3000u;
    do {
        cleartty_status status = cleartty_session_poll_exit(session,code);
        if (status != CLEARTTY_TIMEOUT) return status;
        Sleep(2u);
    } while (GetTickCount64()<deadline);
    return CLEARTTY_TIMEOUT;
}

/* Read actual retained cells, not just the preceding title OSC. A native
 * damage event can race with the first snapshot; use the existing event and
 * one absolute deadline, never a polling sleep or graphics context. */
static cleartty_status wait_scene_text(cleartty_render_scene *scene, cleartty_render_state *state,
    const char *expected) {
    const ULONGLONG deadline = GetTickCount64() + 3000u;
    for (;;) {
        size_t copied;
        cleartty_status status = cleartty_render_scene_sync(scene,state,8u,16u,&copied);
        if (status != CLEARTTY_OK) return status;
        bool matches = true;
        for (uint32_t col=0u; expected[col]!='\0'; ++col) {
            const cleartty_cell *cell = cleartty_render_state_cell(state,0u,col);
            if (cell==NULL || cell->codepoint!=(uint32_t)(unsigned char)expected[col]) {
                matches=false; break;
            }
        }
        if (matches) return CLEARTTY_OK;
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline) return CLEARTTY_TIMEOUT;
        status = cleartty_termio_wait_damage(scene->source,(uint32_t)(deadline-now));
        if (status != CLEARTTY_OK) return status;
    }
}

/* The existing probe requires serialized callers. TermIO workers can allocate
 * concurrently with the lifecycle owner; keep one lock alive until after join. */
typedef struct native_session_memory {
    CRITICAL_SECTION lock;
    allocation_probe probe;
} native_session_memory;
static stl_status native_allocate(void *context,size_t bytes,void **out) {
    native_session_memory *memory=context;
    EnterCriticalSection(&memory->lock);
    stl_allocator a=allocation_probe_allocator(&memory->probe);
    stl_status status=a.allocate(a.context,bytes,out);
    LeaveCriticalSection(&memory->lock);
    return status;
}
static void native_deallocate(void *context,void *data,size_t bytes) {
    native_session_memory *memory=context;
    EnterCriticalSection(&memory->lock);
    stl_allocator a=allocation_probe_allocator(&memory->probe);
    a.deallocate(a.context,data,bytes);
    LeaveCriticalSection(&memory->lock);
}
suite("native Session provider without a graphics host") {
    static cleartty_count_budget sessions, threads;
    static cleartty_count_reservation session_group, thread_group;
    static cleartty_session_registry *registry;
    static cleartty_session *session;
    static cleartty_render_scene scene;
    static cleartty_render_state snapshot;
    static native_session_memory memory;
    static stl_allocator allocator;
    static int host_identity;
    static cleartty_session_backend backend;
    static cleartty_session_options options;
    before_each() {
        memory.probe=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        InitializeCriticalSection(&memory.lock);
        allocator=(stl_allocator){&memory,native_allocate,native_deallocate};
        check_equal(cleartty_count_budget_init(&sessions,1u),CLEARTTY_OK);
        check_equal(cleartty_count_budget_init(&threads,CLEARTTY_TERMIO_RUNTIME_THREADS),CLEARTTY_OK);
        check_equal(cleartty_session_registry_create(&sessions,&allocator,&registry),CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&sessions,1u,&session_group),CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&threads,CLEARTTY_TERMIO_RUNTIME_THREADS,&thread_group),CLEARTTY_OK);
        backend=cleartty_native_session_backend(&host_identity);
        options=(cleartty_session_options){.cols=40u,.rows=4u,
            .command_line=vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --tab-session"),
            .cell_width=8u,.cell_height=16u,.history_rows=8u,
            .cursor_style=CLEARTTY_CURSOR_DEFAULT_STYLE,.colors=cleartty_terminal_colors_defaults()};
    }
    after_each() {
        cleartty_render_state_destroy(&snapshot);
        cleartty_render_scene_destroy(&scene);
        cleartty_session_destroy(session); session=NULL;
        cleartty_count_reservation_cancel(&session_group);
        cleartty_count_reservation_cancel(&thread_group);
        cleartty_session_registry_destroy(registry); registry=NULL;
        check_equal(sessions.used,UINT64_C(0)); check_equal(threads.used,UINT64_C(0));
        cleartty_count_budget_destroy(&sessions); cleartty_count_budget_destroy(&threads);
        check_equal(memory.probe.used,(size_t)0u); check_equal(memory.probe.live,(size_t)0u);
        DeleteCriticalSection(&memory.lock);
    }

    it("binds native facets and routes a real ConPTY child through Session until retirement") {
        check_true(cleartty_session_backend_valid(&backend));
        uint64_t count=0u;
        check_equal(cleartty_session_backend_runtime_threads(&backend,&count),CLEARTTY_OK);
        check_equal(count,(uint64_t)CLEARTTY_TERMIO_RUNTIME_THREADS);
        check_equal(cleartty_session_create(allocator,registry,&session_group,
            &thread_group,backend,&options,&session),CLEARTTY_OK);
        check_not_null(session);
        cleartty_session_token id=cleartty_session_identity(session);
        cleartty_session *resolved=NULL;
        check_equal(cleartty_session_registry_lookup(registry,id,&resolved),CLEARTTY_OK);
        check_true(resolved==session);
        check_equal(wait_title(session,"tab-blue"),CLEARTTY_OK);
        uint32_t rows=0u,cols=0u;
        check_equal(cleartty_session_dimensions(session,&rows,&cols),CLEARTTY_OK);
        check_equal(rows,UINT32_C(4)); check_equal(cols,UINT32_C(40));
        cleartty_termio *source = cleartty_session_io(session);
        cleartty_render_source_backend render = cleartty_native_render_source_backend(&host_identity);
        check_true(cleartty_render_source_backend_valid(&render));
        check_equal(cleartty_render_source_backend_dimensions(&render,source,&rows,&cols),CLEARTTY_OK);
        check_equal(rows,4u); check_equal(cols,40u);
        check_equal(cleartty_render_scene_init(allocator,&scene,render,source),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(allocator,&snapshot,4u,40u),CLEARTTY_OK);
        check_equal(wait_scene_text(&scene,&snapshot,"tab-blue"),CLEARTTY_OK);
        check_equal(cleartty_render_state_cell(&snapshot,0u,0u)->background,UINT32_C(0x0000c8ff));
        check_equal(cleartty_session_enqueue_input(session,vstr_from_cstr("p")),CLEARTTY_OK);
        check_equal(wait_title(session,"tab-palette"),CLEARTTY_OK);
        check_equal(wait_scene_text(&scene,&snapshot,"palette"),CLEARTTY_OK);
        cleartty_terminal_colors colors = cleartty_terminal_colors_defaults();
        colors.background = UINT32_C(0x203040ff);
        check_equal(cleartty_render_source_backend_rebase_colors(&render,source,&colors),CLEARTTY_OK);
        check_equal(cleartty_render_source_backend_end_synchronized_output(&render,source),CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_render_scene_sync(&scene,&snapshot,8u,16u,&copied),CLEARTTY_OK);
        check_equal(snapshot.background_color,UINT32_C(0x203040ff));
        check_equal(cleartty_render_state_cell(&snapshot,0u,0u)->codepoint,(uint32_t)'p');
        /* Release the presentation consumer before destroying its Session. */
        cleartty_render_state_destroy(&snapshot);
        cleartty_render_scene_destroy(&scene);
        check_equal(cleartty_session_enqueue_input(session,vstr_from_cstr("x")),CLEARTTY_OK);
        uint32_t code=0u;
        check_equal(wait_exit(session,&code),CLEARTTY_OK); check_equal(code,UINT32_C(7));
        check_equal(cleartty_session_registry_used(registry),(size_t)1u);
        check_equal(sessions.used,UINT64_C(1));
        check_equal(threads.used,(uint64_t)CLEARTTY_TERMIO_RUNTIME_THREADS);
        cleartty_session_destroy(session); session=NULL;
        resolved=NULL;
        check_equal(cleartty_session_registry_lookup(registry,id,&resolved),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_session_registry_used(registry),(size_t)0u);
        check_equal(sessions.used,UINT64_C(0)); check_equal(threads.used,UINT64_C(0));
    }

    it("rejects insufficient worker admission before native launch or allocation") {
        cleartty_count_reservation_cancel(&thread_group);
        check_equal(cleartty_count_budget_reserve(&threads,1u,&thread_group),CLEARTTY_OK);
        const size_t calls=memory.probe.calls;
        check_equal(cleartty_session_create(allocator,registry,&session_group,
            &thread_group,backend,&options,&session),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(session); check_equal(memory.probe.calls,calls);
        check_equal(cleartty_session_registry_used(registry),(size_t)0u);
        check_equal(session_group.remaining,UINT64_C(1));
        check_equal(thread_group.remaining,UINT64_C(1));
    }
}
