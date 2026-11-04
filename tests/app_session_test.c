/* Actual private GUI adapters with a dedicated Session-domain fixture. */
#include "../src/apprt/win32/app.c"
#include "app_option_fixture.h"
#include <tinytest.h>

typedef struct session_native_fixture {
    gty_app app;
    gty_app_process process;
    unsigned fault, fonts, renderers, ptys, closes, closed_sessions;
    HWND prepared_window;
    WNDPROC close_proc;
    bool watch_close, close_order_ok, destroy_was_fenced, nested_close_returned;
    unsigned close_in_renderer;
    bool construction_close_deferred, renderer_returned, global_close_after_callback;
    bool watch_threads;
    uint64_t threads_at_close;
} session_native_fixture;
static gty_status session_font(void *self, const gty_app_font_request *request, gty_font **out) {
    session_native_fixture *f = self; ++f->fonts;
    return gty_font_create_chain(request->allocator, request->sources, request->source_count, &request->options,
        request->icon_height_scale, &request->axes, request->weight, out);
}
static gty_status session_renderer(void *self, const gty_gl_renderer_config *config, gty_gl_renderer **out) {
    session_native_fixture *f = self; ++f->renderers; f->prepared_window = config->native_window;
    if (f->close_in_renderer) {
        if (f->close_in_renderer == 1u) (void)SendMessageW(config->native_window, WM_CLOSE, 0u, 0);
        else gty_app_process_close(&f->process);
        f->construction_close_deferred = f->app.lifecycle.opening && f->app.lifecycle.stopping &&
            f->app.lifecycle.close_phase == GTY_WINDOW_CLOSE_READY && f->app.font == config->font && f->app.window != NULL;
    }
    gty_status status = gty_gl_renderer_create(config, out);
    f->renderer_returned = true;
    return status;
}
static gty_status session_launch(void *self, stl_allocator allocator, const gty_session_options *request, gty_termio **out) {
    session_native_fixture *f = self; ++f->ptys; return gty_termio_launch(allocator, request, out);
}
static void session_io_close(void *self, gty_termio *io) {
    session_native_fixture *f = self;
    ++f->closed_sessions;
    if (f->watch_threads) f->threads_at_close = f->process.threads.used;
    if (f->close_in_renderer == 2u) f->global_close_after_callback =
        f->renderer_returned && !f->process.control.in_backend;
    if (f->watch_close) f->close_order_ok = f->app.lifecycle.stopping &&
        f->app.lifecycle.close_phase == GTY_WINDOW_CLOSE_ACTIVE && f->app.render_thread == NULL &&
        f->app.rename_dialog == NULL && f->app.links_dialog == NULL && f->app.find_dialog == NULL &&
        f->app.profile_dialog == NULL && f->app.palette_dialog == NULL && f->app.link_tooltip == NULL;
    gty_app_session_close(self, io);
}
static gty_status session_selection(void *self, gty_session_selection_backend *out) {
    session_native_fixture *f = self;
    if (f->fault == 5u) return GTY_TIMEOUT;
    if (f->fault == 6u) { *out = (gty_session_selection_backend){0}; return GTY_OK; }
    return gty_app_session_selection(self, out);
}
static gty_status session_links(void *self, gty_session_links_backend *out) {
    session_native_fixture *f = self;
    if (f->fault == 7u) return GTY_TIMEOUT;
    if (f->fault == 8u) { *out = (gty_session_links_backend){0}; return GTY_OK; }
    return gty_app_session_links(self, out);
}
static gty_status session_ime(void *self, gty_session_ime_backend *out) {
    session_native_fixture *f = self;
    if (f->fault == 9u) return GTY_TIMEOUT;
    if (f->fault == 10u) { *out = (gty_session_ime_backend){0}; return GTY_OK; }
    return gty_app_session_ime(self, out);
}
CMETA_IMPLEMENTS(gty_app_font_factory, session_fonts, 0u, .create = session_font);
CMETA_IMPLEMENTS(gty_app_render_factory, session_renderers, 0u, .create = session_renderer);
CMETA_IMPLEMENTS(gty_session_backend, session_ptys, 0u, .runtime_threads = gty_app_session_runtime_threads, .create = session_launch,
    .directory = gty_app_session_directory,
    .progress = gty_app_session_progress,
    .notification = gty_app_session_notification,
    .close = session_io_close, .poll_exit = gty_app_session_poll_exit,
    .input_modes = gty_app_session_input_modes, .scroll_view = gty_app_session_scroll_view,
    .enqueue_input = gty_app_session_enqueue_input, .enqueue_paste = gty_app_session_enqueue_paste,
    .copy_title = gty_app_session_copy_title, .history_info = gty_app_session_history_info,
    .service_clipboard = gty_app_session_service_clipboard,
    .dimensions = gty_app_session_dimensions, .copy_transcript = gty_app_session_copy_transcript,
    .selection = session_selection, .links = session_links, .ime = session_ime);
static gty_status session_open(void *self, const gty_app_services *services) {
    return gty_app_process_open(&((session_native_fixture *)self)->process, services);
}
static void session_close(void *self) {
    session_native_fixture *f = self; ++f->closes; gty_app_process_close(&f->process);
}
static int session_run(void *self) { return gty_app_run(&((session_native_fixture *)self)->process); }
static gty_status session_wait_title(gty_termio *io, const char *expected) {
    ULONGLONG deadline = GetTickCount64()+3000u;
    do {
        char title[GTY_VT_MAX_TITLE_BYTES+1u]; size_t length; uint64_t generation;
        gty_status status = gty_termio_copy_title(io, title, sizeof(title), &length, &generation);
        if (status != GTY_OK) return status;
        if (strcmp(title, expected) == 0) return GTY_OK;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return GTY_TIMEOUT;
}
static gty_status session_wait_exit(gty_session *session, uint32_t *out_code) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        gty_status status = gty_session_poll_exit(session, out_code);
        if (status != GTY_TIMEOUT) return status;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return GTY_TIMEOUT;
}
typedef struct session_post_probe { gty_app app; unsigned posts; } session_post_probe;
static gty_status session_count_post(void *self) {
    ++((session_post_probe *)self)->posts;
    return gty_app_window_request_close(self);
}
static LRESULT CALLBACK session_close_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    session_native_fixture *f = (session_native_fixture *)GetWindowLongPtrW(window, GWLP_USERDATA);
    if (message == WM_DESTROY) {
        f->destroy_was_fenced = f->app.lifecycle.close_phase == GTY_WINDOW_CLOSE_ACTIVE &&
            !gty_window_accept_work(&f->app.lifecycle) && f->app.termio == NULL && f->app.renderer == NULL;
        (void)SendMessageW(window, WM_CLOSE, 0u, 0);
        f->nested_close_returned = true;
        (void)SendMessageW(window, WM_CHAR, 0xd800u, 0);
    }
    return CallWindowProcW(f->close_proc, window, message, wparam, lparam);
}
suite("native Session interaction and admission") {
    static session_native_fixture f;
    static gty_app_component_host host;
    static gty_app_services factories;
    static DPI_AWARENESS_CONTEXT previous_dpi;
    static gty_link_uri link_pending, link_opening;
    static gty_owned_bytes clipboard_before,clipboard_observed;
    static gty_app_launch clipboard_launch;
    static tstr clipboard_command;
    static HWND reap_probe_window;
    before_each() {
        f = (session_native_fixture){0}; f.app.process = &f.process;
        f.process.initial = &f.app;
        check_equal(gty_app_memory_open(&f.process,gty_heap_allocator()),GTY_OK);
        f.app.instance = GetModuleHandleW(NULL); f.app.show = SW_HIDE;
        previous_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        check_not_null(previous_dpi);
        gty_config_defaults(&f.app.config); f.app.config.limits.windows_max = 8u;
        f.app.config.limits.sessions_max = 64u;
        f.app.config.limits.tabs_max = 8u; f.app.config.limits.runtime_threads_max = 1024u; f.app.config.limits.panes_per_tab_max = 16u; f.app.config.limits.gpu_storage_bytes_max = UINT64_C(1073741824);
        f.app.config.font.file = (vstr){0}; f.app.config.font.family = vstr_from_cstr("SimSun");
        f.app.config.surface.rows = 4; f.app.rows = 4u;
        f.app.config.surface.cols = 40; f.app.cols = 40u; f.app.config.surface.scrollback_lines = 32;
        tstr option_text_3=tstr_format("\"{}\" --selection-text", CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_3,INT_MAX,&f.app.command),GTY_OK); check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_setup_input(&f.app, NULL), GTY_OK);
        host = (gty_app_component_host){&f, session_open, session_close, session_run};
        factories = (gty_app_services){gty_app_font_factory_bind(&f, &session_fonts_vtable),
            gty_app_render_factory_bind(&f, &session_renderers_vtable), gty_session_backend_bind(&f, &session_ptys_vtable)};
    }
    after_each() {
        if (clipboard_before.bytes.data != NULL && f.app.window != NULL)
            check_equal(gty_app_clipboard_write(&f.app,clipboard_before.bytes),GTY_OK);
        gty_owned_bytes_destroy(&clipboard_before); gty_owned_bytes_destroy(&clipboard_observed);
        gty_app_launch_destroy(&clipboard_launch); tstr_free(clipboard_command); clipboard_command=NULL;
        if (reap_probe_window != NULL) { check_true(DestroyWindow(reap_probe_window) != 0); reap_probe_window = NULL; }
        gty_link_uri_destroy(&link_pending); gty_link_uri_destroy(&link_opening);
        gty_app_components_destroy(f.process.components); f.process.components = NULL;
        gty_app_process_close(&f.process); gty_app_release_storage(&f.app);
        check_equal(gty_app_memory_close(&f.process),GTY_OK);
        MSG message; while (PeekMessageW(&message, NULL, 0u, 0u, PM_REMOVE)) {}
        if (previous_dpi != NULL) (void)SetThreadDpiAwarenessContext(previous_dpi);
        previous_dpi = NULL;
    }
    group("desktop clipboard cases:") {
    for (unsigned permission = 0u; permission < 4u; ++permission) {
    for (unsigned hidden = 0u; hidden < (permission == 3u ? 2u : 1u); ++hidden) {
    it("routes real ConPTY OSC52 permissions and native clipboard replies to the originating Session permission=%u hidden=%u",permission,hidden) {
        f.app.config.clipboard.osc52_read = (permission & GTY_OSC52_READ) != 0u;
        f.app.config.clipboard.osc52_write = (permission & GTY_OSC52_WRITE) != 0u;
        gty_owned_bytes_destroy(&f.app.command);
        tstr option_text_4=tstr_format("\"{}\" --osc52-mode {} {}",CLEARTTY_PTY_CHILD_PATH,
            f.app.config.clipboard.osc52_read ? "1" : "0",f.app.config.clipboard.osc52_write ? "5Lit5paHDQo=" : "c2VudGluZWw=");
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_4,INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host,&factories,&f.process.components),GTY_OK);
        check_true(KillTimer(f.app.window,1u) != 0);
        gty_session *source = gty_app_active_session(&f.app);
        gty_session_token source_identity = gty_session_identity(source);
        check_equal(session_wait_title(gty_session_io(source),"osc52-ready"),GTY_OK);
        stl_allocator clipboard_allocator={&f.process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        gty_status saved_status = gty_app_clipboard_read_text(clipboard_allocator,&f.app,GTY_INPUT_MAX_TEXT_BYTES,false,&clipboard_before);
        if (saved_status != GTY_OK) {
            DWORD error = GetLastError(),pid = 0u; HWND holder = GetOpenClipboardWindow();
            if (holder != NULL) (void)GetWindowThreadProcessId(holder,&pid);
            info("Clipboard snapshot failed: status=%d native=%lu holder=%p pid=%lu owner=%p window=%p thread=%lu",
                (int)saved_status,(unsigned long)error,(void *)holder,(unsigned long)pid,(void *)GetClipboardOwner(),
                (void *)f.app.window,(unsigned long)GetCurrentThreadId());
        }
        check_equal(saved_status,GTY_OK);
        check_equal(gty_app_clipboard_write(&f.app,vstr_from_cstr("sentinel")),GTY_OK);
        if (hidden) {
            check_equal(gty_app_launch_copy(gty_app_retained_allocator(&f.process),&f.app.tab_set.items[0].launch,&clipboard_launch),GTY_OK);
            gty_owned_bytes_destroy(&clipboard_launch.command); clipboard_command = tstr_format("\"{}\" --selection-text",CLEARTTY_PTY_CHILD_PATH);
            check_not_null(clipboard_command);
            check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&f.process),tstr_to_v(clipboard_command),INT_MAX,&clipboard_launch.command),GTY_OK);
            check_equal(gty_app_new_tab_launch(&f.app,&clipboard_launch),GTY_OK);
            check_true(gty_app_active_session(&f.app) != source);
            check_equal(session_wait_title(f.app.termio,"selection-ready"),GTY_OK);
        }
        check_equal(gty_session_enqueue_input(source,vstr_from_cstr("g")),GTY_OK);
        ULONGLONG deadline = GetTickCount64()+4000u; bool checked = false;
        do {
            check_equal(gty_app_reap_tabs(&f.app),GTY_OK);
            gty_session *current = NULL;
            check_equal(gty_session_registry_lookup(f.process.session_registry,source_identity,&current),GTY_OK);
            check_true(current == source);
            char title[64]; size_t length; uint64_t generation;
            check_equal(gty_session_copy_title(source,title,sizeof(title),&length,&generation),GTY_OK);
            if (strcmp(title,"osc52-checked") == 0) { checked = true; break; }
            Sleep(10u);
        } while (GetTickCount64() < deadline);
        check_true(checked);
        /* With reads denied, the child can publish checked before the GUI has
         * consumed its write. The observed title precedes this final GUI poll. */
        check_equal(gty_app_reap_tabs(&f.app),GTY_OK);
        check_equal(gty_app_clipboard_read_text(clipboard_allocator,&f.app,GTY_INPUT_MAX_TEXT_BYTES,false,&clipboard_observed),GTY_OK);
        check_equal(clipboard_observed.bytes.data,f.app.config.clipboard.osc52_write ? "中文\r\n" : "sentinel");
        if (hidden) check_true(gty_app_active_session(&f.app) != source);
        check_equal(gty_session_enqueue_input(source,vstr_from_cstr("z")),GTY_OK);
        uint32_t code; check_equal(session_wait_exit(source,&code),GTY_OK); check_equal(code,0u);
        check_equal(f.app.lifecycle.failure,GTY_OK); check_equal(f.process.control.failure,GTY_OK);
    }
    }
    }
    }
    group("Session owner cases:") {
    it("holds parser and input thread credits until backend close after the render worker joins") {
        f.app.config.limits.runtime_threads_max = 4u;
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(session_wait_title(f.app.termio, "selection-ready"), GTY_OK);
        check_equal(f.process.threads.used, UINT64_C(4)); f.watch_threads = true;
        (void)SendMessageW(f.app.window, WM_CLOSE, 0u, 0);
        check_equal(f.closed_sessions, 1u); check_equal(f.threads_at_close, UINT64_C(3));
        check_equal(f.process.threads.used, UINT64_C(1));
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_equal(f.process.threads.used, UINT64_C(0)); check_null(f.process.gui_charge.budget);
    }
    it("resolves a delayed hyperlink preview through the process Session identity index") {
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(session_wait_title(f.app.termio, "selection-ready"), GTY_OK);
        gty_session *session = gty_app_active_session(&f.app);
        char uri[GTY_LINK_MAX_BYTES+1u]; size_t length; uint64_t generation;
        check_equal(gty_session_copy_hyperlink(session, 0u, 0u, uri, sizeof(uri), &length, &generation), GTY_OK);
        f.app.link_source = gty_session_identity(session); f.app.link_generation = generation;
        (void)SendMessageW(f.app.window, WM_TIMER, 1u, 0);
        check_equal(f.app.lifecycle.failure, GTY_OK); check_equal(f.process.control.failure, GTY_OK);
        check_equal(f.app.link_source.id, gty_session_identity(session).id);
        check_equal(gty_session_registry_used(f.process.session_registry), (size_t)1u);
    }
    it("propagates a retired preview identity without dereferencing the destroyed Session") {
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(session_wait_title(f.app.termio, "selection-ready"), GTY_OK);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        gty_session_token retired = gty_session_identity(gty_app_active_session(&f.app));
        check_equal(gty_app_close_tab(&f.app), GTY_OK);
        f.app.link_source = retired;
        (void)SendMessageW(f.app.window, WM_TIMER, 1u, 0);
        check_equal(f.app.lifecycle.failure, GTY_INVALID_STATE);
        check_equal(f.app.lifecycle.exit_code, 1); check_equal(f.closed_sessions, 1u);
        check_equal(gty_session_registry_used(f.process.session_registry), (size_t)1u);
        /* Failure posts close. The bootstrap's Component owner stops the graph
         * after run reports failure; run alone does not perform final teardown. */
        check_equal(gty_app_components_run(f.process.components), 1);
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_equal(f.closed_sessions, 2u); check_null(f.process.session_registry);
        /* Stopped graph metadata remains retained until its explicit owner
         * retires. This scenario checks Session retirement, then the root too. */
        gty_app_components_destroy(f.process.components); f.process.components=NULL;
        check_equal(gty_app_cpu_bytes(&f.process),app_fixture_option_bytes(&f.app));
    }
    for (unsigned rejected = 5u; rejected < 11u; ++rejected) {
    it("rolls back a prepared native surface before child creation when facet admission fails, stage=%u", rejected) {
        f.fault = rejected;
        gty_status status = gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components);
        gty_status expected = (rejected & 1u) != 0u ? GTY_TIMEOUT : GTY_INVALID_DATA;
        check_equal(status, expected); check_equal(f.process.control.failure, expected);
        check_equal(f.process.control.phase, GTY_PROCESS_CLOSED); check_null(f.process.components);
        check_equal(f.ptys, 0u); check_equal(f.fonts, 1u); check_equal(f.renderers, 1u); check_equal(f.closes, 1u);
        check_null(f.app.window); check_null(f.app.font); check_null(f.app.renderer); check_null(f.app.render_thread); check_null(f.app.termio);
        check_equal(f.process.window_class, (ATOM)0u);
        if (f.prepared_window != NULL) check_false(IsWindow(f.prepared_window) != 0);
    }
    }
    it("reports a failed native final-window close post instead of successful reaping") {
        gty_app target = {0};
        check_equal(gty_app_reap_close(&target, 42u), GTY_INVALID_STATE);
        check_equal(target.lifecycle.exit_code, 0);
        reap_probe_window = CreateWindowExW(0u, L"STATIC", L"reap-close", WS_POPUP,
            0, 0, 1, 1, NULL, NULL, f.app.instance, NULL);
        check_not_null(reap_probe_window);
        HWND retired = reap_probe_window;
        check_true(DestroyWindow(reap_probe_window) != 0); reap_probe_window = NULL;
        target.window = retired;
        check_equal(gty_app_reap_close(&target, UINT32_C(0xf1234567)), GTY_DEPENDENCY_ERROR);
        check_equal((uint32_t)target.lifecycle.exit_code, UINT32_C(0xf1234567));
    }
    for (unsigned pane = 0u; pane < 2u; ++pane) {
    it("reaps a real exited ConPTY Session after render ACK and posts the final child code, pane=%u", pane) {
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(session_wait_title(f.app.termio, "selection-ready"), GTY_OK);
        gty_session *first = gty_app_active_session(&f.app);
        check_equal(pane != 0u ? gty_app_split(&f.app, true) : gty_app_new_tab(&f.app), GTY_OK);
        gty_session *survivor = gty_app_active_session(&f.app); check_true(survivor != first);
        check_equal(session_wait_title(gty_session_io(survivor), "selection-ready"), GTY_OK);
        gty_window_session_inventory view;
        check_equal(gty_app_reap_inspect(&f.app, &view), GTY_OK); check_equal(view.sessions, (size_t)2u);
        gty_window_session_observation observation;
        check_equal(gty_app_reap_poll(&f.app, 0u, 0u, &observation), GTY_OK);
        check_equal(observation.phase, GTY_WINDOW_SESSION_RUNNING);
        uint32_t code;
        vstr invalid_input = vstr_from_cstr("x");
        check_equal(gty_session_send_text(first, invalid_input), GTY_OK);
        check_equal(session_wait_exit(first, &code), GTY_OK); check_equal(code, 132u);
        check_equal(gty_app_reap_tabs(&f.app), GTY_OK);
        check_false(f.app.reaper.active); check_equal(f.closed_sessions, 1u);
        check_equal(f.app.tab_set.model.count, (size_t)1u);
        check_true(gty_app_active_session(&f.app) == survivor);
        check_equal(gty_render_thread_last_status(f.app.render_thread), GTY_OK);
        check_equal(gty_app_reap_inspect(&f.app, &view), GTY_OK); check_equal(view.sessions, (size_t)1u);
        check_equal(gty_session_send_text(survivor, invalid_input), GTY_OK);
        check_equal(session_wait_exit(survivor, &code), GTY_OK); check_equal(code, 132u);
        check_equal(gty_app_reap_tabs(&f.app), GTY_OK);
        check_equal(f.app.lifecycle.exit_code, 132); check_equal(f.closed_sessions, 1u);
        MSG close;
        check_true(PeekMessageW(&close, f.app.window, WM_CLOSE, WM_CLOSE, PM_REMOVE) != 0);
        (void)DispatchMessageW(&close);
        check_null(f.app.window); check_null(f.app.render_thread); check_null(f.app.renderer);
        check_equal(f.closed_sessions, 2u); check_equal(f.process.control.exit_code, 132);
        check_equal(f.process.control.failure, GTY_OK);
    }
    }
    it("closes actual UI borrows before renderer and Session retirement and coalesces nested close messages") {
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components), GTY_OK);
        check_equal(session_wait_title(f.app.termio, "selection-ready"), GTY_OK);
        check_equal(gty_app_search(&f.app), GTY_OK); check_not_null(f.app.find_dialog);
        check_equal(gty_app_rename_tab(&f.app), GTY_OK); check_not_null(f.app.rename_dialog);
        f.close_proc = (WNDPROC)SetWindowLongPtrW(f.app.window, GWLP_WNDPROC, (LONG_PTR)session_close_proc);
        check_not_null(f.close_proc); f.watch_close = true;
        gty_app_close_surface(&f.app);
        check_true(f.close_order_ok); check_true(f.destroy_was_fenced); check_true(f.nested_close_returned);
        check_equal(f.closed_sessions, 1u); check_null(f.app.window); check_null(f.app.font);
        check_equal(f.app.input.high_surrogate, (uint16_t)0u);
        check_equal(f.app.lifecycle.close_phase, GTY_WINDOW_CLOSE_DONE); check_equal(f.app.lifecycle.failure, GTY_OK);
        gty_app_close_surface(&f.app); check_equal(f.closed_sessions, 1u);
        check_equal(f.process.control.failure, GTY_OK);
    }
    it("propagates an error-close post failure while keeping the first window and process error") {
        static session_post_probe target;
        target = (session_post_probe){0}; target.app.process = &f.process;
        reap_probe_window = CreateWindowExW(0u, L"STATIC", L"window-failure", WS_POPUP,
            0, 0, 1, 1, NULL, NULL, f.app.instance, NULL);
        check_not_null(reap_probe_window);
        HWND retired = reap_probe_window;
        check_true(DestroyWindow(reap_probe_window) != 0); reap_probe_window = NULL;
        target.app.window = retired;
        gty_window_backend_vtable table = gty_app_window_vtable;
        table.request_close = session_count_post;
        gty_window_backend port = gty_window_backend_bind(&target.app, &table);
        check_equal(gty_window_fail(&target.app.lifecycle, port, GTY_IO_ERROR), GTY_DEPENDENCY_ERROR);
        check_equal(target.app.lifecycle.failure, GTY_IO_ERROR); check_equal(f.process.control.failure, GTY_IO_ERROR);
        check_equal(gty_window_exit_status(&target.app.lifecycle), 1); check_equal(target.posts, 1u);
        check_equal(gty_window_fail(&target.app.lifecycle, port, GTY_TIMEOUT), GTY_IO_ERROR);
        check_equal(target.posts, 1u);
    }
    for (unsigned process_close = 0u; process_close < 2u; ++process_close) {
    it("defers closure inside renderer construction through the correct opening borrow, process=%u", process_close) {
        f.close_in_renderer = process_close != 0u ? 2u : 1u;
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components),
            process_close != 0u ? GTY_CLOSED : GTY_OK);
        check_true(f.construction_close_deferred); check_true(f.renderer_returned); check_false(f.app.lifecycle.opening);
        check_equal(f.app.lifecycle.close_phase, GTY_WINDOW_CLOSE_DONE);
        check_null(f.app.window); check_null(f.app.font); check_null(f.app.renderer); check_null(f.app.render_thread);
        check_equal(f.closed_sessions, 1u);
        if (process_close != 0u) {
            check_true(f.global_close_after_callback); check_null(f.process.components);
            check_equal(f.process.control.failure, GTY_CLOSED);
        } else {
            check_equal(f.process.control.failure, GTY_OK);
            check_equal(gty_app_components_run(f.process.components), 0);
        }
    }
    }
    it("keeps link opening owners alive after dialog cleanup and rejects replaced ConPTY targets") {
        gty_owned_bytes_destroy(&f.app.command); tstr option_text_5=tstr_format("\"{}\" --link-picker", CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_5,INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(session_wait_title(f.app.termio, "links-ready"), GTY_OK);
        gty_session *session = gty_app_active_session(&f.app);
        check_equal(gty_app_links(&f.app), GTY_OK); check_equal(f.app.links.snapshot->count, (size_t)2u);
        const gty_link_target *target = &f.app.links.snapshot->targets[0];
        uint32_t row = target->row, col = target->col; uint64_t generation = f.app.links.snapshot->generation;
        stl_allocator uri_allocator=gty_app_retained_allocator(&f.process);
        uint64_t retained=f.process.retained_bytes;
        check_equal(gty_link_uri_copy(uri_allocator,target->uri,&link_pending),GTY_OK);
        check_equal(f.process.retained_bytes,retained+target->uri.len+1u);
        check_equal(gty_session_link_take(session, row, col, generation, &link_pending, &link_opening), GTY_OK);
        check_null(link_pending.uri.data); check_equal(link_opening.uri.data, "https://first.invalid/target");
        gty_link_uri_destroy(&link_opening); check_equal(f.process.retained_bytes,retained);
        check_equal(gty_session_links_prepare_open(uri_allocator,&f.app.links, session, 0u, &link_opening), GTY_OK);
        check_true(DestroyWindow(f.app.links_dialog) != 0); check_null(f.app.links.snapshot); check_null(f.app.links.source);
        check_equal(link_opening.uri.data, "https://first.invalid/target");
        check_equal(f.process.retained_bytes,retained+link_opening.uri.len+1u);
        gty_link_uri_destroy(&link_opening); check_equal(f.process.retained_bytes,retained);
        check_equal(gty_app_links(&f.app), GTY_OK);
        check_equal(gty_link_uri_copy(uri_allocator,vstr_from_cstr("https://first.invalid/target"),&link_pending),GTY_OK);
        check_equal(gty_session_enqueue_input(session, vstr_from_cstr("n")), GTY_OK);
        check_equal(session_wait_title(f.app.termio, "links-replaced"), GTY_OK);
        check_equal(gty_session_link_take(session, row, col, generation, &link_pending, &link_opening), GTY_OK);
        check_not_null(link_pending.uri.data); check_null(link_opening.uri.data);
        check_equal(gty_session_links_prepare_open(uri_allocator,&f.app.links, session, 0u, &link_opening), GTY_OK); check_null(link_opening.uri.data);
        /* Stale native activation closes its dialog without invoking Shell. */
        check_equal(gty_app_links_open(&f.app), GTY_OK); check_null(f.app.links_dialog); check_null(f.app.links.snapshot);
        check_equal(f.process.control.failure, GTY_OK);
    }
    it("keeps a retained opening charged after native window and Session shutdown until callback cleanup") {
        gty_owned_bytes_destroy(&f.app.command); tstr option_text_6=tstr_format("\"{}\" --link-picker",CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_6,INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host,&factories,&f.process.components),GTY_OK);
        check_true(KillTimer(f.app.window,1u)!=0);
        check_equal(session_wait_title(f.app.termio,"links-ready"),GTY_OK);
        check_equal(gty_app_links(&f.app),GTY_OK);
        check_equal(gty_session_links_prepare_open(gty_app_retained_allocator(&f.process),&f.app.links,
            gty_app_active_session(&f.app),0u,&link_opening),GTY_OK);
        size_t bytes=link_opening.uri.len+1u;
        gty_app_components_destroy(f.process.components); f.process.components=NULL;
        gty_app_process_close(&f.process); gty_app_release_storage(&f.app);
        check_false(f.process.cpu_active); check_true(f.process.memory_open);
        check_equal(gty_app_cpu_bytes(&f.process),(uint64_t)bytes); check_equal(f.process.retained_bytes,(uint64_t)bytes);
        check_equal(link_opening.uri.data,"https://first.invalid/target");
        check_equal(gty_app_memory_close(&f.process),GTY_INVALID_STATE);
        gty_link_uri_destroy(&link_opening);
        check_equal(gty_app_cpu_bytes(&f.process),UINT64_C(0)); check_equal(f.process.retained_bytes,UINT64_C(0));
    }
    it("routes real word selection, drag, projection and clipboard-text export through the Session facet") {
        f.app.config.font.file = (vstr){0}; f.app.config.font.family = vstr_from_cstr("SimSun");
        gty_owned_bytes_destroy(&f.app.command); tstr option_text_7=tstr_format("\"{}\" --selection-text", CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_7,INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(session_wait_title(f.app.termio, "selection-ready"), GTY_OK);
        gty_session *session = gty_app_active_session(&f.app); check_not_null(session);
        check_equal(gty_session_selection_begin_unit(session, 0u, 2u, GTY_SELECT_WORD), GTY_OK);
        gty_selection selected; check_equal(gty_session_selection_get(session, &selected), GTY_OK);
        check_true(selected.active); check_equal(selected.first_col, UINT32_C(0)); check_equal(selected.last_col, UINT32_C(4));
        char text[256]; size_t length;
        check_equal(gty_session_copy_for_clipboard(session, text, sizeof(text), &length), GTY_OK); check_equal(text, "alpha");
        const gty_session_drag_request drag = {.row = 0u, .col = 8u, .finish = true}; bool dragging = true;
        check_equal(gty_session_selection_drag(session, &drag, &dragging), GTY_OK); check_false(dragging);
        check_equal(gty_session_copy_for_clipboard(session, text, sizeof(text), &length), GTY_OK);
        check_equal(text, "alpha beta_gamma");
        check_equal(gty_session_selection_end(session), GTY_OK);
        bool cleared = false; check_equal(gty_session_selection_clear(session, &cleared), GTY_OK); check_true(cleared);
        check_equal(gty_session_selection_get(session, &selected), GTY_OK); check_false(selected.active);
        check_equal(gty_session_copy_for_clipboard(session, NULL, 0u, &length), GTY_CAPACITY_EXCEEDED);
        check_greater(length, (size_t)0u); check_equal(f.process.control.failure, GTY_OK);
    }
    it("keeps native Find literal/regex/wrap state in Control and resets it at an active Session change") {
        f.app.config.font.file = (vstr){0}; f.app.config.font.family = vstr_from_cstr("SimSun");
        gty_owned_bytes_destroy(&f.app.command); tstr option_text_8=tstr_format("\"{}\" --selection-text", CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_8,INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(session_wait_title(f.app.termio, "selection-ready"), GTY_OK);
        check_equal(gty_app_search(&f.app), GTY_OK); check_not_null(f.app.find_dialog);
        wcscpy_s(f.app.find_text, sizeof(f.app.find_text)/sizeof(*f.app.find_text), L"alpha");
        f.app.find.Flags |= FR_DOWN; f.app.find.Flags &= ~(DWORD)FR_WHOLEWORD;
        check_equal(gty_app_find_next(&f.app), GTY_OK); check_equal(f.app.search.query.bytes.data, "alpha"); check_false(f.app.search.regex);
        check_equal(gty_app_find_next(&f.app), GTY_OK);
        wchar_t title[64]; check_greater(GetWindowTextW(f.app.find_dialog, title, 64), 0);
        check_true(wcscmp(title, L"Find - wrapped") == 0);
        wcscpy_s(f.app.find_text, sizeof(f.app.find_text)/sizeof(*f.app.find_text), L"beta_[a-z]+");
        f.app.find.Flags |= FR_WHOLEWORD;
        check_equal(gty_app_find_next(&f.app), GTY_OK); check_true(f.app.search.regex);
        gty_selection selected; check_equal(gty_session_selection_get(gty_app_active_session(&f.app), &selected), GTY_OK);
        check_true(selected.active); check_equal(selected.first_col, UINT32_C(6)); check_equal(selected.last_col, UINT32_C(15));
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_null(f.app.search.query.bytes.data); check_null(f.app.find_dialog); check_equal(f.process.control.failure, GTY_OK);
    }
    }
}
