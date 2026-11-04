/* Exercise actual private GUI ownership, native windows and ConPTY sessions. */
#include "../src/apprt/win32/app.c"
#include "app_option_fixture.h"
#include <tinytest.h>

typedef struct detach_fixture {
    gty_app app;
    gty_app_process process;
    unsigned ptys, renderers, closes;
    bool reject_renderer, reject_tab_item;
    gty_termio *retained, *transferred;
    bool observe_transfer, saw_transfer, coherent_transfer;
    bool saw_deferred_close, intact_deferred_close;
    HWND close_target;
    HANDLE close_sender, close_gate;
    gty_process_phase close_phase;
    bool close_in_backend;
    gty_tab_token watched_tab;
    gty_termio *watched_io;
    bool saw_hidden_tab;
    uint64_t close_tab_units;
    stl_allocator memory_upstream;
    DWORD allocation_thread;
    bool reject_name;
    stl_status name_failure;
    size_t name_refusals;
    size_t allocation_fail_at, allocation_calls;
} detach_fixture;
static stl_status detach_memory_allocate(void *context,size_t bytes,void **out) {
    detach_fixture *f=context;
    if (GetCurrentThreadId()==f->allocation_thread && f->allocation_fail_at != 0u && ++f->allocation_calls == f->allocation_fail_at) {
        *out=NULL; return STL_OUT_OF_MEMORY;
    }
    /* Only the sole GUI controller reads/writes the armed flag/counter. Other
     * worker callers delegate without observing those mutable test fields. */
    if (GetCurrentThreadId()==f->allocation_thread && f->reject_name && bytes==sizeof("moving")) {
        ++f->name_refusals; *out=NULL; return f->name_failure;
    }
    return f->memory_upstream.allocate(f->memory_upstream.context,bytes,out);
}
static void detach_memory_deallocate(void *context,void *storage,size_t bytes) {
    detach_fixture *f=context;
    f->memory_upstream.deallocate(f->memory_upstream.context,storage,bytes);
}
static DWORD WINAPI detach_send_close(void *context) {
    detach_fixture *f = context;
    if (WaitForSingleObject(f->close_gate, 3000u) != WAIT_OBJECT_0) return 1u;
    (void)SendMessageW(f->close_target, WM_APP + 71u, 0u, 0);
    return 0u;
}
static LRESULT CALLBACK detach_close_process(HWND window, UINT message, WPARAM wparam,
    LPARAM lparam, UINT_PTR id, DWORD_PTR context) {
    detach_fixture *f = (detach_fixture *)context;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window, detach_close_process, id);
    if (message == WM_APP + 72u) {
        if (!SetEvent(f->close_gate)) gty_app_input_result((gty_app *)GetWindowLongPtrW(window, GWLP_USERDATA), GTY_DEPENDENCY_ERROR);
        return 0;
    }
    if (message == WM_APP + 71u) {
        gty_app *child = gty_app_surface_at(&f->process, 1);
        gty_termio *borrow = child->termio;
        f->saw_deferred_close = true;
        gty_app_components_close_surface(f->process.components);
        gty_app_components_close_surface(f->process.components);
        f->close_phase = f->process.control.phase; f->close_in_backend = f->process.control.in_backend;
        f->intact_deferred_close = f->process.control.phase == GTY_PROCESS_FENCED &&
            f->process.control.in_backend && gty_app_surface_at(&f->process, 1) == child &&
            child->window == window && child->termio == borrow && child->render_thread != NULL &&
            child->lifecycle.stopping && f->app.lifecycle.stopping && f->app.window != NULL && f->closes == 0u;
        return 0;
    }
    return DefSubclassProc(window, message, wparam, lparam);
}
static LRESULT CALLBACK detach_observe_commit(HWND window, UINT message, WPARAM wparam,
    LPARAM lparam, UINT_PTR id, DWORD_PTR context) {
    detach_fixture *f = (detach_fixture *)context;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window, detach_observe_commit, id);
    if (message == WM_SETTEXT && f->observe_transfer && !f->saw_transfer && f->app.termio == f->retained) {
        gty_app *destination = gty_app_surface_at(&f->process, 1);
        f->saw_transfer = true;
        f->coherent_transfer = f->app.tab_set.model.count == 1u && gty_app_active_tab(&f->app) == 0u &&
            f->app.render_layout.panes[f->app.render_layout.focused].termio == f->retained &&
            destination != NULL && destination->tab_set.model.count == 1u && gty_app_active_tab(destination) == 0u &&
            destination->termio == f->transferred && destination->render_thread == NULL &&
            gty_app_tabs_validate(&f->app, &f->app.tab_set) == GTY_OK && gty_app_tabs_validate(destination, &destination->tab_set) == GTY_OK &&
            gty_app_session_count(&f->app) == 1u && gty_app_session_count(destination) == 1u;
        /* Win32 may still return success for WM_SETTEXT. Report an actual GUI
         * callback failure through the production first-error boundary. */
        gty_app_input_result(&f->app, GTY_DEPENDENCY_ERROR);
    }
    return DefSubclassProc(window, message, wparam, lparam);
}
static LRESULT CALLBACK detach_reject_item(HWND window, UINT message, WPARAM wparam,
    LPARAM lparam, UINT_PTR id, DWORD_PTR context) {
    (void)context;
    if (message == TCM_INSERTITEMW) return -1;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window, detach_reject_item, id);
    return DefSubclassProc(window, message, wparam, lparam);
}
static gty_status detach_font(void *context, const gty_app_font_request *request, gty_font **out) {
    (void)context;
    return gty_font_create_chain(request->allocator, request->sources, request->source_count, &request->options,
        request->icon_height_scale, &request->axes, request->weight, out);
}
static gty_status detach_renderer(void *context, const gty_gl_renderer_config *config, gty_gl_renderer **out) {
    detach_fixture *fixture = context; ++fixture->renderers;
    if (fixture->reject_renderer) { *out = NULL; return GTY_OUT_OF_MEMORY; }
    gty_status status = gty_gl_renderer_create(config, out);
    if (status == GTY_OK && fixture->reject_tab_item && !SetWindowSubclass(
        GetDlgItem(config->native_window, GTY_IDC_TABS), detach_reject_item, 2u, 0u)) {
        (void)gty_gl_renderer_destroy(*out); *out = NULL; return GTY_DEPENDENCY_ERROR;
    }
    return status;
}
static gty_status detach_pty(void *context, stl_allocator allocator, const gty_session_options *request, gty_termio **out) {
    detach_fixture *fixture = context; ++fixture->ptys;
    return gty_termio_launch(allocator, request, out);
}
CMETA_IMPLEMENTS(gty_app_font_factory, detach_fonts, 0u, .create = detach_font);
CMETA_IMPLEMENTS(gty_app_render_factory, detach_renderers, 0u, .create = detach_renderer);
static void detach_session_close(void *self, gty_termio *io) {
    detach_fixture *fixture = self; ++fixture->closes;
    if (io == fixture->watched_io) {
        gty_tab_location location;
        fixture->saw_hidden_tab = gty_tab_registry_lookup(fixture->process.tab_registry, fixture->watched_tab, &location) == GTY_INVALID_STATE;
        fixture->close_tab_units = fixture->process.tabs.used;
    }
    gty_app_session_close(self, io);
}
CMETA_IMPLEMENTS(gty_session_backend, detach_ptys, 0u, .runtime_threads = gty_app_session_runtime_threads, .create = detach_pty,
    .directory = gty_app_session_directory,
    .progress = gty_app_session_progress,
    .notification = gty_app_session_notification,
    .close = detach_session_close, .poll_exit = gty_app_session_poll_exit,
    .input_modes = gty_app_session_input_modes, .scroll_view = gty_app_session_scroll_view,
    .enqueue_input = gty_app_session_enqueue_input, .enqueue_paste = gty_app_session_enqueue_paste,
    .copy_title = gty_app_session_copy_title, .history_info = gty_app_session_history_info,
    .service_clipboard = gty_app_session_service_clipboard,
    .dimensions = gty_app_session_dimensions, .copy_transcript = gty_app_session_copy_transcript,
    .selection = gty_app_session_selection, .links = gty_app_session_links, .ime = gty_app_session_ime);

static gty_status detach_wait_title(gty_termio *termio, const char *expected) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        char title[GTY_VT_MAX_TITLE_BYTES + 1u]; size_t bytes; uint64_t generation;
        gty_status status = gty_termio_copy_title(termio, title, sizeof(title), &bytes, &generation);
        if (status != GTY_OK) return status;
        if (strcmp(title, expected) == 0) return GTY_OK;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return GTY_TIMEOUT;
}

typedef struct detach_identity_probe {
    gty_app_process *process;
    gty_app *source;
    gty_tab_token token;
    bool moved_before_title;
} detach_identity_probe;
static LRESULT CALLBACK detach_identity_title(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
    UINT_PTR id, DWORD_PTR data) {
    detach_identity_probe *probe = (detach_identity_probe *)data;
    (void)id;
    if (message == WM_SETTEXT) {
        gty_app *owner; size_t index;
        gty_status status = gty_app_lookup_tab(probe->process, probe->token, &owner, &index);
        if (status == GTY_OK && owner != probe->source) {
            gty_tab_token actual = gty_tab_registration_identity(owner->tab_set.items[index].identity);
            probe->moved_before_title = actual.id == probe->token.id && actual.registry == probe->token.registry;
        }
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

static gty_status transfer_pair(detach_fixture *fixture,gty_app **out) {
    gty_status status = gty_app_new_tab(&fixture->app);
    if (status == GTY_OK) status = gty_app_detach(&fixture->app,false);
    if (status != GTY_OK) return status;
    *out = gty_app_surface_at(&fixture->process,1u);
    if (*out == NULL || !KillTimer((*out)->window,1u)) return GTY_DEPENDENCY_ERROR;
    (void)ShowWindow((*out)->window,SW_HIDE); return GTY_OK;
}
static gty_status transfer_tab_point(gty_app *app,size_t index,POINT *screen,LPARAM *local) {
    RECT item;
    if (!SendMessageW(app->tab_control,TCM_GETITEMRECT,index,(LPARAM)&item)) return GTY_DEPENDENCY_ERROR;
    POINT point = {item.left+12,item.top+(item.bottom-item.top)/2};
    *local = MAKELPARAM(point.x,point.y);
    if (!ClientToScreen(app->tab_control,&point)) return GTY_DEPENDENCY_ERROR;
    *screen = point; return GTY_OK;
}
typedef struct transfer_commit_probe {
    gty_app *source, *destination;
    gty_tab_token token;
    bool close, observed, coherent, retained;
    bool close_process, in_backend, report_error;
    gty_status status;
} transfer_commit_probe;
static LRESULT CALLBACK transfer_observe(HWND window,UINT message,WPARAM wparam,LPARAM lparam,UINT_PTR id,DWORD_PTR context) {
    transfer_commit_probe *probe = (transfer_commit_probe *)context;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window,transfer_observe,id);
    if (message == WM_APP+73u) {
        probe->status = gty_app_merge_tab(probe->source,probe->source->tab_set.items[gty_app_active_tab(probe->source)].id,probe->destination,0u);
        return 0;
    }
    if (message == TCM_INSERTITEMW && !probe->observed) {
        probe->observed = true;
        gty_app *owner = NULL; size_t index = SIZE_MAX;
        probe->coherent = gty_app_lookup_tab(probe->source->process,probe->token,&owner,&index) == GTY_OK &&
            owner == probe->destination && (probe->source->tab_set.model.count == 0u || probe->source->render_thread != NULL) && probe->destination->render_thread != NULL &&
            gty_app_tabs_validate(owner,&owner->tab_set) == GTY_OK;
        if (probe->close_process) {
            gty_app_process *process = probe->source->process;
            probe->in_backend = process->control.in_backend;
            gty_app_components_close_surface(process->components);
            if (probe->report_error) gty_process_record_error(&process->control,GTY_DEPENDENCY_ERROR);
            probe->retained = process->control.phase == GTY_PROCESS_FENCED && process->control.in_backend &&
                probe->source->window != NULL && probe->destination->window != NULL &&
                probe->source->render_thread != NULL && probe->destination->render_thread != NULL &&
                probe->source->tab_transfer_active && probe->destination->tab_transfer_active;
        } else if (probe->close) {
            gty_termio *borrow = probe->destination->termio;
            (void)SendMessageW(probe->destination->window,WM_CLOSE,0u,0);
            probe->retained = probe->destination->lifecycle.stopping && probe->destination->window != NULL && probe->destination->termio == borrow;
        } else return -1;
    }
    return DefSubclassProc(window,message,wparam,lparam);
}

suite("native detach ownership") {
    static detach_fixture fixture;
    static DPI_AWARENESS_CONTEXT previous_dpi;
    static gty_app_component_host host;
    static gty_app_services factories;
    static gty_count_reservation pending_sessions;
    static gty_count_reservation pending_tabs;
    static gty_count_reservation pending_threads;
    before_each() {
        fixture = (detach_fixture){0};
        fixture.app.process = &fixture.process;
        fixture.process.initial = &fixture.app;
        fixture.memory_upstream=gty_heap_allocator(); fixture.allocation_thread=GetCurrentThreadId();
        stl_allocator upstream={&fixture,detach_memory_allocate,detach_memory_deallocate};
        check_equal(gty_app_memory_open(&fixture.process,upstream),GTY_OK);
        fixture.app.instance = GetModuleHandleW(NULL); fixture.app.show = SW_HIDE;
        previous_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        check_not_null(previous_dpi);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(fixture.app.process),tstr_dup(CLEARTTY_PRIMARY_CONFIG_PATH),GTY_CONFIG_MAX_PATH_BYTES,&fixture.app.config_path),GTY_OK); check_not_null(fixture.app.config_path.bytes.data);
        stl_allocator config_file_allocator_1 = gty_heap_allocator();
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),fixture.app.config_path.bytes, 3, gty_app_config_reader, &config_file_allocator_1,
            &fixture.app.config, &fixture.app.config_source, &fixture.app.config_error), GTY_OK);
        tstr option_text_10=tstr_format("\"{}\" --tab-session", CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(fixture.app.process),option_text_10,INT_MAX,&fixture.app.command),GTY_OK);
        check_not_null(fixture.app.command.bytes.data); fixture.app.cols = 80u; fixture.app.rows = 12u;
        check_equal(gty_app_setup_input(&fixture.app, NULL), GTY_OK);
        factories = (gty_app_services){gty_app_font_factory_bind(&fixture, &detach_fonts_vtable),
            gty_app_render_factory_bind(&fixture, &detach_renderers_vtable),
            gty_session_backend_bind(&fixture, &detach_ptys_vtable)};
        host = (gty_app_component_host){&fixture.process, gty_app_process_open, gty_app_process_close, gty_app_run};
        check_equal(gty_app_components_start(gty_app_retained_allocator(&fixture.process),&host, &factories, &fixture.process.components), GTY_OK);
        check_true(KillTimer(fixture.app.window, 1u) != 0);
        check_equal(detach_wait_title(fixture.app.termio, "tab-blue"), GTY_OK);
    }
    after_each() {
        fixture.allocation_fail_at=0u;
        fixture.reject_name=false;
        gty_count_reservation_cancel(&pending_sessions);
        gty_count_reservation_cancel(&pending_tabs);
        gty_count_reservation_cancel(&pending_threads);
        gty_app_components_destroy(fixture.process.components); fixture.process.components = NULL;
        gty_app_process_close(&fixture.process); gty_app_release_storage(&fixture.app);
        check_equal(gty_app_memory_close(&fixture.process),GTY_OK);
        check_null(fixture.process.tab_registry); check_equal(gty_app_cpu_bytes(&fixture.process), (size_t)0u);
        check_equal(fixture.process.threads.used, UINT64_C(0));
        if (fixture.close_sender != NULL) {
            check_true(SetEvent(fixture.close_gate) != 0);
            check_equal(WaitForSingleObject(fixture.close_sender, 3000u), (DWORD)WAIT_OBJECT_0);
            DWORD code; check_true(GetExitCodeThread(fixture.close_sender, &code) != 0); check_equal(code, (DWORD)0u);
            check_true(CloseHandle(fixture.close_sender) != 0); fixture.close_sender = NULL;
        }
        if (fixture.close_gate != NULL) { check_true(CloseHandle(fixture.close_gate) != 0); fixture.close_gate = NULL; }
        /* All fixture windows and the sender are gone. Drain this test thread's
         * entire private queue: an unmatched WM_NULL can postpone generation of
         * low-priority WM_QUIT, so filtering only WM_QUIT leaks it into the next
         * case and can end its loop before the sent callback arrives. */
        MSG message; while (PeekMessageW(&message, NULL, 0u, 0u, PM_REMOVE)) {}
        if (previous_dpi != NULL) (void)SetThreadDpiAwarenessContext(previous_dpi);
        previous_dpi = NULL;
    }
    group("detach cases:") {
    for (unsigned pane = 0u; pane < 2u; ++pane) {
    it("requires one extra render credit when the source worker survives detach pane=%u", pane) {
        check_equal(pane != 0u ? gty_app_split(&fixture.app, true) : gty_app_new_tab(&fixture.app), GTY_OK);
        check_equal(fixture.process.threads.used, UINT64_C(6));
        check_equal(gty_count_budget_reserve(&fixture.process.threads,
            gty_count_budget_available(&fixture.process.threads), &pending_threads), GTY_OK);
        unsigned renderers = fixture.renderers;
        check_equal(gty_app_detach(&fixture.app, pane != 0u), GTY_CAPACITY_EXCEEDED);
        check_equal(fixture.renderers, renderers); check_equal(gty_window_registry_used(fixture.process.windows), (size_t)1u);
        gty_count_reservation_cancel(&pending_threads);
        check_equal(gty_app_detach(&fixture.app, pane != 0u), GTY_OK);
        check_equal(fixture.process.threads.used, UINT64_C(7)); check_equal(fixture.ptys, 2u);
        gty_app *child = gty_app_surface_at(&fixture.process, 1u); check_not_null(child);
        (void)SendMessageW(child->window, WM_CLOSE, 0u, 0);
        check_equal(fixture.process.threads.used, UINT64_C(4));
    }
    }
    it("retains dynamic window metadata after HWND close until outer Control retires its binding") {
        check_equal(gty_app_new_tab(&fixture.app),GTY_OK);
        check_equal(gty_app_detach(&fixture.app,false),GTY_OK);
        gty_app *child=gty_app_surface_at(&fixture.process,1u); check_not_null(child);
        gty_window_token token=child->registry_token;
        (void)SendMessageW(child->window,WM_CLOSE,0u,0u);
        check_null(child->window); check_equal(child->lifecycle.close_phase,GTY_WINDOW_CLOSE_DONE);
        check_true(gty_app_surface_at(&fixture.process,1u)==child);
        uint64_t release_bytes=sizeof(gty_app);
        for (size_t i=0u;i<gty_config_source_file_count(child->config_source);++i) {
            const gty_config_file *file;
            check_equal(gty_config_source_file_at(child->config_source,i,&file),GTY_OK);
            check_true(file->allocator.context==&fixture.process);
            release_bytes+=file->path.len+file->text.len+2u;
        }
        uint64_t retained=gty_app_cpu_bytes(&fixture.process); check_true(retained>=release_bytes);
        check_equal(gty_process_collect(&fixture.process.control,gty_app_process_bind(&fixture.process),fixture.process.window_capacity),GTY_OK);
        /* Source header/decoded fields are opaque selected owners too. File
         * extents plus the window give a minimum; unit fault tests check every
         * source allocation and teardown verifies the entire process is zero. */
        check_true(gty_app_cpu_bytes(&fixture.process)<=retained-release_bytes);
        check_null(gty_app_surface_at(&fixture.process,1u));
        check_equal(gty_window_registry_used(fixture.process.windows),(size_t)1u);
        gty_window_binding stale;
        check_equal(gty_window_registry_lookup(fixture.process.windows,token,&stale),GTY_INVALID_STATE);
        check_not_null(fixture.app.window); check_equal(fixture.app.tab_set.model.count,(size_t)1u);
    }
    it("resolves process tab identity through relocation rename and colliding local window IDs") {
        static detach_identity_probe probe;
        gty_app *source = &fixture.app, *resolved; size_t index;
        gty_tab_token original = gty_tab_registration_identity(source->tab_set.items[0].identity);
        check_equal(gty_app_new_tab(source), GTY_OK);
        gty_tab_token neighbour = gty_tab_registration_identity(source->tab_set.items[1].identity);
        check_equal(gty_app_reorder_tab(source, 0u, 1u), GTY_OK);
        check_equal(gty_app_lookup_tab(&fixture.process, original, &resolved, &index), GTY_OK);
        check_true(resolved == source); check_equal(index, (size_t)1u);
        check_equal(gty_app_select_tab(source, index), GTY_OK);
        check_equal(gty_app_rename_tab(source), GTY_OK);
        check_equal(source->rename_tab.id, original.id);
        check_true(SetDlgItemTextW(source->rename_dialog, GTY_IDC_TAB_NAME, L"Global identity") != 0);
        (void)SendMessageW(source->rename_dialog, WM_COMMAND, IDOK, 0);
        check_null(source->rename_dialog); check_equal(source->tab_set.items[1].name.bytes.data, "Global identity");
        check_equal(gty_app_split(source, true), GTY_OK);
        check_equal(gty_app_detach(source, true), GTY_OK);
        gty_app *pane_window = gty_app_surface_at(&fixture.process, 1u); check_not_null(pane_window);
        gty_tab_token pane = gty_tab_registration_identity(pane_window->tab_set.items[0].identity);
        check_not_equal(pane.id, original.id); check_not_equal(pane.id, neighbour.id);
        check_equal(pane_window->tab_set.items[0].id, UINT32_C(1));
        check_equal(source->tab_set.items[1].id, UINT32_C(1));
        check_equal(gty_app_lookup_tab(&fixture.process, pane, &resolved, &index), GTY_OK);
        check_true(resolved == pane_window); check_equal(index, (size_t)0u);
        probe = (detach_identity_probe){&fixture.process, source, original, false};
        check_true(SetWindowSubclass(source->window, detach_identity_title, 91u, (DWORD_PTR)&probe) != 0);
        check_equal(gty_app_detach(source, false), GTY_OK);
        gty_app *tab_window = gty_app_surface_at(&fixture.process, 2u); check_not_null(tab_window);
        check_true(probe.moved_before_title);
        check_equal(gty_app_lookup_tab(&fixture.process, original, &resolved, &index), GTY_OK);
        check_true(resolved == tab_window); check_equal(index, (size_t)0u);
        check_equal(tab_window->tab_set.items[index].name.bytes.data, "Global identity");
        check_equal(gty_tab_registry_used(fixture.process.tab_registry), (size_t)3u);
        fixture.watched_tab = neighbour; fixture.watched_io = source->termio;
        (void)SendMessageW(source->window, WM_CLOSE, 0u, 0);
        check_true(fixture.saw_hidden_tab); check_equal(fixture.close_tab_units, UINT64_C(3));
        fixture.watched_io = NULL;
        check_equal(gty_app_lookup_tab(&fixture.process, neighbour, &resolved, &index), GTY_INVALID_STATE);
        check_equal(gty_app_lookup_tab(&fixture.process, pane, &resolved, &index), GTY_OK);
        check_true(resolved == pane_window);
        check_equal(gty_app_new_tab(tab_window), GTY_OK);
        gty_tab_token added = gty_tab_registration_identity(tab_window->tab_set.items[1].identity);
        check_greater(added.id, pane.id);
        check_equal(gty_tab_registry_used(fixture.process.tab_registry), (size_t)3u);
        check_equal(fixture.process.tabs.used, UINT64_C(3));
    }
    it("keeps process Session identity through tab reorder and whole-tab and pane detach") {
        gty_session *first = gty_app_active_session(&fixture.app), *resolved = NULL;
        gty_session_token original = gty_session_identity(first);
        check_equal(gty_app_new_tab(&fixture.app), GTY_OK);
        gty_session *second = gty_app_active_session(&fixture.app);
        gty_session_token moved = gty_session_identity(second);
        check_not_equal(original.id, moved.id);
        check_equal(gty_app_move_tab(&fixture.app, true), GTY_OK);
        check_equal(gty_session_registry_lookup(fixture.process.session_registry, moved, &resolved), GTY_OK);
        check_true(resolved == second);
        check_equal(gty_app_detach(&fixture.app, false), GTY_OK);
        gty_app *child = gty_app_surface_at(&fixture.process, 1u); check_not_null(child);
        check_true(gty_app_active_session(child) == second);
        check_equal(gty_session_registry_lookup(fixture.process.session_registry, moved, &resolved), GTY_OK);
        check_true(resolved == second); check_equal(gty_session_registry_used(fixture.process.session_registry), (size_t)2u);
        check_equal(gty_app_split(child, true), GTY_OK);
        gty_session *pane = gty_app_active_session(child);
        gty_session_token split = gty_session_identity(pane);
        check_not_equal(split.id, moved.id); check_not_equal(split.id, original.id);
        check_equal(gty_app_detach(child, true), GTY_OK);
        gty_app *pane_window = gty_app_surface_at(&fixture.process, 2u); check_not_null(pane_window);
        check_true(gty_app_active_session(pane_window) == pane);
        check_equal(gty_session_registry_lookup(fixture.process.session_registry, split, &resolved), GTY_OK);
        check_true(resolved == pane);
        (void)SendMessageW(child->window, WM_CLOSE, 0u, 0);
        resolved = NULL;
        check_equal(gty_session_registry_lookup(fixture.process.session_registry, moved, &resolved), GTY_INVALID_STATE);
        check_null(resolved);
        check_equal(gty_session_registry_lookup(fixture.process.session_registry, split, &resolved), GTY_OK);
        check_true(resolved == pane); check_equal(gty_session_registry_used(fixture.process.session_registry), (size_t)2u);
        check_equal(fixture.process.sessions.used, UINT64_C(2));
    }
    it("moves a tab at full process tab quota and releases its unit only on actual close") {
        check_equal(gty_app_new_tab(&fixture.app), GTY_OK);
        check_equal(gty_count_budget_reserve(&fixture.process.tabs,
            gty_count_budget_available(&fixture.process.tabs), &pending_tabs), GTY_OK);
        uint64_t full = fixture.process.tabs.used;
        check_equal(gty_app_detach(&fixture.app, false), GTY_OK);
        gty_app *child = gty_app_surface_at(&fixture.process, 1u); check_not_null(child);
        check_equal(fixture.process.tabs.used, full); check_equal(fixture.ptys, 2u);
        check_equal(gty_app_new_tab(child), GTY_CAPACITY_EXCEEDED); check_equal(fixture.ptys, 2u);
        (void)SendMessageW(fixture.app.window, WM_CLOSE, 0u, 0);
        check_equal(fixture.process.tabs.used, full-1u); check_not_null(child->window);
        gty_count_reservation_cancel(&pending_tabs); check_equal(fixture.process.tabs.used, UINT64_C(1));
        check_equal(gty_app_new_tab(child), GTY_OK); check_equal(fixture.process.tabs.used, UINT64_C(2));
    }
    it("requires a new tab unit for pane detach while retaining the original Session charges") {
        check_equal(gty_app_split(&fixture.app, true), GTY_OK);
        check_equal(gty_count_budget_reserve(&fixture.process.tabs,
            gty_count_budget_available(&fixture.process.tabs), &pending_tabs), GTY_OK);
        size_t bytes = gty_app_cpu_bytes(&fixture.process);
        check_equal(gty_app_detach(&fixture.app, true), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_app_cpu_bytes(&fixture.process), bytes); check_equal(fixture.ptys, 2u);
        check_equal(fixture.process.sessions.used, UINT64_C(2));
        gty_count_reservation_cancel(&pending_tabs);
        check_equal(gty_app_detach(&fixture.app, true), GTY_OK);
        check_equal(fixture.process.tabs.used, UINT64_C(2)); check_equal(fixture.process.sessions.used, UINT64_C(2));
        check_equal(fixture.ptys, 2u); check_not_null(gty_app_surface_at(&fixture.process, 1u));
    }
    it("moves Sessions at full process quota without charging detach twice") {
        check_equal(gty_app_new_tab(&fixture.app), GTY_OK);
        check_equal(gty_count_budget_reserve(&fixture.process.sessions,
            gty_count_budget_available(&fixture.process.sessions), &pending_sessions), GTY_OK);
        uint64_t full = fixture.process.sessions.used;
        check_equal(gty_app_detach(&fixture.app, false), GTY_OK);
        check_equal(fixture.process.sessions.used, full); check_equal(fixture.ptys, 2u);
        gty_app *child = gty_app_surface_at(&fixture.process, 1u); check_not_null(child);
        check_equal(gty_app_new_tab(child), GTY_CAPACITY_EXCEEDED); check_equal(fixture.ptys, 2u);
        (void)SendMessageW(fixture.app.window, WM_CLOSE, 0u, 0);
        check_equal(fixture.process.sessions.used, full-1u); check_not_null(child->window);
        gty_count_reservation_cancel(&pending_sessions); check_equal(fixture.process.sessions.used, UINT64_C(1));
        check_equal(gty_app_new_tab(child), GTY_OK); check_equal(fixture.process.sessions.used, UINT64_C(2));
    }
    for (unsigned sent = 0u; sent < 2u; ++sent) {
    it("retains a heap window in a close callback and drains before Component run returns, sent=%u", sent) {
        check_equal(gty_app_new_tab(&fixture.app), GTY_OK);
        check_equal(gty_app_detach(&fixture.app, false), GTY_OK);
        gty_app *child = gty_app_surface_at(&fixture.process, 1); check_not_null(child);
        check_true(KillTimer(child->window, 1u) != 0);
        check_true(SetWindowSubclass(child->window, detach_close_process, 71u, (DWORD_PTR)&fixture) != 0);
        if (sent != 0u) {
            fixture.close_target = child->window;
            fixture.close_gate = CreateEventW(NULL, TRUE, FALSE, NULL); check_not_null(fixture.close_gate);
            fixture.close_sender = CreateThread(NULL, 0u, detach_send_close, &fixture, 0u, NULL);
            check_not_null(fixture.close_sender);
            /* Release the sender from an actual loop dispatch, so the test
             * cannot send before Control has entered its callback borrow. */
            check_true(PostMessageW(child->window, WM_APP + 72u, 0u, 0) != 0);
        } else check_true(PostMessageW(child->window, WM_APP + 71u, 0u, 0) != 0);
        check_equal(gty_app_components_run(fixture.process.components), 0);
        info("Close callback sent=%u seen=%d phase=%d in-backend=%d intact=%d final-phase=%d", sent,
            fixture.saw_deferred_close, fixture.close_phase, fixture.close_in_backend, fixture.intact_deferred_close,
            fixture.process.control.phase);
        check_true(fixture.saw_deferred_close); check_true(fixture.intact_deferred_close);
        check_equal(fixture.process.control.phase, GTY_PROCESS_CLOSED);
        check_equal(fixture.process.control.failure, GTY_OK); check_equal(fixture.closes, 2u);
        check_null(fixture.app.window); check_null(fixture.app.termio); check_null(fixture.app.font);
        for (size_t i = 0u; i < fixture.process.window_capacity; ++i) check_null(gty_app_surface_at(&fixture.process, i));
        check_equal(gty_app_components_stop(fixture.process.components), GTY_OK);
        check_equal(fixture.closes, 2u);
    }
    }
    it("moves the last foreground single-pane surface through native focus callbacks") {
        gty_config_source_destroy(fixture.app.config_source); fixture.app.config_source = NULL;
        stl_allocator config_file_allocator_2 = gty_heap_allocator();
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),vstr_from_cstr(CLEARTTY_DEFAULT_CONFIG_PATH), 1, gty_app_config_reader, &config_file_allocator_2,
            &fixture.app.config, &fixture.app.config_source, &fixture.app.config_error), GTY_OK);
        gty_font_metrics metrics; check_equal(gty_font_get_metrics(fixture.app.font, &metrics), GTY_OK);
        RECT client, bounds; check_true(GetClientRect(fixture.app.window, &client) != 0);
        check_true(GetWindowRect(fixture.app.window, &bounds) != 0);
        check_true(SetWindowPos(fixture.app.window, NULL, 0, 0,
            bounds.right-bounds.left + 120*(int)metrics.cell_width-client.right,
            bounds.bottom-bounds.top + 30*(int)metrics.cell_height-client.bottom,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        (void)ShowWindow(fixture.app.window, SW_SHOWNORMAL);
        (void)SetForegroundWindow(fixture.app.window); (void)SetFocus(fixture.app.window);
        check_equal(fixture.process.control.failure, GTY_OK);
        gty_termio *original = fixture.app.termio;
        check_equal(gty_termio_enqueue_input(original, (const uint8_t *)"g", 1u), GTY_OK);
        check_equal(detach_wait_title(original, "tab-green"), GTY_OK);
        check_equal(gty_input_parse_keys(vstr_from_cstr("F9=detach_tab"), &fixture.app.input.keys), GTY_OK);
        check_true(PostMessageW(fixture.app.window, WM_KEYDOWN, VK_F9, 0) != 0);
        check_true(PostThreadMessageW(GetCurrentThreadId(), WM_QUIT, 0u, 0) != 0);
        int result = gty_app_run(&fixture.process);
        info("Focused last-tab detach: run=%d process=%d source=%d", result, fixture.process.control.failure, fixture.app.lifecycle.failure);
        check_equal(result, 0); check_equal(fixture.process.control.failure, GTY_OK);
        check_true(gty_app_surface_at(&fixture.process, 1)->termio == original);
    }
    for (unsigned zoomed = 0u; zoomed < 2u; ++zoomed) {
    it("moves a full split tab and independent resources without restarting sessions zoomed=%u", zoomed) {
        gty_app *source = &fixture.app;
        check_equal(gty_app_split(source, true), GTY_OK);
        check_equal(gty_app_resize_pane(source, true, false), GTY_OK);
        check_equal(detach_wait_title(source->termio, "tab-blue"), GTY_OK);
        stl_allocator names={source->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        check_equal(gty_owned_bytes_copy(names,vstr_from_cstr("work"),GTY_APP_MAX_TAB_NAME_BYTES,&source->tab_set.items[0].name),GTY_OK);
        if (zoomed != 0u) check_equal(gty_app_toggle_pane_zoom(source), GTY_OK);
        gty_app_tab original = source->tab_set.items[0]; gty_font *original_font = source->font;
        uint32_t cols = source->render_layout.cols, rows = source->render_layout.rows;
        check_equal(gty_termio_selection_begin(source->termio, 0u, 0u), GTY_OK);
        check_equal(gty_termio_selection_update(source->termio, 0u, 3u, true), GTY_OK);
        check_equal(gty_app_detach(source, false), GTY_OK);
        gty_app *child = gty_app_surface_at(&fixture.process, 1); check_not_null(child);
        check_null(source->window); check_null(source->termio); check_equal(source->tab_set.model.count, (size_t)0u);
        check_equal(fixture.ptys, 2u); check_equal(child->tab_set.model.count, (size_t)1u);
        check_true(gty_app_tab_termio(&child->tab_set.items[0]) == gty_app_tab_termio(&original)); check_true(child->tab_set.items[0].name.bytes.data == original.name.bytes.data);
        check_equal(child->tab_set.items[0].topology.zoomed, zoomed != 0u);
        check_equal(child->render_layout.cols, cols); check_equal(child->render_layout.rows, rows);
        check_equal(child->tab_set.items[0].topology.split.nodes[0].ratio, original.topology.split.nodes[0].ratio);
        for (size_t i = 0u; i < GTY_SPLIT_MAX_PANES; ++i) check_true(child->tab_set.items[0].owners[i] == original.owners[i]);
        check_true(child->font != original_font); check_true(child->config_source != source->config_source);
        check_equal(child->config.generation, 3);
        check_true(child->config.font.file.data != source->config.font.file.data);
        check_true(gty_app_message_owner(&fixture.process, child->tab_control) == child);
        gty_selection selection; check_equal(gty_termio_selection_get(child->termio, &selection), GTY_OK);
        check_true(selection.active);
        /* Root storage and config may now disappear without invalidating child. */
        gty_config_source_destroy(source->config_source); source->config_source = NULL;
        check_equal(gty_termio_enqueue_input(child->termio, (const uint8_t *)"g", 1u), GTY_OK);
        check_equal(detach_wait_title(child->termio, "tab-green"), GTY_OK);
        check_equal(gty_app_new_tab(child), GTY_OK); check_equal(fixture.ptys, 3u);
        check_equal(detach_wait_title(child->termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_reload_config(child), GTY_OK); check_equal(child->config.generation, 4);
        check_equal(gty_app_cycle_tab(child, true), GTY_OK); check_true(child->termio == gty_app_tab_termio(&original));
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves the original pane and tab on independent name allocation refusal capacity=%u",capacity) {
        check_equal(gty_app_split(&fixture.app,true),GTY_OK);
        check_equal(detach_wait_title(fixture.app.termio,"tab-blue"),GTY_OK);
        uint32_t id=fixture.app.tab_set.items[0].id;
        check_equal(gty_app_set_tab_name(&fixture.app,id,vstr_from_cstr("moving")),GTY_OK);
        const char *name=fixture.app.tab_set.items[0].name.bytes.data;
        gty_termio *focused=fixture.app.termio; gty_app_tab original=fixture.app.tab_set.items[0];
        unsigned renderers=fixture.renderers,ptys=fixture.ptys;
        fixture.name_failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY; fixture.reject_name=true;
        gty_status status=gty_app_detach(&fixture.app,true); fixture.reject_name=false;
        check_equal(status,capacity?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_equal(fixture.name_refusals,(size_t)1u);
        check_equal(fixture.renderers,renderers); check_equal(fixture.ptys,ptys);
        check_equal(gty_window_registry_used(fixture.process.windows),(size_t)1u);
        check_true(fixture.app.termio==focused); check_true(fixture.app.tab_set.items[0].name.bytes.data==name);
        check_equal(fixture.app.tab_set.items[0].name.bytes.data,"moving");
        const gty_tab_topology *topology=&fixture.app.tab_set.items[0].topology;
        check_equal(topology->focused_pane,original.topology.focused_pane); check_equal(topology->zoomed,original.topology.zoomed);
        for (size_t i=0u;i<GTY_SPLIT_MAX_NODES;++i) {
            const gty_split_node *now=&topology->split.nodes[i],*before=&original.topology.split.nodes[i];
            check_equal(now->first,before->first); check_equal(now->second,before->second); check_equal(now->pane,before->pane);
            check_equal(now->branch,before->branch); check_equal(now->vertical,before->vertical); check_equal(now->used,before->used);
            check_equal(now->ratio,before->ratio);
        }
        for (size_t i=0u;i<GTY_SPLIT_MAX_PANES;++i) check_true(fixture.app.tab_set.items[0].owners[i]==original.owners[i]);
        check_equal(fixture.process.control.failure,GTY_OK);
    }
    }
    it("moves the focused pane and preserves the source worker and remaining session") {
        gty_app *source = &fixture.app; gty_termio *survivor = source->termio;
        check_equal(gty_app_split(source, true), GTY_OK);
        check_equal(detach_wait_title(source->termio, "tab-blue"), GTY_OK);
        gty_termio *moved = source->termio; gty_render_thread *worker = source->render_thread;
        gty_render_pane rect = gty_app_focused_rect(source);
        stl_allocator names={source->process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        check_equal(gty_owned_bytes_copy(names,vstr_from_cstr("pair"),GTY_APP_MAX_TAB_NAME_BYTES,&source->tab_set.items[0].name),GTY_OK);
        check_equal(gty_app_detach(source, true), GTY_OK);
        gty_app *child = gty_app_surface_at(&fixture.process, 1); check_not_null(child);
        check_true(source->termio == survivor); check_true(source->render_thread == worker);
        check_equal(gty_app_session_count(source), (size_t)1u); check_equal(source->render_layout.count, 1u);
        check_true(child->termio == moved); check_equal(gty_app_session_count(child), (size_t)1u);
        check_equal(child->cols, rect.cols); check_equal(child->rows, rect.rows);
        check_true(child->tab_set.items[0].name.bytes.data != source->tab_set.items[0].name.bytes.data);
        check_true(child->tab_set.items[0].name.allocator.context==&fixture.process);
        check_true(source->tab_set.items[0].name.allocator.context==&fixture.process);
        check_equal(strcmp(child->tab_set.items[0].name.bytes.data, "pair"), 0); check_equal(fixture.ptys, 2u);
        check_equal(gty_termio_enqueue_input(moved, (const uint8_t *)"g", 1u), GTY_OK);
        check_equal(gty_termio_enqueue_input(survivor, (const uint8_t *)"r", 1u), GTY_OK);
        check_equal(detach_wait_title(moved, "tab-green"), GTY_OK);
        check_equal(detach_wait_title(survivor, "tab-red"), GTY_OK);
        /* Closing the original surface must leave its independent sibling alive. */
        (void)SendMessageW(source->window, WM_CLOSE, 0u, 0);
        check_not_null(child->window); check_equal(fixture.process.control.failure, GTY_OK);
        check_equal(gty_app_new_tab(child), GTY_OK); check_equal(fixture.ptys, 3u);
    }
    it("detaches explicit window appearance without retaining its original source") {
        gty_owned_bytes path={0};
        check_equal(gty_app_owned_path(gty_app_retained_allocator(fixture.app.process),vstr_from_cstr("appearance.ini"),fixture.app.config_path.bytes,&path),GTY_OK);
        gty_owned_bytes_destroy(&fixture.app.config_path); fixture.app.config_path=path;
        check_equal(gty_app_reload_config(&fixture.app),GTY_OK);
        check_equal(gty_app_new_tab(&fixture.app),GTY_OK);
        gty_termio *moved = fixture.app.termio;
        check_equal(gty_app_detach(&fixture.app,false),GTY_OK);
        gty_app *child = gty_app_surface_at(&fixture.process,1); check_not_null(child);
        check_true(child->termio == moved); check_equal(fixture.ptys,2u);
        check_within(child->config.window.opacity,.65f,.00001f); check_false(child->config.window.blur);
        check_false(child->native_decorations); check_equal(child->native_backdrop,GTY_WIN32_BACKDROP_TRANSPARENT);
        check_true(child->config_source != fixture.app.config_source);
        (void)SendMessageW(fixture.app.window,WM_CLOSE,0u,0);
        gty_config_source_destroy(fixture.app.config_source); fixture.app.config_source = NULL;
        check_equal(gty_termio_enqueue_input(moved,(const uint8_t *)"g",1u),GTY_OK);
        check_equal(detach_wait_title(moved,"tab-green"),GTY_OK);
    }
    it("moves the selected tab while retaining its neighbour and closes the last window normally") {
        gty_app *source = &fixture.app; gty_termio *survivor = source->termio;
        check_equal(gty_app_new_tab(source), GTY_OK);
        check_equal(detach_wait_title(source->termio, "tab-blue"), GTY_OK);
        gty_termio *moved = source->termio;
        check_equal(gty_app_detach(source, false), GTY_OK);
        gty_app *child = gty_app_surface_at(&fixture.process, 1); check_not_null(child);
        check_true(source->termio == survivor); check_true(child->termio == moved);
        check_equal(source->tab_set.model.count, (size_t)1u); check_equal(fixture.ptys, 2u);
        check_true(PostMessageW(source->window, WM_CLOSE, 0u, 0) != 0);
        check_true(PostMessageW(child->window, WM_CLOSE, 0u, 0) != 0);
        check_equal(gty_app_components_run(fixture.process.components), 0);
        check_false(gty_app_any_surface(&fixture.process));
    }
    it("cleans a prepared native destination and preserves source ownership on renderer rejection") {
        gty_termio *termio = fixture.app.termio; gty_render_thread *worker = fixture.app.render_thread;
        fixture.reject_renderer = true;
        check_equal(gty_app_detach(&fixture.app, false), GTY_OUT_OF_MEMORY);
        check_true(fixture.app.termio == termio); check_true(fixture.app.render_thread == worker);
        check_equal(fixture.app.tab_set.model.count, (size_t)1u); check_equal(fixture.ptys, 1u);
        check_not_null(fixture.app.window); check_false(fixture.process.migrating);
        check_null(gty_app_surface_at(&fixture.process, 1)->window); check_null(gty_app_surface_at(&fixture.process, 1)->termio);
        check_equal(gty_process_collect(&fixture.process.control, gty_app_process_bind(&fixture.process), fixture.process.window_capacity), GTY_OK); check_null(gty_app_surface_at(&fixture.process, 1));
        check_equal(gty_termio_enqueue_input(termio, (const uint8_t *)"g", 1u), GTY_OK);
        check_equal(detach_wait_title(termio, "tab-green"), GTY_OK);
    }
    it("bounds native windows and makes a retired slot available without evicting sessions") {
        gty_app *source = &fixture.app;
        for (size_t slot = 1u; slot < fixture.process.window_capacity; ++slot) {
            check_equal(gty_app_new_tab(source), GTY_OK);
            check_equal(detach_wait_title(source->termio, "tab-blue"), GTY_OK);
            check_equal(gty_app_detach(source, false), GTY_OK);
            check_not_null(gty_app_surface_at(&fixture.process, slot));
        }
        uint64_t available;
        check_equal(gty_app_palette_available(source, &available), GTY_OK);
        check_equal(available & (gty_action_mask(GTY_ACTION_DETACH_TAB) | gty_action_mask(GTY_ACTION_DETACH_PANE)), UINT64_C(0));
        gty_termio *original = source->termio;
        check_equal(gty_app_detach(source, false), GTY_CAPACITY_EXCEEDED);
        check_true(source->termio == original); check_equal(fixture.ptys, (unsigned)fixture.process.window_capacity);
        (void)SendMessageW(gty_app_surface_at(&fixture.process, 3)->window, WM_CLOSE, 0u, 0);
        check_equal(gty_process_collect(&fixture.process.control, gty_app_process_bind(&fixture.process), fixture.process.window_capacity), GTY_OK); check_null(gty_app_surface_at(&fixture.process, 3));
        check_equal(gty_app_palette_available(source, &available), GTY_OK);
        check_true((available & gty_action_mask(GTY_ACTION_DETACH_TAB)) != 0u);
        check_equal(gty_app_detach(source, true), GTY_OK); /* Single pane moves the full tab. */
        check_true(gty_app_surface_at(&fixture.process, 3)->termio == original);
        check_equal(fixture.ptys, (unsigned)fixture.process.window_capacity);
    }
    it("cleans moved sole owners after a destination UI failure and propagates the original error") {
        fixture.reject_tab_item = true;
        gty_status status = gty_app_detach(&fixture.app, false);
        check_equal(status, GTY_OUT_OF_MEMORY);
        check_equal(fixture.app.tab_set.model.count, (size_t)0u); check_null(fixture.app.termio);
        gty_app *child = gty_app_surface_at(&fixture.process, 1); check_not_null(child);
        check_null(child->window); check_null(child->termio); check_null(child->render_thread);
        check_equal(child->tab_set.model.count, (size_t)0u); check_equal(fixture.ptys, 1u);
        gty_app_input_result(&fixture.app, status);
        check_equal(gty_app_run(&fixture.process), 1);
        check_equal(fixture.process.control.failure, GTY_OUT_OF_MEMORY);
    }
    it("fences input across all windows after the first surface error") {
        gty_termio *original = fixture.app.termio;
        check_equal(gty_app_new_tab(&fixture.app), GTY_OK);
        check_equal(detach_wait_title(fixture.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_detach(&fixture.app, false), GTY_OK);
        gty_app *child = gty_app_surface_at(&fixture.process, 1); check_not_null(child);
        (void)SendMessageW(child->window, WM_CHAR, 0xdc00u, 0);
        check_equal(fixture.process.control.failure, GTY_INVALID_DATA);
        (void)SendMessageW(fixture.app.window, WM_CHAR, 0xd800u, 0);
        check_equal(fixture.app.input.high_surrogate, (uint16_t)0u);
        check_equal(detach_wait_title(original, "tab-blue"), GTY_OK);
        check_equal(gty_app_run(&fixture.process), 1);
        check_equal(gty_app_components_stop(fixture.process.components), GTY_OK);
        check_false(gty_app_any_surface(&fixture.process));
    }
    for (unsigned pane = 0u; pane < 2u; ++pane) {
    it("publishes both owners before a source post-ACK callback fails pane=%u", pane) {
        fixture.retained = fixture.app.termio;
        if (pane != 0u) check_equal(gty_app_split(&fixture.app, true), GTY_OK);
        else check_equal(gty_app_new_tab(&fixture.app), GTY_OK);
        check_equal(detach_wait_title(fixture.app.termio, "tab-blue"), GTY_OK);
        fixture.transferred = fixture.app.termio;
        check_equal(gty_app_set_tab_name(&fixture.app, fixture.app.tab_set.items[gty_app_active_tab(&fixture.app)].id,
            vstr_from_cstr("moving")), GTY_OK);
        fixture.observe_transfer = true;
        check_true(SetWindowSubclass(fixture.app.window, detach_observe_commit, 77u, (DWORD_PTR)&fixture) != 0);
        gty_status status = gty_app_detach(&fixture.app, pane != 0u);
        info("Observed=%d coherent=%d process=%d", fixture.saw_transfer, fixture.coherent_transfer, fixture.process.control.failure);
        check_true(fixture.saw_transfer); check_true(fixture.coherent_transfer);
        check_equal(status, GTY_DEPENDENCY_ERROR);
        check_true(fixture.app.termio == fixture.retained);
        check_equal(fixture.app.tab_set.model.count, (size_t)1u); check_equal(gty_app_active_tab(&fixture.app), (size_t)0u);
        check_equal(gty_app_session_count(&fixture.app), (size_t)1u);
        gty_app *destination = gty_app_surface_at(&fixture.process, 1); check_not_null(destination);
        check_null(destination->window); check_null(destination->termio); check_equal(destination->tab_set.model.count, (size_t)0u);
        if (pane != 0u) check_equal(fixture.app.tab_set.items[0].name.bytes.data, "moving");
        check_equal(fixture.process.control.failure, GTY_DEPENDENCY_ERROR);
        check_equal(fixture.closes, 1u); /* Destination retired the moved Session. */
        check_equal(gty_app_components_stop(fixture.process.components), GTY_OK);
        check_equal(fixture.closes, 2u); /* Remaining source closed before provider teardown. */
    }
    }
    it("gates composing and blocking dialogs before preparing a destination") {
        fixture.app.input.composing = true;
        check_equal(gty_app_detach(&fixture.app, false), GTY_INVALID_STATE);
        fixture.app.input.composing = false;
        check_equal(gty_app_rename_tab(&fixture.app), GTY_OK); check_not_null(fixture.app.rename_dialog);
        check_equal(gty_app_detach(&fixture.app, true), GTY_INVALID_STATE);
        check_equal(fixture.renderers, 1u); check_equal(fixture.ptys, 1u);
        check_null(gty_app_surface_at(&fixture.process, 1));
    }
    }
    group("tab transfer cases:") {
    for (unsigned zoomed = 0u; zoomed < 2u; ++zoomed) {
    it("merges an existing split tab without replacing sessions or window resources zoomed=%u",zoomed) {
        gty_app *destination;
        check_equal(transfer_pair(&fixture,&destination),GTY_OK);
        check_equal(gty_app_new_tab(&fixture.app),GTY_OK);
        check_equal(gty_app_split(&fixture.app,true),GTY_OK);
        if (zoomed != 0u) check_equal(gty_app_toggle_pane_zoom(&fixture.app),GTY_OK);
        size_t active = gty_app_active_tab(&fixture.app);
        uint32_t local_id = fixture.app.tab_set.items[active].id;
        check_equal(gty_app_set_tab_name(&fixture.app,local_id,vstr_from_cstr("moving")),GTY_OK);
        gty_app_tab moved = fixture.app.tab_set.items[active];
        gty_tab_token token = gty_tab_registration_identity(moved.identity);
        gty_termio *io = fixture.app.termio;
        gty_font *font = destination->font; gty_gl_renderer *renderer = destination->renderer;
        uint32_t fresh = destination->tab_set.model.next_id;
        uint64_t threads = fixture.process.threads.used, tabs = fixture.process.tabs.used;
        unsigned ptys = fixture.ptys;
        check_equal(gty_app_merge_tab(&fixture.app,local_id,destination,zoomed),GTY_OK);
        check_equal(fixture.app.tab_set.model.count,(size_t)1u);
        check_equal(destination->tab_set.model.count,(size_t)2u);
        check_equal(gty_app_active_tab(destination),(size_t)zoomed);
        gty_app_tab *actual = &destination->tab_set.items[zoomed];
        check_equal(actual->id,fresh); check_true(actual->identity == moved.identity);
        check_true(actual->name.bytes.data == moved.name.bytes.data);
        check_true(actual->launch.command.bytes.data == moved.launch.command.bytes.data);
        check_equal(memcmp(&actual->topology,&moved.topology,sizeof(moved.topology)),0);
        for (size_t p = 0u; p < GTY_SPLIT_MAX_PANES; ++p) check_true(actual->owners[p] == moved.owners[p]);
        check_true(destination->termio == io); check_true(destination->font == font); check_true(destination->renderer == renderer);
        check_equal(fixture.process.threads.used,threads); check_equal(fixture.process.tabs.used,tabs);
        check_equal(fixture.ptys,ptys); check_equal(fixture.closes,0u);
        gty_app *owner = NULL; size_t index = SIZE_MAX;
        check_equal(gty_app_lookup_tab(&fixture.process,token,&owner,&index),GTY_OK);
        check_true(owner == destination); check_equal(index,(size_t)zoomed);
        wchar_t label[96]; TCITEMW item = {.mask=TCIF_TEXT,.pszText=label,.cchTextMax=96};
        check_true(SendMessageW(destination->tab_control,TCM_GETITEMW,zoomed,(LPARAM)&item) != 0);
        check_equal(wcscmp(label,zoomed ? L"2: moving" : L"1: moving"),0);
    }
    }
    it("closes an empty source and merges at full tab session and thread quotas") {
        gty_app *destination; check_equal(transfer_pair(&fixture,&destination),GTY_OK);
        gty_tab_token token = gty_tab_registration_identity(fixture.app.tab_set.items[0].identity);
        gty_termio *io = fixture.app.termio;
        check_equal(gty_count_budget_reserve(&fixture.process.tabs,gty_count_budget_available(&fixture.process.tabs),&pending_tabs),GTY_OK);
        check_equal(gty_count_budget_reserve(&fixture.process.sessions,gty_count_budget_available(&fixture.process.sessions),&pending_sessions),GTY_OK);
        check_equal(gty_count_budget_reserve(&fixture.process.threads,gty_count_budget_available(&fixture.process.threads),&pending_threads),GTY_OK);
        uint64_t tabs = fixture.process.tabs.used, sessions = fixture.process.sessions.used, threads = fixture.process.threads.used;
        check_equal(gty_app_merge_tab(&fixture.app,fixture.app.tab_set.items[0].id,destination,1u),GTY_OK);
        check_null(fixture.app.window); check_null(fixture.app.render_thread); check_null(fixture.app.termio);
        check_not_null(destination->window); check_true(destination->termio == io);
        check_equal(fixture.process.tabs.used,tabs); check_equal(fixture.process.sessions.used,sessions);
        check_equal(fixture.process.threads.used,threads-1u); check_equal(fixture.ptys,2u); check_equal(fixture.closes,0u);
        check_equal(fixture.process.control.failure,GTY_OK); check_false(gty_process_stopping(&fixture.process.control));
        gty_app *owner; size_t index;
        check_equal(gty_app_lookup_tab(&fixture.process,token,&owner,&index),GTY_OK); check_true(owner == destination);
        MSG message; check_false(PeekMessageW(&message,NULL,WM_QUIT,WM_QUIT,PM_REMOVE) != 0);
    }
    for (size_t point = 1u; point <= 4u; ++point) {
    it("preserves both owner models and workers on metadata admission failure point=%zu",point) {
        gty_app *destination; check_equal(transfer_pair(&fixture,&destination),GTY_OK);
        gty_app_tab source_tab = fixture.app.tab_set.items[0], destination_tab = destination->tab_set.items[0];
        gty_render_thread *source_worker = fixture.app.render_thread, *destination_worker = destination->render_thread;
        uint64_t bytes = gty_app_cpu_bytes(&fixture.process), threads = fixture.process.threads.used;
        fixture.allocation_calls=0u; fixture.allocation_fail_at=point;
        gty_status status = gty_app_merge_tab(&fixture.app,source_tab.id,destination,0u);
        fixture.allocation_fail_at=0u;
        check_equal(status,GTY_OUT_OF_MEMORY); check_equal(fixture.allocation_calls,point);
        check_true(fixture.app.render_thread == source_worker); check_true(destination->render_thread == destination_worker);
        check_true(fixture.app.tab_set.items[0].identity == source_tab.identity);
        check_true(destination->tab_set.items[0].identity == destination_tab.identity);
        check_equal(fixture.app.tab_set.model.count,(size_t)1u); check_equal(destination->tab_set.model.count,(size_t)1u);
        check_equal(fixture.process.threads.used,threads); check_equal(gty_app_cpu_bytes(&fixture.process),bytes);
        check_false(fixture.process.migrating); check_equal(fixture.closes,0u);
    }
    }
    for (unsigned close = 0u; close < 2u; ++close) {
    it("publishes both identities before native callbacks and defers target closure close=%u",close) {
        gty_app *destination; check_equal(transfer_pair(&fixture,&destination),GTY_OK);
        check_equal(gty_app_new_tab(&fixture.app),GTY_OK);
        uint32_t id = fixture.app.tab_set.items[gty_app_active_tab(&fixture.app)].id;
        transfer_commit_probe probe = {.source=&fixture.app,.destination=destination,
            .token=gty_tab_registration_identity(fixture.app.tab_set.items[gty_app_active_tab(&fixture.app)].identity),.close=close != 0u};
        check_true(SetWindowSubclass(destination->tab_control,transfer_observe,81u,(DWORD_PTR)&probe) != 0);
        gty_status status = gty_app_merge_tab(&fixture.app,id,destination,0u);
        check_equal(status,close ? GTY_OK : GTY_OUT_OF_MEMORY);
        check_true(probe.observed); check_true(probe.coherent);
        check_equal(fixture.app.tab_set.model.count,(size_t)1u);
        if (close) { check_true(probe.retained); check_null(destination->window); check_equal(fixture.closes,2u); }
        else { check_equal(destination->tab_set.model.count,(size_t)2u); check_equal(fixture.closes,0u); check_equal(fixture.process.control.failure,GTY_OUT_OF_MEMORY); }
    }
    }
    it("keeps committed owners coherent when the first replacement worker cannot be allocated") {
        gty_app *destination; check_equal(transfer_pair(&fixture,&destination),GTY_OK);
        check_equal(gty_app_new_tab(&fixture.app),GTY_OK);
        uint32_t id = fixture.app.tab_set.items[gty_app_active_tab(&fixture.app)].id;
        gty_tab_token token = gty_tab_registration_identity(fixture.app.tab_set.items[gty_app_active_tab(&fixture.app)].identity);
        uint64_t threads = fixture.process.threads.used;
        fixture.allocation_calls=0u; fixture.allocation_fail_at=5u;
        gty_status status = gty_app_merge_tab(&fixture.app,id,destination,0u);
        fixture.allocation_fail_at=0u;
        check_equal(status,GTY_OUT_OF_MEMORY); check_equal(fixture.allocation_calls,(size_t)5u);
        check_null(fixture.app.render_thread); check_null(destination->render_thread);
        check_equal(fixture.app.tab_set.model.count,(size_t)1u); check_equal(destination->tab_set.model.count,(size_t)2u);
        gty_app *owner; size_t index;
        check_equal(gty_app_lookup_tab(&fixture.process,token,&owner,&index),GTY_OK); check_true(owner == destination);
        check_equal(fixture.process.control.failure,GTY_OUT_OF_MEMORY); check_equal(fixture.process.threads.used,threads);
        check_equal(fixture.ptys,3u); check_equal(fixture.closes,0u); check_false(fixture.process.migrating);
    }
    it("retires the empty source even when the merged destination closes in a native callback") {
        gty_app *destination; check_equal(transfer_pair(&fixture,&destination),GTY_OK);
        uint32_t id = fixture.app.tab_set.items[0].id;
        transfer_commit_probe probe = {.source=&fixture.app,.destination=destination,.token=gty_tab_registration_identity(fixture.app.tab_set.items[0].identity),.close=true};
        check_true(SetWindowSubclass(destination->tab_control,transfer_observe,81u,(DWORD_PTR)&probe) != 0);
        check_equal(gty_app_merge_tab(&fixture.app,id,destination,0u),GTY_OK);
        check_true(probe.observed); check_true(probe.coherent); check_true(probe.retained);
        check_null(fixture.app.window); check_null(destination->window); check_equal(fixture.closes,2u);
        check_equal(fixture.process.sessions.used,UINT64_C(0));
        /* The process GUI controller outlives its last window until finish. */
        check_equal(fixture.process.threads.used,fixture.process.gui_charge.units);
        check_equal(gty_app_components_stop(fixture.process.components),GTY_OK);
        check_equal(fixture.process.threads.used,UINT64_C(0));
    }
    for (unsigned error = 0u; error < 2u; ++error) {
    it("defers process shutdown until the actual merge dispatch returns its native borrows error=%u",error) {
        gty_app *destination; check_equal(transfer_pair(&fixture,&destination),GTY_OK);
        check_equal(gty_app_new_tab(&fixture.app),GTY_OK);
        transfer_commit_probe probe = {.source=&fixture.app,.destination=destination,.close_process=true,.report_error=error != 0u,
            .token=gty_tab_registration_identity(fixture.app.tab_set.items[gty_app_active_tab(&fixture.app)].identity),.status=GTY_INVALID_STATE};
        check_true(SetWindowSubclass(destination->tab_control,transfer_observe,81u,(DWORD_PTR)&probe) != 0);
        check_true(SetWindowSubclass(fixture.app.window,transfer_observe,82u,(DWORD_PTR)&probe) != 0);
        check_true(PostMessageW(fixture.app.window,WM_APP+73u,0u,0) != 0);
        check_equal(gty_app_components_run(fixture.process.components),error ? 1 : 0);
        check_equal(probe.status,error ? GTY_DEPENDENCY_ERROR : GTY_OK); check_true(probe.observed); check_true(probe.coherent);
        check_true(probe.in_backend); check_true(probe.retained);
        check_equal(fixture.process.control.phase,GTY_PROCESS_CLOSED); check_equal(fixture.process.control.failure,error ? GTY_DEPENDENCY_ERROR : GTY_OK);
        check_equal(fixture.closes,3u); check_null(fixture.app.window);
        check_equal(fixture.process.sessions.used,UINT64_C(0)); check_equal(fixture.process.threads.used,UINT64_C(0));
    }
    }
    it("classifies registered strips insertion points content and blocked targets") {
        gty_app *destination; check_equal(transfer_pair(&fixture,&destination),GTY_OK);
        check_true(SetWindowPos(destination->window,NULL,100,100,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE) != 0);
        POINT point; LPARAM local; gty_tab_drop_target target;
        check_equal(transfer_tab_point(destination,0u,&point,&local),GTY_OK);
        check_equal(gty_app_tab_target_at(&fixture.app,point,destination->tab_control,&target),GTY_OK);
        check_equal(target.kind,GTY_TAB_DROP_MERGE); check_equal(target.position,(size_t)0u);
        check_equal(gty_app_tab_preview(&fixture.app,&target),GTY_OK); check_true(destination->tab_drop_mark);
        check_equal(gty_app_cancel_tab_drag(&fixture.app),GTY_OK); check_false(destination->tab_drop_mark);
        RECT item; check_true(SendMessageW(destination->tab_control,TCM_GETITEMRECT,0u,(LPARAM)&item) != 0);
        point = (POINT){item.right-12,item.top+8}; check_true(ClientToScreen(destination->tab_control,&point) != 0);
        check_equal(gty_app_tab_target_at(&fixture.app,point,destination->window,&target),GTY_OK);
        check_equal(target.kind,GTY_TAB_DROP_MERGE); check_equal(target.position,(size_t)1u);
        destination->input.composing = true;
        check_equal(gty_app_tab_target_at(&fixture.app,point,destination->tab_control,&target),GTY_OK); check_equal(target.kind,GTY_TAB_DROP_CANCEL);
        check_equal(gty_app_merge_tab(&fixture.app,fixture.app.tab_set.items[0].id,destination,0u),GTY_INVALID_STATE);
        destination->input.composing = false;
        bool *busy[] = {&destination->config_reloading,&destination->applying_appearance,&destination->applying_dpi,
            &destination->native_sizing,&destination->native_menu_loop,&destination->drop_active,&destination->vi_transition,
            &destination->hint_loading,&destination->divider_applying,&fixture.process.quick_executing,
            &fixture.process.notification_activating,&fixture.process.notification_polling};
        for (size_t i = 0u; i < sizeof(busy)/sizeof(*busy); ++i) {
            *busy[i] = true;
            check_false(gty_app_tab_drag_ready(destination));
            check_equal(gty_app_merge_tab(&fixture.app,fixture.app.tab_set.items[0].id,destination,0u),GTY_INVALID_STATE);
            *busy[i] = false;
        }
        point = (POINT){10,10}; check_true(ClientToScreen(destination->window,&point) != 0);
        check_equal(gty_app_tab_target_at(&fixture.app,point,destination->window,&target),GTY_OK); check_equal(target.kind,GTY_TAB_DROP_CANCEL);
        check_equal(gty_app_rename_tab(destination),GTY_OK);
        check_equal(gty_app_merge_tab(&fixture.app,fixture.app.tab_set.items[0].id,destination,0u),GTY_INVALID_STATE);
        (void)SendMessageW(destination->rename_dialog,WM_COMMAND,IDCANCEL,0);
        target = (gty_tab_drop_target){GTY_TAB_DROP_MERGE,destination->registry_token,0u};
        (void)SendMessageW(destination->window,WM_CLOSE,0u,0);
        check_equal(gty_app_tab_drop(&fixture.app,fixture.app.tab_set.items[0].id,point,&target),GTY_OK);
        check_equal(fixture.app.tab_set.model.count,(size_t)1u);
        gty_app_process foreign = {0}; gty_app other = {.process=&foreign};
        check_equal(gty_app_merge_tab(&fixture.app,fixture.app.tab_set.items[0].id,&other,0u),GTY_INVALID_ARGUMENT);
    }
    it("detaches a sole tab through captured native mouse messages at the release point") {
        POINT point; LPARAM first;
        check_equal(transfer_tab_point(&fixture.app,0u,&point,&first),GTY_OK);
        gty_termio *io = fixture.app.termio; gty_tab_token token = gty_tab_registration_identity(fixture.app.tab_set.items[0].identity);
        RECT window; check_true(GetWindowRect(fixture.app.window,&window) != 0);
        point = (POINT){window.right+80,window.top+80};
        POINT release = point; check_true(ScreenToClient(fixture.app.tab_control,&release) != 0);
        LPARAM outside = MAKELPARAM(release.x,release.y);
        (void)SendMessageW(fixture.app.tab_control,WM_LBUTTONDOWN,MK_LBUTTON,first);
        check_not_equal(fixture.app.tab_drag_id,0u);
        HWND control = fixture.app.tab_control;
        (void)SendMessageW(control,WM_MOUSEMOVE,MK_LBUTTON,outside);
        check_true(fixture.app.tab_dragging); check_equal(fixture.app.tab_drag_drop,GTY_TAB_DROP_DETACH);
        (void)SendMessageW(control,WM_LBUTTONUP,0u,outside);
        check_null(fixture.app.window); check_equal(fixture.app.lifecycle.failure,GTY_OK);
        gty_app *destination = gty_app_surface_at(&fixture.process,1u); check_not_null(destination);
        check_true(destination->termio == io); check_equal(fixture.ptys,1u); check_equal(fixture.closes,0u);
        gty_app *owner; size_t index;
        check_equal(gty_app_lookup_tab(&fixture.process,token,&owner,&index),GTY_OK); check_true(owner == destination);
        check_true(GetWindowRect(destination->window,&window) != 0);
        MONITORINFO monitor = {.cbSize=sizeof(monitor)};
        check_true(GetMonitorInfoW(MonitorFromPoint(point,MONITOR_DEFAULTTONEAREST),&monitor) != 0);
        check_true(window.left >= monitor.rcWork.left); check_true(window.top >= monitor.rcWork.top);
        check_true(window.right <= monitor.rcWork.right); check_true(window.bottom <= monitor.rcWork.bottom);
    }
    it("merges through the real destination hit-test and cancels preview with Escape") {
        gty_app *destination; check_equal(transfer_pair(&fixture,&destination),GTY_OK);
        check_equal(gty_app_new_tab(&fixture.app),GTY_OK);
        (void)ShowWindow(fixture.app.window,SW_SHOWNORMAL); (void)ShowWindow(destination->window,SW_SHOWNORMAL);
        check_true(SetWindowPos(destination->window,HWND_TOPMOST,180,180,0,0,SWP_NOSIZE|SWP_NOACTIVATE) != 0);
        POINT point, unused; LPARAM first, destination_local;
        check_equal(transfer_tab_point(&fixture.app,gty_app_active_tab(&fixture.app),&unused,&first),GTY_OK);
        check_equal(transfer_tab_point(destination,0u,&point,&destination_local),GTY_OK);
        check_true(GetAncestor(WindowFromPoint(point),GA_ROOTOWNER) == destination->window);
        POINT release = point; check_true(ScreenToClient(fixture.app.tab_control,&release) != 0);
        LPARAM drop = MAKELPARAM(release.x,release.y);
        gty_termio *io = fixture.app.termio;
        for (unsigned cancel = 1u; ; --cancel) {
            (void)SendMessageW(fixture.app.tab_control,WM_LBUTTONDOWN,MK_LBUTTON,first);
            (void)SendMessageW(fixture.app.tab_control,WM_MOUSEMOVE,MK_LBUTTON,drop);
            check_equal(fixture.app.tab_drag_drop,GTY_TAB_DROP_MERGE); check_true(destination->tab_drop_mark);
            if (cancel) {
                (void)SendMessageW(fixture.app.window,WM_KEYDOWN,VK_ESCAPE,0);
                check_false(destination->tab_drop_mark); check_equal(fixture.app.tab_drag_id,0u);
                (void)SendMessageW(fixture.app.tab_control,WM_LBUTTONUP,0u,drop);
                check_equal(fixture.app.tab_set.model.count,(size_t)2u); check_equal(destination->tab_set.model.count,(size_t)1u);
            } else { (void)SendMessageW(fixture.app.tab_control,WM_LBUTTONUP,0u,drop); break; }
        }
        check_equal(fixture.app.lifecycle.failure,GTY_OK); check_equal(destination->lifecycle.failure,GTY_OK);
        check_equal(fixture.app.tab_set.model.count,(size_t)1u); check_equal(destination->tab_set.model.count,(size_t)2u);
        check_true(destination->termio == io); check_false(destination->tab_drop_mark); check_equal(fixture.ptys,3u); check_equal(fixture.closes,0u);
    }
    }
}
