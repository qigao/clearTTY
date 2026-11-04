/* Real GUI/Component/ConPTY lifecycle; injected factories only observe owners
 * and deterministic construction failures, forwarding actual launch archives. */
#include "../src/apprt/win32/app.c"
#include "app_option_fixture.h"
#include "workspace_capture_fixture.h"
#include <tinytest.h>
#include "workspace_data_fixture.h"
#include <tlhelp32.h>
#include "allocation_fixture.h"

enum { OBSERVED_CHILDREN = 32, OBSERVED_WINDOWS = 16 };
typedef struct workspace_windows { DWORD pid; HWND handles[OBSERVED_WINDOWS]; unsigned count; } workspace_windows;
typedef struct workspace_save_driver {
    HWND owner;
    UINT_PTR timer;
    DWORD started;
    HWND dialog;
    bool accept, saw_dialog, posted, timed_out, failed;
} workspace_save_driver;
static workspace_save_driver *workspace_dialog_driver;
static BOOL CALLBACK workspace_find_save_dialog(HWND window, LPARAM context) {
    workspace_save_driver *driver = (workspace_save_driver *)context;
    if (GetWindow(window, GW_OWNER) != driver->owner) return TRUE;
    wchar_t name[32], title[64];
    if (GetClassNameW(window, name, 32) <= 0 || wcscmp(name, L"#32770") != 0) return TRUE;
    if (GetWindowTextW(window, title, 64) <= 0 || wcscmp(title, L"Save ClearTTY session") != 0) return TRUE;
    driver->dialog = window; driver->saw_dialog = true; return TRUE;
}
/* Test-owned GUI timer drives only its owner's common dialog. No global input,
 * foreground activation, clipboard, or other process/window is involved. */
static VOID CALLBACK workspace_drive_save_dialog(HWND window, UINT message, UINT_PTR timer, DWORD now) {
    (void)window; (void)message;
    workspace_save_driver *driver = workspace_dialog_driver;
    if (driver == NULL || driver->timer != timer) return;
    if (!EnumThreadWindows(GetCurrentThreadId(), workspace_find_save_dialog, (LPARAM)driver)) driver->failed = true;
    HWND button = driver->dialog != NULL ? GetDlgItem(driver->dialog, driver->accept ? IDOK : IDCANCEL) : NULL;
    if (driver->dialog != NULL && IsWindowVisible(driver->dialog) && button != NULL && IsWindowEnabled(button) && !driver->posted) {
        driver->posted = true;
        if (!PostMessageW(button, BM_CLICK, 0u, 0u)) driver->failed = true;
    }
    if ((DWORD)(now-driver->started) > 8000u) {
        driver->timed_out = true;
        if (driver->dialog != NULL && IsWindow(driver->dialog)) (void)PostMessageW(driver->dialog, WM_COMMAND, IDCANCEL, 0u);
        else (void)PostMessageW(driver->owner, WM_CLOSE, 0u, 0u);
    }
}
static BOOL CALLBACK workspace_enum(HWND window, LPARAM context) {
    workspace_windows *found = (workspace_windows *)context; DWORD pid = 0u;
    (void)GetWindowThreadProcessId(window, &pid);
    if (pid != found->pid || !IsWindowVisible(window)) return TRUE;
    wchar_t name[64];
    if (GetClassNameW(window, name, 64) > 0 && wcscmp(name, L"ClearTTY_Surface") == 0 && found->count < OBSERVED_WINDOWS)
        found->handles[found->count++] = window;
    return TRUE;
}
static bool workspace_write_snapshot(const wchar_t *path, gty_owned_bytes bytes, bool *created) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0u, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    *created = true; DWORD written = 0u; size_t length = bytes.bytes.len;
    bool ok = length <= MAXDWORD && WriteFile(file, bytes.bytes.data, (DWORD)length, &written, NULL) && written == length;
    if (!CloseHandle(file)) ok = false;
    return ok;
}
typedef struct workspace_fixture {
    gty_app app;
    gty_app_process process;
    HANDLE children[OBSERVED_CHILDREN];
    unsigned child_count, ptys, renderers, reject_pty, reject_renderer, fonts;
    bool close_on_font, cancelled_font_live;
    size_t cancelled_reservations;
    uint32_t cursor_color, cursor_text_color;
} workspace_fixture;

static gty_status observe_child(workspace_fixture *f) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0u);
    if (snapshot == INVALID_HANDLE_VALUE) return GTY_DEPENDENCY_ERROR;
    PROCESSENTRY32W entry = {0}; entry.dwSize = sizeof(entry);
    gty_status status = GTY_INVALID_STATE;
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        if (entry.th32ParentProcessID != GetCurrentProcessId() || _wcsicmp(entry.szExeFile, L"cleartty_pty_child.exe") != 0) continue;
        bool seen = false;
        for (unsigned i = 0u; i < f->child_count; ++i) if (GetProcessId(f->children[i]) == entry.th32ProcessID) seen = true;
        if (seen) continue;
        if (f->child_count == OBSERVED_CHILDREN) { status = GTY_CAPACITY_EXCEEDED; break; }
        HANDLE child = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (child == NULL) { status = GTY_DEPENDENCY_ERROR; break; }
        f->children[f->child_count++] = child; status = GTY_OK; break;
    }
    if (!CloseHandle(snapshot) && status == GTY_OK) status = GTY_DEPENDENCY_ERROR;
    return status;
}
static gty_status workspace_font(void *context, const gty_app_font_request *request, gty_font **out) {
    workspace_fixture *f = context; ++f->fonts;
    gty_status status = gty_font_create_chain(request->allocator, request->sources, request->source_count, &request->options, request->icon_height_scale, &request->axes, request->weight, out);
    if (status == GTY_OK && f->close_on_font) {
        f->close_on_font = false;
        f->cancelled_reservations = gty_window_registry_used(f->process.windows);
        gty_app_process_close(&f->process);
        gty_font_metrics metrics;
        f->cancelled_font_live = *out != NULL && gty_font_get_metrics(*out, &metrics) == GTY_OK;
    }
    return status;
}
static gty_status workspace_renderer(void *context, const gty_gl_renderer_config *config, gty_gl_renderer **out) {
    workspace_fixture *f = context;
    if (++f->renderers == f->reject_renderer) { *out = NULL; return GTY_OUT_OF_MEMORY; }
    f->cursor_color = config->cursor_color; f->cursor_text_color = config->cursor_text_color;
    return gty_gl_renderer_create(config, out);
}
static gty_status workspace_pty(void *context, stl_allocator allocator, const gty_session_options *request, gty_termio **out) {
    workspace_fixture *f = context;
    if (++f->ptys == f->reject_pty) { *out = NULL; return GTY_OUT_OF_MEMORY; }
    gty_status status = gty_termio_launch(allocator, request, out);
    if (status == GTY_OK) {
        status = observe_child(f);
        if (status != GTY_OK) { gty_termio_destroy(*out); *out = NULL; }
    }
    return status;
}
CMETA_IMPLEMENTS(gty_app_font_factory, workspace_fonts, 0u, .create = workspace_font);
CMETA_IMPLEMENTS(gty_app_render_factory, workspace_renderers, 0u, .create = workspace_renderer);
CMETA_IMPLEMENTS(gty_session_backend, workspace_ptys, 0u, .runtime_threads = gty_app_session_runtime_threads, .create = workspace_pty,
    .directory = gty_app_session_directory,
    .progress = gty_app_session_progress,
    .notification = gty_app_session_notification,
    .close = gty_app_session_close, .poll_exit = gty_app_session_poll_exit,
    .input_modes = gty_app_session_input_modes, .scroll_view = gty_app_session_scroll_view,
    .enqueue_input = gty_app_session_enqueue_input, .enqueue_paste = gty_app_session_enqueue_paste,
    .copy_title = gty_app_session_copy_title, .history_info = gty_app_session_history_info,
    .service_clipboard = gty_app_session_service_clipboard,
    .dimensions = gty_app_session_dimensions, .copy_transcript = gty_app_session_copy_transcript,
    .selection = gty_app_session_selection, .links = gty_app_session_links, .ime = gty_app_session_ime);

static gty_status workspace_wait_title(gty_termio *io, const char *expected) {
    ULONGLONG deadline = GetTickCount64()+3000u;
    do {
        char text[GTY_VT_MAX_TITLE_BYTES+1u]; size_t length; uint64_t generation;
        gty_status status = gty_termio_copy_title(io, text, sizeof(text), &length, &generation);
        if (status != GTY_OK) return status;
        if (strcmp(text, expected) == 0) return GTY_OK;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return GTY_TIMEOUT;
}
static void workspace_stop(workspace_fixture *f) {
    gty_app_components_destroy(f->process.components); f->process.components = NULL;
    gty_app_process_close(&f->process); gty_app_release_storage(&f->app);
    gty_owned_bytes_destroy(&f->process.checkpoint_path);
    check_equal(gty_app_memory_close(&f->process),GTY_OK);
    check_equal(f->process.threads.used, UINT64_C(0));
    /* All fixture windows/receivers are destroyed and native workers joined.
     * Retire the whole private queue: an unmatched posted message can defer
     * low-priority WM_QUIT and leak it into the next native modal dialog. */
    MSG message; while (PeekMessageW(&message, NULL, 0u, 0u, PM_REMOVE)) {}
}
static gty_status workspace_restart(workspace_fixture *f, const gty_workspace *saved, const gty_app_services *services) {
    workspace_stop(f);
    f->app = (gty_app){0}; f->process = (gty_app_process){0};
    gty_status memory_status=gty_app_memory_open(&f->process,gty_heap_allocator());
    if (memory_status!=GTY_OK) return memory_status;
    f->app.instance = GetModuleHandleW(NULL); f->app.process = &f->process;
    f->process.initial = &f->app; f->process.restore = saved;
    gty_app_component_host host = {&f->process, gty_app_process_open, gty_app_process_close, gty_app_run};
    return gty_app_components_start(gty_app_retained_allocator(&f->process),&host,services,&f->process.components);
}
/* Preactivation owners may be partial after selected read/parse/key failure.
 * Clear them before closing/reopening the selected startup memory generation. */
static void workspace_startup_clear(gty_app *app,gty_app_process *process,gty_workspace **owner) {
    gty_app_release_storage(app); gty_workspace_destroy(*owner); *owner=NULL; process->restore=NULL;
    gty_owned_bytes_destroy(&process->restore_path); process->restore_path=(gty_owned_bytes){0};
    *app=(gty_app){.process=process};
}
/* Rebuild the private archived source through its public replay API. The quota
 * under test must agree with its source, including after native clone/restore. */
static gty_status workspace_append_config(gty_workspace_window *window, vstr appended) {
    gty_config_file files[GTY_CONFIG_MAX_FILES] = {0};
    size_t count = gty_config_source_file_count(window->source);
    if (count == 0u || count > GTY_CONFIG_MAX_FILES) return GTY_INVALID_DATA;
    for (size_t i = 0u; i < count; ++i) {
        const gty_config_file *file;
        gty_status status = gty_config_source_file_at(window->source, i, &file);
        if (status != GTY_OK) return status;
        files[i] = *file;
    }
    tstr text = tstr_format("{}\n{}", files[0].text, appended);
    if (text == NULL) return GTY_OUT_OF_MEMORY;
    files[0].text = tstr_to_v(text);
    gty_config config; gty_config_source *source = NULL;
    gty_status status = gty_config_source_replay(gty_heap_allocator(),files, count, window->config.generation, &config, &source);
    tstr_free(text);
    if (status != GTY_OK) return status;
    gty_config_source_destroy(window->source); window->source = source; window->config = config;
    return GTY_OK;
}

static gty_status workspace_count_limit(gty_workspace_window *window, const char *key, uint64_t limit) {
    tstr text = tstr_format("[limits]\n{}={}\n",key,limit);
    if (text == NULL) return GTY_OUT_OF_MEMORY;
    gty_status status = workspace_append_config(window,tstr_to_v(text));
    tstr_free(text); return status;
}

suite("native workspace capture and startup restoration") {
    static workspace_fixture f;
    static gty_app_services services;
    static gty_workspace *saved, *decoded;
    static gty_config_source *system_theme_source;
    static gty_config_diagnostic system_theme_error;
    static gty_render_state observed_state;
    static gty_owned_bytes bytes;
    static gty_owned_bytes transcript;
    static gty_owned_bytes edited_path;
    static gty_win32_file file_input;
    static gty_app_launch launch;
    static tstr launch_command_text;
    static gty_app options_app;
    static gty_app_process options_process;
    static allocation_probe startup_memory;
    static tstr snapshot_path, cli_command, pane_start_directory;
    static wchar_t snapshot_file[1024], cli_wide[4096];
    static bool snapshot_created, cli_assigned;
    static HANDLE cli_job;
    static PROCESS_INFORMATION cli;
    static DPI_AWARENESS_CONTEXT previous_dpi;
    static gty_win32_source original_file, overwritten_file;
    static workspace_save_driver dialog_driver;
    before_each() {
        f = (workspace_fixture){0};
        startup_memory=(allocation_probe){.limit=SIZE_MAX};
        options_app = (gty_app){0}; options_process = (gty_app_process){0}; options_app.process = &options_process;
        check_equal(gty_app_memory_open(&options_process,gty_heap_allocator()),GTY_OK);
        previous_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); check_not_null(previous_dpi);
        f.app.process = &f.process; f.process.initial = &f.app;
        check_equal(gty_app_memory_open(&f.process,gty_heap_allocator()),GTY_OK);
        f.app.instance = GetModuleHandleW(NULL); f.app.show = SW_HIDE;
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_dup(CLEARTTY_WORKSPACE_CONFIG_PATH),GTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),GTY_OK); check_not_null(f.app.config_path.bytes.data);
        tstr option_text_9=tstr_format("\"{}\" --tab-session", CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_9,INT_MAX,&f.app.command),GTY_OK); check_not_null(f.app.command.bytes.data);
        stl_allocator config_file_allocator_1 = gty_heap_allocator();
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),f.app.config_path.bytes, 4, gty_app_config_reader, &config_file_allocator_1,
            &f.app.config, &f.app.config_source, &f.app.config_error), GTY_OK);
        f.app.cols = 80u; f.app.rows = 12u;
        check_equal(gty_app_setup_input(&f.app, NULL), GTY_OK);
        services = (gty_app_services){gty_app_font_factory_bind(&f, &workspace_fonts_vtable),
            gty_app_render_factory_bind(&f, &workspace_renderers_vtable), gty_session_backend_bind(&f, &workspace_ptys_vtable)};
        gty_app_component_host host = {&f.process, gty_app_process_open, gty_app_process_close, gty_app_run};
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &services, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(workspace_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        snapshot_path = tstr_format(CLEARTTY_TEST_DUMP_DIR "/workspace-\xe4\xb8\xad\xf0\x9f\x98\x80-{}-{}.ctty", GetCurrentProcessId(), GetTickCount64());
        check_not_null(snapshot_path);
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, snapshot_path, -1, snapshot_file, 1024) > 0);
    }
    after_each() {
        gty_render_state_destroy(&observed_state);
        if (dialog_driver.timer != 0u) { check_true(KillTimer(NULL, dialog_driver.timer) != 0); dialog_driver.timer = 0u; }
        workspace_dialog_driver = NULL; dialog_driver = (workspace_save_driver){0};
        if (cli.hProcess != NULL && !cli_assigned) (void)TerminateProcess(cli.hProcess, 1u);
        if (cli_job != NULL) { check_true(CloseHandle(cli_job) != 0); cli_job = NULL; }
        if (cli.hProcess != NULL) {
            check_equal(WaitForSingleObject(cli.hProcess, 3000u), (DWORD)WAIT_OBJECT_0);
            check_true(CloseHandle(cli.hProcess) != 0); cli.hProcess = NULL;
        }
        if (cli.hThread != NULL) { check_true(CloseHandle(cli.hThread) != 0); cli.hThread = NULL; }
        cli = (PROCESS_INFORMATION){0}; cli_assigned = false;
        gty_app_release_storage(&options_app); gty_owned_bytes_destroy(&options_process.restore_path); options_process.restore_path=(gty_owned_bytes){0};
        gty_owned_bytes_destroy(&f.process.restore_path); f.process.restore_path=(gty_owned_bytes){0};
        workspace_stop(&f);
        for (unsigned i = 0u; i < f.child_count; ++i) {
            check_equal(WaitForSingleObject(f.children[i], 3000u), (DWORD)WAIT_OBJECT_0);
            check_true(CloseHandle(f.children[i]) != 0); f.children[i] = NULL;
        }
        gty_workspace_destroy(saved); saved = NULL; gty_workspace_destroy(decoded); decoded = NULL;
        options_process.restore=NULL; check_equal(gty_app_memory_close(&options_process),GTY_OK);
        check_equal(startup_memory.used,(size_t)0u); check_equal(startup_memory.live,(size_t)0u);
        gty_config_source_destroy(system_theme_source); system_theme_source = NULL;
        gty_config_diagnostic_destroy(&system_theme_error);
        gty_win32_source_destroy(&original_file);
        gty_win32_source_destroy(&overwritten_file);
        gty_owned_bytes_destroy(&bytes); gty_owned_bytes_destroy(&transcript); gty_owned_bytes_destroy(&edited_path);
        gty_win32_file_destroy(&file_input);
        tstr_free(pane_start_directory); pane_start_directory = NULL;
        gty_app_launch_destroy(&launch); tstr_free(launch_command_text); launch_command_text=NULL;
        if (snapshot_created) { check_true(DeleteFileW(snapshot_file) != 0); snapshot_created = false; }
        tstr_free(snapshot_path); snapshot_path = NULL; tstr_free(cli_command); cli_command = NULL;
        if (previous_dpi != NULL) (void)SetThreadDpiAwarenessContext(previous_dpi); previous_dpi = NULL;
    }
    for (unsigned archive=0u;archive<2u;++archive) {
    group("selected startup ownership archive=%u",archive) {
        before_each() {
            check_equal(gty_app_memory_close(&options_process),GTY_OK);
            check_equal(gty_app_memory_open(&options_process,allocation_probe_allocator(&startup_memory)),GTY_OK);
            if (archive!=0u) {
                check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app,&saved),GTY_OK);
                check_equal(gty_workspace_encode(gty_heap_allocator(),saved,&bytes),GTY_OK);
                check_true(workspace_write_snapshot(snapshot_file,bytes,&snapshot_created));
            }
        }
        it("retains complete startup owners in the selected domain until their explicit release") {
            if (archive!=0u) check_equal(app_fixture_option_take(gty_app_retained_allocator(&options_process),tstr_dup(snapshot_path),GTY_CONFIG_MAX_PATH_BYTES,&options_process.restore_path),GTY_OK);
            else check_equal(app_fixture_option_take(gty_app_retained_allocator(options_app.process),tstr_dup(CLEARTTY_CONFIGURED_STARTUP_PATH),GTY_CONFIG_MAX_PATH_BYTES,&options_app.config_path),GTY_OK);
            check_not_null(archive!=0u?options_process.restore_path.bytes.data:options_app.config_path.bytes.data);
            stl_allocator allocator=gty_app_retained_allocator(&options_process);
            check_equal(gty_app_configure_selected(&options_app,allocator,&decoded),GTY_OK);
            allocator=(stl_allocator){0}; check_null(allocator.allocate);
            check_false(options_process.cpu_active); check_greater(startup_memory.used,(size_t)0u);
            check_equal(gty_app_cpu_bytes(&options_process),(uint64_t)startup_memory.used);
            check_equal(options_process.retained_bytes,(uint64_t)startup_memory.used);
            check_equal(gty_app_memory_close(&options_process),GTY_INVALID_STATE);
            const gty_config_source *source=archive!=0u?decoded->windows[0].source:options_app.config_source;
            size_t file_bytes=0u;
            for (size_t i=0u;i<gty_config_source_file_count(source);++i) {
                const gty_config_file *file; check_equal(gty_config_source_file_at(source,i,&file),GTY_OK);
                check_true(file->allocator.context==&options_process); check_true(file->allocator.allocate==gty_app_retained_allocate);
                file_bytes+=file->path.len+file->text.len+2u;
            }
            check_greater(startup_memory.used,file_bytes);
            if (archive!=0u) {
                gty_app_bootstrap_context context={.app=&options_app,.process=&options_process,.restore_owner=decoded};
                decoded=NULL; gty_app_bootstrap_release_startup(&context);
                check_null(context.restore_owner); check_null(options_process.restore);
            }
            workspace_startup_clear(&options_app,&options_process,&decoded);
            check_equal(startup_memory.used,(size_t)0u); check_equal(gty_app_cpu_bytes(&options_process),UINT64_C(0));
        }
        for (unsigned capacity=0u;capacity<2u;++capacity) {
        it("cleans every selected startup construction refusal without another store capacity=%u",capacity) {
            if (archive!=0u) check_equal(app_fixture_option_take(gty_app_retained_allocator(&options_process),tstr_dup(snapshot_path),GTY_CONFIG_MAX_PATH_BYTES,&options_process.restore_path),GTY_OK);
            else check_equal(app_fixture_option_take(gty_app_retained_allocator(options_app.process),tstr_dup(CLEARTTY_CONFIGURED_STARTUP_PATH),GTY_CONFIG_MAX_PATH_BYTES,&options_app.config_path),GTY_OK);
            check_not_null(archive!=0u?options_process.restore_path.bytes.data:options_app.config_path.bytes.data);
            check_equal(gty_app_configure_selected(&options_app,gty_app_retained_allocator(&options_process),&decoded),GTY_OK);
            size_t points=startup_memory.calls-1u; check_greater(points,(size_t)10u);
            workspace_startup_clear(&options_app,&options_process,&decoded);
            for (size_t point=1u;point<=points;++point) {
                check_equal(gty_app_memory_close(&options_process),GTY_OK);
                startup_memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
                check_equal(gty_app_memory_open(&options_process,allocation_probe_allocator(&startup_memory)),GTY_OK);
                if (archive!=0u) check_equal(app_fixture_option_take(gty_app_retained_allocator(&options_process),tstr_dup(snapshot_path),GTY_CONFIG_MAX_PATH_BYTES,&options_process.restore_path),GTY_OK);
                else check_equal(app_fixture_option_take(gty_app_retained_allocator(options_app.process),tstr_dup(CLEARTTY_CONFIGURED_STARTUP_PATH),GTY_CONFIG_MAX_PATH_BYTES,&options_app.config_path),GTY_OK);
                check_not_null(archive!=0u?options_process.restore_path.bytes.data:options_app.config_path.bytes.data);
                startup_memory.fail_at=point+startup_memory.calls;
                check_equal(gty_app_configure_selected(&options_app,gty_app_retained_allocator(&options_process),&decoded),
                    capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
                check_true(startup_memory.calls>=point+1u && startup_memory.calls<=point+3u); /* Parser errors can own two report copies. */
                check_null(decoded); check_null(options_process.restore); check_false(options_process.cpu_active);
                workspace_startup_clear(&options_app,&options_process,&decoded);
                check_equal(startup_memory.used,(size_t)0u); check_equal(startup_memory.live,(size_t)0u);
                check_equal(options_process.retained_bytes,UINT64_C(0)); check_equal(gty_app_cpu_bytes(&options_process),UINT64_C(0));
            }
        }
        }
        it("admits the exact startup construction peak and rejects one byte less") {
            if (archive!=0u) check_equal(app_fixture_option_take(gty_app_retained_allocator(&options_process),tstr_dup(snapshot_path),GTY_CONFIG_MAX_PATH_BYTES,&options_process.restore_path),GTY_OK);
            else check_equal(app_fixture_option_take(gty_app_retained_allocator(options_app.process),tstr_dup(CLEARTTY_CONFIGURED_STARTUP_PATH),GTY_CONFIG_MAX_PATH_BYTES,&options_app.config_path),GTY_OK);
            check_not_null(archive!=0u?options_process.restore_path.bytes.data:options_app.config_path.bytes.data);
            check_equal(gty_app_configure_selected(&options_app,gty_app_retained_allocator(&options_process),&decoded),GTY_OK);
            size_t peak=startup_memory.peak; workspace_startup_clear(&options_app,&options_process,&decoded);
            for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
                check_equal(gty_app_memory_close(&options_process),GTY_OK); startup_memory=(allocation_probe){.limit=peak-short_limit};
                check_equal(gty_app_memory_open(&options_process,allocation_probe_allocator(&startup_memory)),GTY_OK);
                if (archive!=0u) check_equal(app_fixture_option_take(gty_app_retained_allocator(&options_process),tstr_dup(snapshot_path),GTY_CONFIG_MAX_PATH_BYTES,&options_process.restore_path),GTY_OK);
                else check_equal(app_fixture_option_take(gty_app_retained_allocator(options_app.process),tstr_dup(CLEARTTY_CONFIGURED_STARTUP_PATH),GTY_CONFIG_MAX_PATH_BYTES,&options_app.config_path),GTY_OK);
                check_not_null(archive!=0u?options_process.restore_path.bytes.data:options_app.config_path.bytes.data);
                check_equal(gty_app_configure_selected(&options_app,gty_app_retained_allocator(&options_process),&decoded),
                    short_limit!=0u?GTY_CAPACITY_EXCEEDED:GTY_OK);
                if (short_limit==0u) check_equal(startup_memory.peak,peak);
                workspace_startup_clear(&options_app,&options_process,&decoded);
                check_equal(startup_memory.used,(size_t)0u); check_equal(gty_app_cpu_bytes(&options_process),UINT64_C(0));
            }
        }
    }
    }
    it("requires an explicit startup allocator before touching configuration or restore outputs") {
        stl_allocator absent={0};
        check_equal(gty_app_configure_selected(&options_app,absent,&decoded),GTY_INVALID_ARGUMENT);
        check_null(decoded); check_null(options_app.config_path.bytes.data); check_null(options_app.config_source);
        check_equal(gty_app_cpu_bytes(&options_process),UINT64_C(0));
    }
    it("charges synchronous workspace metadata and reflow to the live process and releases it before shutdown") {
        uint64_t retained = gty_app_cpu_bytes(&f.process);
        stl_allocator selected = {&f.process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
        gty_app_capture capture = {.requester = &f.app};
        gty_status status = gty_workspace_capture(selected,
            gty_workspace_source_bind(&capture, &gty_app_workspace_source_vtable), GTY_WORKSPACE_MAX_BYTES, &saved);
        vec_alloc_destroy(capture.storage); check_equal(capture.memory.bytes, (size_t)0u);
        check_equal(status, GTY_OK);
        uint64_t snapshot = gty_app_cpu_bytes(&f.process); check_greater(snapshot, retained);
        check_equal(gty_workspace_validate(saved), GTY_OK);
        check_equal(gty_app_cpu_bytes(&f.process), snapshot);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        check_equal(gty_app_cpu_bytes(&f.process), snapshot);
        gty_workspace_destroy(saved); saved = NULL;
        check_equal(gty_app_cpu_bytes(&f.process), retained);
        workspace_stop(&f); check_equal(gty_app_cpu_bytes(&f.process),app_fixture_option_bytes(&f.app));
    }
    for (unsigned mismatch = 0u; mismatch < 2u; ++mismatch) {
    it("restores process-wide quick bindings and the active target mismatch=%u",mismatch) {
        check_equal(gty_app_new_tab(&f.app),GTY_OK); check_equal(gty_app_detach(&f.app,false),GTY_OK);
        gty_app *child = gty_app_surface_at(&f.process,1u); check_not_null(child);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),child,&saved),GTY_OK); check_equal(saved->window_count,(uint32_t)2u);
        const char *settings = "[quick_terminal]\ntoggle_key=Ctrl+Alt+Shift+F11\nshow_key=Ctrl+Alt+Shift+F10\nhide_key=Ctrl+Alt+Shift+F9\n";
        check_equal(workspace_append_config(&saved->windows[0],vstr_from_cstr(settings)),GTY_OK);
        if (mismatch == 0u) check_equal(workspace_append_config(&saved->windows[1],vstr_from_cstr(settings)),GTY_OK);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved,&bytes),GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(),bytes.bytes,&decoded),GTY_OK);
        unsigned previous_ptys = f.ptys,previous_renderers = f.renderers;
        if (mismatch != 0u) {
            check_equal(workspace_restart(&f,decoded,&services),GTY_INVALID_DATA);
            check_equal(f.ptys,previous_ptys); check_equal(f.renderers,previous_renderers); check_null(f.process.hotkeys.window);
        } else {
            check_equal(workspace_restart(&f,decoded,&services),GTY_OK);
            check_not_null(f.process.hotkeys.window); check_equal(f.process.hotkeys.mask,7u);
            gty_app *active = gty_app_surface_at(&f.process,decoded->active_window); check_not_null(active);
            check_true(gty_app_quick_same(f.process.quick_target,active->registry_token));
            check_equal(gty_app_quick_request(&f.process,GTY_QUICK_HIDE),GTY_OK); check_false(IsWindowVisible(active->window) != 0);
            check_equal(gty_app_quick_request(&f.process,GTY_QUICK_SHOW),GTY_OK); check_true(IsWindowVisible(active->window) != 0);
            check_equal(f.ptys,previous_ptys+2u); check_equal(f.renderers,previous_renderers+2u);
            workspace_stop(&f); check_null(f.process.hotkeys.window); check_equal(f.process.hotkeys.mask,0u);
        }
    }
    }
    it("restores archived window appearance through the native render owner") {
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app,&saved),GTY_OK);
        check_equal(workspace_append_config(&saved->windows[0],vstr_from_cstr(
            "[window]\nopacity=0.65\nblur=false\ndecorations=false\n")),GTY_OK);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved,&bytes),GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(),bytes.bytes,&decoded),GTY_OK);
        check_equal(workspace_restart(&f,decoded,&services),GTY_OK);
        check_equal(workspace_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        check_within(f.app.config.window.opacity,.65f,.00001f);
        check_false(f.app.config.window.decorations); check_false(f.app.config.window.blur);
        check_equal(f.app.native_backdrop,GTY_WIN32_BACKDROP_TRANSPARENT); check_false(f.app.native_decorations);
        check_true(f.app.config_from_snapshot); check_equal(f.app.lifecycle.failure,GTY_OK);
    }
    it("restores the current OS theme from both archived alternatives before native Session launch") {
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app,&saved),GTY_OK);
        check_equal(gty_app_owned_path(gty_heap_allocator(),vstr_from_cstr("system-theme-restore.ini"),vstr_from_cstr(CLEARTTY_WORKSPACE_CONFIG_PATH),&edited_path),GTY_OK);
        stl_allocator reader = gty_heap_allocator(); gty_config config;
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),edited_path.bytes,saved->windows[0].config.generation,gty_app_config_reader,
            &reader,&config,&system_theme_source,&system_theme_error),GTY_OK);
        gty_config_source_destroy(saved->windows[0].source);
        saved->windows[0].source = system_theme_source; system_theme_source = NULL;
        saved->windows[0].config = config;
        gty_owned_bytes_destroy(&saved->windows[0].config_path);
        saved->windows[0].config_path = edited_path; edited_path = (gty_owned_bytes){0};
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved,&bytes),GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(),bytes.bytes,&decoded),GTY_OK);
        check_equal(workspace_restart(&f,decoded,&services),GTY_OK);
        check_equal(workspace_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        bool dark; check_equal(gty_system_theme_query(&dark),GTY_OK);
        check_equal(f.app.system_dark,dark);
        check_equal(f.app.config.colors.background,dark ? UINT32_C(0x002b36ff) : UINT32_C(0xfdf6e3ff));
        check_true(f.app.config_from_snapshot);
        uint32_t rows,cols; size_t copied;
        check_equal(gty_termio_dimensions(f.app.termio,&rows,&cols),GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(),&observed_state,rows,cols),GTY_OK);
        check_equal(gty_termio_sync_render_state(f.app.termio,&observed_state,&copied),GTY_OK);
        check_equal(observed_state.background_color,f.app.config.colors.background);
        int generation = f.app.config.generation;
        (void)SendMessageW(f.app.window,WM_TIMER,1u,0);
        check_equal(f.app.config.generation,generation); check_equal(f.app.lifecycle.failure,GTY_OK);
    }
    it("restores configuration watching without replacing archived values from the current disk") {
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app,&saved),GTY_OK);
        check_equal(workspace_append_config(&saved->windows[0],vstr_from_cstr("[app]\nwatch_config=true\nwatch_debounce_ms=0\n")),GTY_OK);
        int generation = saved->windows[0].config.generation;
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved,&bytes),GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(),bytes.bytes,&decoded),GTY_OK);
        check_equal(workspace_restart(&f,decoded,&services),GTY_OK);
        check_equal(workspace_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        check_true(f.app.config.app.watch_config); check_not_null(f.app.config_watch); check_true(f.app.config_from_snapshot);
        for (unsigned i = 0u; i < 20u; ++i) {
            (void)SendMessageW(f.app.window,WM_TIMER,1u,0); Sleep(10u);
            check_equal(f.app.lifecycle.failure,GTY_OK); check_equal(f.app.config.generation,generation);
            check_true(f.app.config.app.watch_config);
        }
    }
    it("rejects an over-quota complete restore before native resources and restores exactly six threads") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "runtime_threads_max", 5u), GTY_OK);
        unsigned fonts = f.fonts, renderers = f.renderers, ptys = f.ptys;
        check_equal(workspace_restart(&f, saved, &services), GTY_CAPACITY_EXCEEDED);
        check_equal(f.fonts, fonts); check_equal(f.renderers, renderers); check_equal(f.ptys, ptys);
        check_equal(f.process.threads.used, UINT64_C(0)); check_equal(gty_app_cpu_bytes(&f.process),app_fixture_option_bytes(&f.app));
        check_equal(workspace_count_limit(&saved->windows[0], "runtime_threads_max", 6u), GTY_OK);
        check_equal(workspace_restart(&f, saved, &services), GTY_OK);
        check_equal(f.process.threads.used, UINT64_C(6)); check_equal(f.process.startup_threads.remaining, UINT64_C(0));
        check_equal(gty_app_new_tab(&f.app), GTY_CAPACITY_EXCEEDED);
    }
    it("rejects mismatched archived process thread limits before native preparation") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK); check_equal(gty_app_detach(&f.app, false), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK); check_equal(saved->window_count, UINT32_C(2));
        check_equal(workspace_count_limit(&saved->windows[0], "runtime_threads_max", 7u), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[1], "runtime_threads_max", 8u), GTY_OK);
        unsigned fonts = f.fonts, ptys = f.ptys;
        check_equal(workspace_restart(&f, saved, &services), GTY_INVALID_DATA);
        check_equal(f.fonts, fonts); check_equal(f.ptys, ptys); check_equal(f.process.threads.used, UINT64_C(0));
    }
    it("saves and restores ten native tabs and eleven Sessions through the actual checkpoint codec") {
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "tabs_max", 16u), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "sessions_max", 32u), GTY_OK);
        check_equal(workspace_restart(&f, saved, &services), GTY_OK);
        gty_workspace_destroy(saved); saved = NULL;
        for (unsigned i = 1u; i < 10u; ++i) check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[0].id, vstr_from_cstr("Large first tab")), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[9].id, vstr_from_cstr("Large last tab")), GTY_OK);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(workspace_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(f.process.tabs.used, UINT64_C(10)); check_equal(f.process.sessions.used, UINT64_C(11));
        gty_status status = gty_app_workspace_save(&f.app, tstr_to_v(snapshot_path));
        snapshot_created = f.process.checkpoint_result.state == SALTS_FS_REPLACE_PUBLISHED_DURABLE;
        check_equal(status, GTY_OK); check_true(snapshot_created);
        check_equal(gty_win32_read_file(gty_heap_allocator(), snapshot_path, GTY_WORKSPACE_MAX_BYTES, &file_input), GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(), file_input.bytes, &decoded), GTY_OK);
        check_equal(decoded->windows[0].tab_count, UINT32_C(10));
        check_equal(decoded->windows[0].tabs[0].name.bytes.data, "Large first tab");
        check_equal(decoded->windows[0].tabs[9].name.bytes.data, "Large last tab");
        check_true(decoded->windows[0].tabs[9].panes[0].present); check_true(decoded->windows[0].tabs[9].panes[1].present);
        check_contains(decoded->windows[0].tabs[9].panes[1].transcript.bytes.data, "tab-blue");
        check_equal(workspace_restart(&f, decoded, &services), GTY_OK);
        check_equal(f.app.tab_set.model.count, (size_t)10u); check_equal(gty_app_active_tab(&f.app), (size_t)9u);
        check_equal(f.process.tabs.used, UINT64_C(10)); check_equal(f.process.sessions.used, UINT64_C(11));
        check_equal(f.app.tab_set.items[0].name.bytes.data, "Large first tab"); check_equal(f.app.tab_set.items[9].name.bytes.data, "Large last tab");
        check_equal(gty_session_registry_used(f.process.session_registry), (size_t)11u);
        check_equal(gty_tab_registry_used(f.process.tab_registry), (size_t)10u);
        check_equal(f.process.threads.used, UINT64_C(24));
        uint64_t last_identity = 0u;
        for (size_t tab = 0u; tab < f.app.tab_set.model.count; ++tab) {
            gty_tab_token identity = gty_tab_registration_identity(f.app.tab_set.items[tab].identity);
            gty_app *owner; size_t index;
            check_equal(gty_app_lookup_tab(&f.process, identity, &owner, &index), GTY_OK);
            check_true(owner == &f.app); check_equal(index, tab);
            for (size_t pane = 0u; pane < GTY_SPLIT_MAX_PANES; ++pane) {
                gty_session *session = f.app.tab_set.items[tab].owners[pane];
                if (session == NULL) continue;
                gty_session_token token = gty_session_identity(session); gty_session *resolved = NULL;
                check_greater(token.id, last_identity); last_identity = token.id;
                check_equal(gty_session_registry_lookup(f.process.session_registry, token, &resolved), GTY_OK);
                check_true(resolved == session);
            }
        }
        workspace_stop(&f); check_equal(gty_app_cpu_bytes(&f.process),app_fixture_option_bytes(&f.app));
        check_null(f.process.session_registry);
        check_null(f.process.tab_registry);
        check_equal(f.process.tabs.used, UINT64_C(0)); check_equal(f.process.sessions.used, UINT64_C(0));
    }
    it("rejects a complete restore exceeding the tab quota before native preparation") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "tabs_max", 1u), GTY_OK);
        unsigned fonts = f.fonts, ptys = f.ptys, renderers = f.renderers;
        check_equal(workspace_restart(&f, saved, &services), GTY_CAPACITY_EXCEEDED);
        check_equal(f.fonts, fonts); check_equal(f.ptys, ptys); check_equal(f.renderers, renderers);
        check_equal(f.process.tabs.used, UINT64_C(0)); check_equal(f.process.sessions.used, UINT64_C(0));
        check_equal(gty_app_cpu_bytes(&f.process),app_fixture_option_bytes(&f.app));
    }
    it("restores at the exact tab quota then reuses a closed tab's unit") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "tabs_max", 2u), GTY_OK);
        check_equal(workspace_restart(&f, saved, &services), GTY_OK);
        check_equal(f.process.tabs.used, UINT64_C(2)); check_equal(f.process.restore_tabs.remaining, UINT64_C(0));
        unsigned ptys = f.ptys;
        check_equal(gty_app_new_tab(&f.app), GTY_CAPACITY_EXCEEDED); check_equal(f.ptys, ptys);
        check_equal(gty_app_close_index(&f.app, 0u), GTY_OK); check_equal(f.process.tabs.used, UINT64_C(1));
        check_equal(gty_app_new_tab(&f.app), GTY_OK); check_equal(f.process.tabs.used, UINT64_C(2));
        workspace_stop(&f); check_equal(f.process.tabs.used, UINT64_C(0));
    }
    it("rejects different archived process tab quotas before preparing native owners") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK); check_equal(gty_app_detach(&f.app, false), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "tabs_max", 2u), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[1], "tabs_max", 3u), GTY_OK);
        unsigned fonts = f.fonts, ptys = f.ptys;
        check_equal(workspace_restart(&f, saved, &services), GTY_INVALID_DATA);
        check_equal(f.fonts, fonts); check_equal(f.ptys, ptys); check_null(f.process.windows);
        check_equal(f.process.tabs.used, UINT64_C(0)); check_equal(f.process.sessions.used, UINT64_C(0));
    }
    it("restores an archived Nerd and Chinese chain then retains it through native detach") {
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app,&saved),GTY_OK);
        check_equal(workspace_append_config(&saved->windows[0],vstr_from_cstr("[font]\nfallback_families=SimSun\n")),GTY_OK);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved,&bytes),GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(),bytes.bytes,&decoded),GTY_OK);
        check_equal(workspace_restart(&f,decoded,&services),GTY_OK);
        check_true(vstr_eq(f.app.config.font.fallback_families,vstr_from_cstr("SimSun")) != 0);
        bool present; check_equal(gty_font_has_codepoint(f.app.font,0x4e2du,&present),GTY_OK); check_true(present);
        check_equal(gty_font_has_codepoint(f.app.font,0xf002u,&present),GTY_OK); check_true(present);
        check_equal(gty_app_new_tab(&f.app),GTY_OK);
        gty_font_atlas original; check_equal(gty_font_get_atlas(f.app.font,&original),GTY_OK);
        check_equal(gty_app_detach(&f.app,false),GTY_OK);
        gty_app *destination = gty_app_surface_at(&f.process,1u); check_not_null(destination);
        gty_font_atlas retained; check_equal(gty_font_get_atlas(destination->font,&retained),GTY_OK);
        check_true(original.pixels == retained.pixels);
        check_equal(gty_font_has_codepoint(destination->font,0x4e2du,&present),GTY_OK); check_true(present);
        check_equal(gty_font_has_codepoint(destination->font,0xf002u,&present),GTY_OK); check_true(present);
    }
    it("rejects a saved tab exceeding its pane quota before native preparation") {
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "panes_per_tab_max", 1u), GTY_OK);
        unsigned fonts = f.fonts, ptys = f.ptys, renderers = f.renderers;
        check_equal(workspace_restart(&f, saved, &services), GTY_CAPACITY_EXCEEDED);
        check_equal(f.fonts, fonts); check_equal(f.ptys, ptys); check_equal(f.renderers, renderers);
        check_null(f.process.windows); check_equal(gty_app_cpu_bytes(&f.process),app_fixture_option_bytes(&f.app));
    }
    it("rejects different archived per-tab pane quotas before native preparation") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK); check_equal(gty_app_detach(&f.app, false), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "panes_per_tab_max", 2u), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[1], "panes_per_tab_max", 3u), GTY_OK);
        unsigned fonts = f.fonts, ptys = f.ptys;
        check_equal(workspace_restart(&f, saved, &services), GTY_INVALID_DATA);
        check_equal(f.fonts, fonts); check_equal(f.ptys, ptys); check_null(f.process.windows);
    }
    it("rejects different archived GPU budgets before native preparation") {
        check_equal(gty_app_new_tab(&f.app),GTY_OK); check_equal(gty_app_detach(&f.app,false),GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app,&saved),GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0],"gpu_storage_bytes_max",1024u),GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[1],"gpu_storage_bytes_max",2048u),GTY_OK);
        unsigned fonts = f.fonts, ptys = f.ptys;
        check_equal(workspace_restart(&f,saved,&services),GTY_INVALID_DATA);
        check_equal(f.fonts,fonts); check_equal(f.ptys,ptys); check_null(f.process.windows);
        check_equal(f.process.gpu_budget.limit,UINT64_C(0));
    }
    it("rejects an over-quota restore before native fonts surfaces or children are prepared") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "sessions_max", 1u), GTY_OK);
        unsigned fonts = f.fonts, ptys = f.ptys, renderers = f.renderers;
        check_equal(workspace_restart(&f, saved, &services), GTY_CAPACITY_EXCEEDED);
        check_equal(f.fonts, fonts); check_equal(f.ptys, ptys); check_equal(f.renderers, renderers);
        check_equal(f.process.sessions.used, UINT64_C(0)); check_equal(f.process.sessions.limit, UINT64_C(0));
        check_null(f.process.windows); check_equal(gty_app_cpu_bytes(&f.process),app_fixture_option_bytes(&f.app));
    }
    it("reserves the complete restore at the exact Session limit and releases it on close") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[0], "sessions_max", 2u), GTY_OK);
        check_equal(workspace_restart(&f, saved, &services), GTY_OK);
        check_equal(f.process.sessions.used, UINT64_C(2)); check_equal(f.process.sessions.limit, UINT64_C(2));
        check_equal(f.process.restore_sessions.remaining, UINT64_C(0));
        unsigned ptys = f.ptys; check_equal(gty_app_new_tab(&f.app), GTY_CAPACITY_EXCEEDED); check_equal(f.ptys, ptys);
        workspace_stop(&f); check_equal(f.process.sessions.used, UINT64_C(0));
    }
    it("rejects different archived process Session limits across windows before native preparation") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK); check_equal(gty_app_detach(&f.app, false), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK); check_equal(saved->window_count, UINT32_C(2));
        check_equal(workspace_count_limit(&saved->windows[0], "sessions_max", 2u), GTY_OK);
        check_equal(workspace_count_limit(&saved->windows[1], "sessions_max", 3u), GTY_OK);
        unsigned fonts = f.fonts, ptys = f.ptys;
        check_equal(workspace_restart(&f, saved, &services), GTY_INVALID_DATA);
        check_equal(f.fonts, fonts); check_equal(f.ptys, ptys); check_null(f.process.windows);
        check_equal(f.process.sessions.used, UINT64_C(0));
    }
    it("starts and restores a configured profile key source cursor policy and colors without CLI launch flags") {
        wchar_t file[1024];
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, CLEARTTY_CONFIGURED_STARTUP_PATH, -1, file, 1024) > 0);
        wchar_t *argv[] = {L"cleartty", L"--config", file};
        check_equal(gty_app_parse_options(&options_app, 3, argv), GTY_OK); check_null(options_app.command.bytes.data);
        check_equal(gty_app_configure_selected(&options_app,gty_heap_allocator(),&decoded), GTY_OK);
        check_equal(options_app.startup_profile.bytes.data, "blue"); check_equal(options_app.command.bytes.data, "cleartty_pty_child.exe --tab-session");
        check_false(options_app.command_explicit); check_false(options_app.keybinds_explicit);
        check_contains(options_app.keybind_path.bytes.data, "profiles.keys");
        gty_action action;
        check_true(gty_keybind_table_lookup(&options_app.input.keys, VK_F1, 0u, &action));
        check_equal(action, GTY_ACTION_NEW_TAB_PROFILE);
        workspace_stop(&f);
        f.app = options_app; options_app = (gty_app){0};
        f.process = (gty_app_process){0}; f.app.process = &f.process;
        check_equal(gty_app_memory_open(&f.process,gty_heap_allocator()),GTY_OK);
        f.app.instance = GetModuleHandleW(NULL); f.app.show = SW_HIDE;
        f.process.initial = &f.app;
        /* Rebind callbacks/gates after transferring pre-activation storage. */
        check_equal(gty_app_setup_input(&f.app, NULL), GTY_OK);
        gty_app_component_host host = {&f.process, gty_app_process_open, gty_app_process_close, gty_app_run};
        check_equal(gty_app_components_start(gty_app_retained_allocator(&f.process),&host, &services, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(workspace_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        for (unsigned restored = 0u; restored < 2u; ++restored) {
            if (restored != 0u) {
                check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
                check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
                check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_OK);
                check_equal(workspace_restart(&f, decoded, &services), GTY_OK);
                check_true(KillTimer(f.app.window, 1u) != 0);
                check_equal(workspace_wait_title(f.app.termio, "tab-blue"), GTY_OK);
            }
            /* Transfer the sole damage consumer to this test snapshot. */
            check_equal(gty_render_thread_stop(f.app.render_thread), GTY_OK);
            check_equal(gty_render_state_init(gty_heap_allocator(), &observed_state, f.app.rows, f.app.cols), GTY_OK);
            size_t copied;
            check_equal(gty_termio_sync_render_state(f.app.termio, &observed_state, &copied), GTY_OK);
            check_equal(observed_state.cursor_style, GTY_CURSOR_BLINK_BAR);
            check_equal(observed_state.cells[0].foreground, UINT32_C(0x89abcdff));
            check_equal(observed_state.cells[f.app.cols].background, UINT32_C(0x123456ff));
            check_equal(f.app.config.cursor.blink_interval_ms, 73);
            check_equal(f.app.config.colors.selection_background, UINT32_C(0x432100ff));
            check_equal(f.cursor_color, UINT32_C(0xff4000ff)); check_equal(f.cursor_text_color, UINT32_C(0x0020ffff));
            check_equal(f.app.config.palette.color15, UINT32_C(0xfefdfcff));
            check_true(gty_keybind_table_lookup(&f.app.input.keys, VK_F1, 0u, &action));
            check_equal(gty_termio_enqueue_input(f.app.termio, (const uint8_t *)"p", 1u), GTY_OK);
            check_equal(workspace_wait_title(f.app.termio, "tab-palette"), GTY_OK);
            check_equal(gty_termio_sync_render_state(f.app.termio, &observed_state, &copied), GTY_OK);
            check_equal(observed_state.cells[0].foreground, UINT32_C(0x102030ff));
            gty_render_state_destroy(&observed_state);
        }
    }
    it("rejects an absent application launch setting instead of choosing a shell") {
        wchar_t file[1024];
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, CLEARTTY_NO_STARTUP_PATH, -1, file, 1024) > 0);
        wchar_t *argv[] = {L"cleartty", L"--config", file};
        check_equal(gty_app_parse_options(&options_app, 3, argv), GTY_OK);
        check_equal(gty_app_configure_selected(&options_app,gty_heap_allocator(),&decoded), GTY_INVALID_DATA);
        check_null(options_app.command.bytes.data); check_equal(options_app.config_error.kind, GTY_CONFIG_ERROR_REQUIRED);
        check_equal(options_app.config_error.token.data, "app.command or app.default_profile");
    }
    it("keeps the actual native Save as picker usable after queued-message fixture teardown") {
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app,&saved),GTY_OK);
        /* A normal posted message can defer generation of low-priority WM_QUIT.
         * The fixture must retire both after its native owners have quiesced. */
        check_true(PostThreadMessageW(GetCurrentThreadId(),WM_NULL,0u,0u) != 0);
        check_equal(workspace_restart(&f,saved,&services),GTY_OK);
        check_true(KillTimer(f.app.window,1u) != 0);
        check_equal(workspace_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&f.process),tstr_to_v(snapshot_path),GTY_WORKSPACE_MAX_BYTES,&f.process.checkpoint_path),GTY_OK);
        dialog_driver.owner=f.app.window; dialog_driver.accept=true;
        dialog_driver.started=GetTickCount(); workspace_dialog_driver=&dialog_driver;
        dialog_driver.timer=SetTimer(NULL,0u,50u,workspace_drive_save_dialog); check_not_equal(dialog_driver.timer,(UINT_PTR)0u);
        bool handled=false;
        gty_status status=gty_input_key(&f.app.input,'S',GTY_MOD_CONTROL|GTY_MOD_SHIFT|GTY_MOD_ALT,&handled);
        snapshot_created=f.process.checkpoint_result.state==SALTS_FS_REPLACE_PUBLISHED_DURABLE;
        check_true(KillTimer(NULL,dialog_driver.timer) != 0); dialog_driver.timer=0u; workspace_dialog_driver=NULL;
        info("Teardown picker: Native=%u dialog=%d posted=%d timedout=%d",f.process.checkpoint_result.native_error,
            dialog_driver.saw_dialog,dialog_driver.posted,dialog_driver.timed_out);
        check_equal(status,GTY_OK); check_true(handled); check_true(dialog_driver.saw_dialog); check_true(dialog_driver.posted);
        check_false(dialog_driver.failed); check_false(dialog_driver.timed_out); check_true(snapshot_created);
        check_equal(gty_win32_read_file(gty_heap_allocator(),snapshot_path,GTY_WORKSPACE_MAX_BYTES,&file_input),GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(),file_input.bytes,&decoded),GTY_OK);
        check_equal(decoded->window_count,UINT32_C(1));
    }
    for (unsigned accept = 0u; accept < 2u; ++accept) {
    it("opens the actual native Save as picker and consumes accept or cancel accept=%u", accept) {
        check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&f.process),tstr_to_v(snapshot_path),GTY_WORKSPACE_MAX_BYTES,&f.process.checkpoint_path),GTY_OK);
        dialog_driver.owner = f.app.window; dialog_driver.accept = accept != 0u;
        dialog_driver.started = GetTickCount(); workspace_dialog_driver = &dialog_driver;
        dialog_driver.timer = SetTimer(NULL, 0u, 50u, workspace_drive_save_dialog); check_not_equal(dialog_driver.timer, (UINT_PTR)0u);
        bool handled = false;
        gty_status status = gty_input_key(&f.app.input, 'S', GTY_MOD_CONTROL | GTY_MOD_SHIFT | GTY_MOD_ALT, &handled);
        snapshot_created = f.process.checkpoint_result.state == SALTS_FS_REPLACE_PUBLISHED_DURABLE;
        check_true(KillTimer(NULL, dialog_driver.timer) != 0); dialog_driver.timer = 0u; workspace_dialog_driver = NULL;
        info("Native=%u dialog=%d posted=%d timedout=%d", f.process.checkpoint_result.native_error,
            dialog_driver.saw_dialog, dialog_driver.posted, dialog_driver.timed_out);
        check_equal(status, GTY_OK); check_true(handled); check_true(dialog_driver.saw_dialog); check_true(dialog_driver.posted);
        check_false(dialog_driver.failed); check_false(dialog_driver.timed_out); check_false(f.process.checkpoint_gate.active);
        if (accept != 0u) {
            check_true(snapshot_created);
            check_equal(gty_win32_read_file(gty_heap_allocator(), snapshot_path, GTY_WORKSPACE_MAX_BYTES, &file_input), GTY_OK);
            check_equal(gty_workspace_decode(gty_heap_allocator(), file_input.bytes, &decoded), GTY_OK); check_equal(decoded->window_count, 1u);
        } else {
            check_false(snapshot_created); check_equal(GetFileAttributesW(snapshot_file), INVALID_FILE_ATTRIBUTES);
            check_equal(f.process.checkpoint_path.bytes.data, snapshot_path);
        }
    }
    }
    it("commits overwrite through the default save binding and restores names and archived text into a new child") {
        gty_status status = gty_app_workspace_save(&f.app, tstr_to_v(snapshot_path));
        snapshot_created = f.process.checkpoint_result.state == SALTS_FS_REPLACE_PUBLISHED_DURABLE;
        check_equal(status, GTY_OK); check_true(snapshot_created);
        check_equal(gty_win32_read_source(gty_heap_allocator(), snapshot_path, GTY_WORKSPACE_MAX_BYTES, &original_file), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[0].id, vstr_from_cstr("Saved red session")), GTY_OK);
        check_equal(gty_app_text(&f.app, vstr_from_cstr("r")), GTY_OK);
        check_equal(workspace_wait_title(f.app.termio, "tab-red"), GTY_OK);
        bool handled = false;
        check_equal(gty_input_key(&f.app.input, 'S', GTY_MOD_CONTROL | GTY_MOD_SHIFT, &handled), GTY_OK); check_true(handled);
        check_equal(gty_win32_read_source(gty_heap_allocator(), snapshot_path, GTY_WORKSPACE_MAX_BYTES, &overwritten_file), GTY_OK);
        check_equal(original_file.device, overwritten_file.device); check_equal(original_file.object, overwritten_file.object);
        check_equal(original_file.object_high, overwritten_file.object_high);
        check_equal(gty_workspace_decode(gty_heap_allocator(), overwritten_file.text, &decoded), GTY_OK);
        check_equal(decoded->windows[0].tabs[0].name.bytes.data, "Saved red session");
        check_contains(decoded->windows[0].tabs[0].panes[0].transcript.bytes.data, "tab-red");
        check_equal(workspace_restart(&f, decoded, &services), GTY_OK);
        check_equal(workspace_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_termio_copy_transcript(gty_heap_allocator(),f.app.termio, GTY_TRANSCRIPT_MAX_BYTES, &transcript), GTY_OK); check_contains(transcript.bytes.data, "tab-red");
        check_equal(f.app.tab_set.items[0].name.bytes.data, "Saved red session"); check_equal(f.child_count, 2u);
    }
    it("rejects an unrelated destination without changing it or the previously committed save path") {
        bytes = workspace_test_take(tstr_dup("unrelated data")); check_not_null(bytes.bytes.data);
        check_true(workspace_write_snapshot(snapshot_file, bytes, &snapshot_created));
        check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&f.process),vstr_from_cstr("previous.ctty"),GTY_WORKSPACE_MAX_BYTES,&f.process.checkpoint_path),GTY_OK);
        check_equal(gty_app_workspace_save(&f.app, tstr_to_v(snapshot_path)), GTY_INVALID_DATA);
        check_equal(f.process.checkpoint_path.bytes.data, "previous.ctty");
        check_equal(f.process.checkpoint_result.state, SALTS_FS_REPLACE_NOT_PUBLISHED);
        check_equal(gty_win32_read_file(gty_heap_allocator(), snapshot_path, GTY_WORKSPACE_MAX_BYTES, &file_input), GTY_OK);
        check_equal(file_input.bytes.data, "unrelated data"); check_equal(f.process.control.failure, GTY_OK);
    }
    it("uses one process gate to consume nested saves from an independently detached window") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK); check_equal(gty_app_detach(&f.app, false), GTY_OK);
        f.process.checkpoint_gate.active = true;
        bool handled = false;
        check_equal(gty_input_key(&gty_app_surface_at(&f.process, 1)->input, 'S', GTY_MOD_CONTROL | GTY_MOD_SHIFT, &handled), GTY_OK);
        check_true(handled); check_equal(f.process.checkpoint_gate.consumed_count, (size_t)1u);
        check_null(f.process.checkpoint_path.bytes.data); check_equal(GetFileAttributesW(snapshot_file), INVALID_FILE_ATTRIBUTES);
        f.process.checkpoint_gate.active = false;
    }
    it("restores detached windows sparse zoomed splits names ratios and archived output into new shells") {
        f.app.keybinds_explicit = true;
        check_equal(gty_app_owned_path(gty_app_retained_allocator(&f.process),vstr_from_cstr("profiles.keys"),vstr_from_cstr(CLEARTTY_WORKSPACE_CONFIG_PATH),&f.app.keybind_path),GTY_OK);
        check_equal(gty_app_read_keys(gty_heap_allocator(), f.app.keybind_path.bytes.data, &f.app.input.keys), GTY_OK);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(gty_app_split(&f.app, false), GTY_OK);
        check_equal(gty_app_close_pane_at(&f.app, 0u, 0u), GTY_OK);
        check_equal(gty_app_resize_pane(&f.app, false, true), GTY_OK);
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[0].id, vstr_from_cstr("\xe5\xbc\x80\xe5\x8f\x91")), GTY_OK);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[1].id, vstr_from_cstr("Other")), GTY_OK);
        check_equal(gty_app_move_tab(&f.app, true), GTY_OK);
        check_equal(gty_termio_enqueue_input(f.app.termio, (const uint8_t *)"r", 1u), GTY_OK);
        check_equal(workspace_wait_title(f.app.termio, "tab-red"), GTY_OK);
        check_equal(gty_app_select_tab(&f.app, 1u), GTY_OK);
        check_equal(gty_app_detach(&f.app, false), GTY_OK);
        gty_app *other = gty_app_surface_at(&f.process, 1); check_not_null(other);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),other, &saved), GTY_OK);
        check_equal(saved->window_count, UINT32_C(2)); check_equal(saved->active_window, UINT32_C(1));
        check_equal(saved->windows[0].tab_count, UINT32_C(1)); check_equal(saved->windows[1].tab_count, UINT32_C(1));
        check_true(saved->windows[0].keybinds_explicit); check_true(saved->windows[1].keybinds_explicit);
        check_false(saved->windows[1].tabs[0].panes[0].present);
        check_true(saved->windows[1].tabs[0].zoomed);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_OK);
        unsigned old_children = f.child_count;
        check_equal(workspace_restart(&f, decoded, &services), GTY_OK);
        for (unsigned i = 0u; i < old_children; ++i) check_equal(WaitForSingleObject(f.children[i], 3000u), (DWORD)WAIT_OBJECT_0);
        check_equal(f.child_count-old_children, 3u);
        other = gty_app_surface_at(&f.process, 1); check_not_null(other);
        check_true(f.app.keybinds_explicit); check_true(other->keybinds_explicit);
        check_equal(gty_app_reload_config(&f.app), GTY_OK);
        gty_action action;
        check_true(gty_keybind_table_lookup(&f.app.input.keys, VK_F1, 0u, &action)); check_equal(action, GTY_ACTION_NEW_TAB_PROFILE);
        check_equal(strcmp(f.app.tab_set.items[0].name.bytes.data, "Other"), 0);
        check_equal(strcmp(other->tab_set.items[0].name.bytes.data, "\xe5\xbc\x80\xe5\x8f\x91"), 0);
        check_true(other->tab_set.items[0].topology.zoomed); check_null(other->tab_set.items[0].owners[0]);
        check_true(gty_app_tab_termio(&other->tab_set.items[0]) == gty_session_io(other->tab_set.items[0].owners[decoded->windows[1].tabs[0].focused_pane]));
        check_equal(other->tab_set.items[0].topology.split.nodes[0].ratio, decoded->windows[1].tabs[0].split.nodes[0].ratio);
        check_equal(f.app.config.generation, 5); check_equal(other->config.generation, 4);
        check_equal(decoded->windows[0].config.generation, 4);
        check_true(f.app.config_source != other->config_source);
        check_null(f.app.tab_set.items[0].launch.title.bytes.data); check_null(f.app.tab_set.items[0].launch.id.bytes.data);
        check_true(cmeta_fs_path_is_absolute(f.app.tab_set.items[0].launch.directory.bytes.data));
        check_equal(workspace_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_termio_copy_transcript(gty_heap_allocator(),f.app.termio, GTY_TRANSCRIPT_MAX_BYTES, &transcript), GTY_OK);
        check_not_null(strstr(transcript.bytes.data, "tab-red")); check_not_null(strstr(transcript.bytes.data, "tab-blue"));
        gty_search_match match;
        check_equal(gty_termio_find(f.app.termio, vstr_from_cstr("tab-red"), false, true, &match), GTY_OK); check_true(match.found);
        gty_app_close_surface(&f.app); gty_app_release_storage(&f.app);
        check_equal(gty_termio_enqueue_input(other->termio, (const uint8_t *)"g", 1u), GTY_OK);
        check_equal(workspace_wait_title(other->termio, "tab-green"), GTY_OK);
        check_equal(f.process.control.failure, GTY_OK);
    }
    for (unsigned maximized = 0u; maximized < 2u; ++maximized) {
    it("restores native normal placement and maximized geometry before importing text maximized=%u", maximized) {
        (void)ShowWindow(f.app.window, maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
        check_equal(f.process.control.failure, GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        uint32_t cols = saved->windows[0].cols, rows = saved->windows[0].rows;
        check_equal(workspace_restart(&f, saved, &services), GTY_OK);
        check_equal(f.app.render_layout.cols, cols); check_equal(f.app.render_layout.rows, rows);
        WINDOWPLACEMENT placement = {0}; placement.length = sizeof(placement);
        check_true(GetWindowPlacement(f.app.window, &placement) != 0);
        check_equal(placement.showCmd == SW_SHOWMAXIMIZED, maximized != 0u);
        check_equal(placement.rcNormalPosition.left, saved->windows[0].x);
        check_equal(placement.rcNormalPosition.top, saved->windows[0].y);
        check_equal(gty_render_thread_last_status(f.app.render_thread), GTY_OK);
    }
    }
    it("ends restore after a constructor close and retires every unused window reservation") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(gty_app_detach(&f.app, false), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(saved->window_count, UINT32_C(2));
        unsigned fonts = f.fonts, ptys = f.ptys, renderers = f.renderers;
        f.close_on_font = true;
        check_equal(workspace_restart(&f, saved, &services), GTY_CLOSED);
        check_equal(f.cancelled_reservations, (size_t)2u); check_true(f.cancelled_font_live);
        check_equal(f.fonts, fonts + 1u); check_equal(f.ptys, ptys); check_equal(f.renderers, renderers);
        check_equal(f.process.control.phase, GTY_PROCESS_CLOSED);
        check_null(f.process.windows); check_equal(gty_app_cpu_bytes(&f.process),app_fixture_option_bytes(&f.app));
        check_equal(f.process.sessions.used, UINT64_C(0)); check_equal(f.process.restore_sessions.remaining, UINT64_C(0));
        check_null(f.process.components); check_null(f.app.font); check_null(f.app.window);
    }
    it("rolls back an already started restored child when the next child fails") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        f.reject_pty = f.ptys+2u;
        check_equal(workspace_restart(&f, saved, &services), GTY_OUT_OF_MEMORY);
        check_null(f.process.components); check_null(f.app.window); check_equal(f.app.tab_set.model.count, (size_t)0u);
        check_equal(f.process.sessions.used, UINT64_C(0)); check_equal(f.process.restore_sessions.remaining, UINT64_C(0));
        for (unsigned i = 0u; i < f.child_count; ++i) check_equal(WaitForSingleObject(f.children[i], 3000u), (DWORD)WAIT_OBJECT_0);
    }
    for (unsigned moved = 0u; moved < 2u; ++moved) {
    it("restores each hidden split's own directory after encoding and Session transfer moved=%u",moved) {
        launch_command_text = tstr_format("\"{}\" --directory-location file:///C:/Windows",CLEARTTY_PTY_CHILD_PATH);
        check_not_null(launch_command_text);
        check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&f.process),tstr_to_v(launch_command_text),INT_MAX,&launch.command),GTY_OK);
        check_equal(gty_app_new_tab_launch(&f.app,&launch),GTY_OK);
        vstr original;
        check_equal(gty_session_launch_directory(gty_app_active_session(&f.app),&original),GTY_OK);
        pane_start_directory = tstr_from_v(original); check_not_null(pane_start_directory);
        check_not_equal(pane_start_directory,"C:\\Windows");
        check_equal(workspace_wait_title(f.app.termio,pane_start_directory),GTY_OK);
        check_equal(gty_app_split(&f.app,true),GTY_OK);
        check_equal(workspace_wait_title(f.app.termio,"C:\\Windows"),GTY_OK);
        check_equal(gty_app_toggle_pane_zoom(&f.app),GTY_OK);
        gty_session_token identity = gty_session_identity(gty_app_active_session(&f.app));
        if (moved != 0u) check_equal(gty_app_detach(&f.app,false),GTY_OK);
        gty_app *selected = moved != 0u ? gty_app_surface_at(&f.process,1u) : &f.app;
        check_equal(gty_session_identity(gty_app_active_session(selected)).id,identity.id);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app,&saved),GTY_OK);
        uint32_t window = moved != 0u ? 1u : 0u, tab = moved != 0u ? 0u : 1u;
        const gty_workspace_tab *snapshot = &saved->windows[window].tabs[tab];
        check_equal(snapshot->panes[0].directory.bytes.data,pane_start_directory);
        check_equal(snapshot->panes[1].directory.bytes.data,"C:\\Windows"); check_true(snapshot->zoomed);
        check_equal(snapshot->directory.bytes.data,pane_start_directory);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved,&bytes),GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(),bytes.bytes,&decoded),GTY_OK);
        check_equal(workspace_restart(&f,decoded,&services),GTY_OK);
        selected = gty_app_surface_at(&f.process,window);
        gty_app_tab *restored = &selected->tab_set.items[tab];
        check_true(restored->topology.zoomed);
        check_equal(workspace_wait_title(gty_session_io(restored->owners[0]),pane_start_directory),GTY_OK);
        check_equal(workspace_wait_title(gty_session_io(restored->owners[1]),"C:\\Windows"),GTY_OK);
        check_equal(gty_app_select_tab(selected,tab),GTY_OK);
        /* Titles come from fresh child GetCurrentDirectoryW, not saved text.
         * After clearing OSC7, further creation must still use this pane's
         * startup directory rather than the shared tab's different template. */
        check_equal(gty_session_enqueue_input(gty_app_active_session(selected),vstr_from_cstr("r")),GTY_OK);
        check_equal(workspace_wait_title(selected->termio,"directory-cleared"),GTY_OK);
        check_equal(gty_app_new_tab(selected),GTY_OK);
        check_equal(workspace_wait_title(selected->termio,"C:\\Windows"),GTY_OK);
        check_equal(gty_session_launch_directory(gty_app_active_session(selected),&original),GTY_OK);
        check_true(vstr_eq(original,vstr_from_cstr("C:\\Windows")));
    }
    }
    it("restores multiple tabs with an inactive zoomed split and a reset profile tab name") {
        check_equal(gty_config_profile_count(f.app.config_source), (size_t)2u);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[0].id, vstr_from_cstr("Retained")), GTY_OK);
        check_equal(gty_termio_enqueue_input(f.app.termio, (const uint8_t *)"g", 1u), GTY_OK);
        check_equal(workspace_wait_title(f.app.termio, "tab-green"), GTY_OK);
        check_equal(gty_app_profile_launch(gty_app_retained_allocator(&f.process),&f.app,1u,&launch), GTY_OK);
        check_equal(gty_app_new_tab_launch(&f.app, &launch), GTY_OK);
        check_equal(workspace_wait_title(f.app.termio, "directory-ready"), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[1].id, vstr_from_cstr("")), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(saved->windows[0].tab_count, UINT32_C(2)); check_equal(saved->windows[0].active_tab, UINT32_C(1));
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(), bytes.bytes, &decoded), GTY_OK);
        check_equal(workspace_restart(&f, decoded, &services), GTY_OK);
        check_equal(f.app.tab_set.model.count, (size_t)2u); check_equal(gty_app_active_tab(&f.app), (size_t)1u);
        check_true(f.app.tab_set.items[0].topology.zoomed); check_equal(strcmp(f.app.tab_set.items[0].name.bytes.data, "Retained"), 0);
        check_null(f.app.tab_set.items[1].name.bytes.data);
        check_equal(strcmp(f.app.tab_set.items[1].launch.id.bytes.data, "cwd"), 0);
        check_equal(strcmp(f.app.tab_set.items[1].launch.title.bytes.data, "Directory console"), 0);
        check_equal(strcmp(f.app.tab_set.items[1].launch.directory.bytes.data, decoded->windows[0].tabs[1].directory.bytes.data), 0);
        check_equal(gty_config_profile_count(f.app.config_source), (size_t)2u);
        check_equal(workspace_wait_title(f.app.termio, "directory-ready"), GTY_OK);
        check_equal(gty_app_select_tab(&f.app, 0u), GTY_OK);
        check_equal(workspace_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        gty_search_match match;
        check_equal(gty_termio_find(f.app.termio, vstr_from_cstr("tab-green"), false, true, &match), GTY_OK); check_true(match.found);
        check_equal(f.process.control.failure, GTY_OK);
    }
    it("validates text at a changed native pane width before import instead of clipping during startup") {
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        gty_workspace_window *w = &saved->windows[0]; gty_workspace_pane *pane = &w->tabs[0].panes[0];
        gty_owned_bytes_destroy(&pane->transcript); pane->transcript = workspace_test_take(tstr_new_len(NULL, 257u)); check_not_null(pane->transcript.bytes.data);
        memset((void *)pane->transcript.bytes.data, 'R', 256u); ((char *)pane->transcript.bytes.data)[256] = '\n';
        w->width /= 2u;
        check_equal(workspace_restart(&f, saved, &services), GTY_OK);
        check_true(f.app.render_layout.cols < saved->windows[0].cols);
        check_equal(workspace_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_termio_copy_transcript(gty_heap_allocator(),f.app.termio, GTY_TRANSCRIPT_MAX_BYTES, &transcript), GTY_OK);
        check_equal(strncmp(transcript.bytes.data, pane->transcript.bytes.data, pane->transcript.bytes.len), 0);
        uint32_t measured = 0u;
        check_equal(gty_transcript_measure(gty_heap_allocator(), pane->transcript.bytes, f.app.render_layout.cols, &measured), GTY_OK);
        gty_history_info history; check_equal(gty_termio_history_info(f.app.termio, &history), GTY_OK);
        check_true(history.retained_rows >= measured);
    }
    it("prepares every native renderer before launching any restored child") {
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(gty_app_detach(&f.app, false), GTY_OK);
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        unsigned ptys = f.ptys; f.reject_renderer = f.renderers+2u;
        check_equal(workspace_restart(&f, saved, &services), GTY_OUT_OF_MEMORY);
        check_equal(f.ptys, ptys); check_null(f.process.components); check_null(f.app.window);
        check_null(f.process.windows); check_equal(gty_app_cpu_bytes(&f.process),app_fixture_option_bytes(&f.app));
    }
    it("rejects an invalid archive before constructing any native renderer or shell") {
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        gty_workspace_pane *pane = &saved->windows[0].tabs[0].panes[0];
        gty_owned_bytes_destroy(&pane->transcript); pane->transcript = workspace_test_take(tstr_dup("\x1b[2J\n")); check_not_null(pane->transcript.bytes.data);
        unsigned ptys = f.ptys, renderers = f.renderers;
        check_equal(workspace_restart(&f, saved, &services), GTY_INVALID_DATA);
        check_equal(f.ptys, ptys); check_equal(f.renderers, renderers);
        check_null(f.process.components); check_null(f.app.window);
    }
    it("loads only the explicitly selected session and rejects command configuration and profile overrides") {
        check_equal(workspace_fixture_capture(gty_heap_allocator(),&f.app, &saved), GTY_OK);
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &bytes), GTY_OK);
        check_true(workspace_write_snapshot(snapshot_file, bytes, &snapshot_created));
        wchar_t *argv[] = {L"cleartty.exe", L"--restore-session", snapshot_file};
        check_equal(gty_app_parse_options(&options_app, 3, argv), GTY_OK);
        check_equal(gty_app_configure_selected(&options_app,gty_heap_allocator(),&decoded), GTY_OK);
        check_true(options_process.restore == decoded); check_null(options_app.config_path.bytes.data); check_null(options_app.config_source);
        check_equal(decoded->window_count, UINT32_C(1));
        wchar_t *conflicts[] = {L"--command", L"--config", L"--keybinds", L"--profile"};
        for (size_t i = 0u; i < sizeof(conflicts)/sizeof(conflicts[0]); ++i) {
            gty_app_release_storage(&options_app); gty_owned_bytes_destroy(&options_process.restore_path);
            check_equal(gty_app_memory_close(&options_process),GTY_OK);
            options_app = (gty_app){0}; options_process = (gty_app_process){0}; options_app.process = &options_process;
            check_equal(gty_app_memory_open(&options_process,gty_heap_allocator()),GTY_OK);
            wchar_t *bad[] = {L"cleartty.exe", L"--restore-session", snapshot_file, conflicts[i], L"override"};
            check_equal(gty_app_parse_options(&options_app, 5, bad), GTY_INVALID_ARGUMENT);
            check_null(options_process.restore);
        }
        for (size_t i = 0u; i < sizeof(conflicts)/sizeof(conflicts[0]); ++i) {
            gty_app_release_storage(&options_app); gty_owned_bytes_destroy(&options_process.restore_path);
            check_equal(gty_app_memory_close(&options_process),GTY_OK);
            options_app = (gty_app){0}; options_process = (gty_app_process){0}; options_app.process = &options_process;
            check_equal(gty_app_memory_open(&options_process,gty_heap_allocator()),GTY_OK);
            wchar_t *empty[] = {L"cleartty.exe", conflicts[i], L""};
            check_equal(gty_app_parse_options(&options_app, 3, empty), GTY_INVALID_ARGUMENT);
        }
    }
    it("fails an explicitly selected corrupt snapshot without loading adjacent configuration") {
        bytes = workspace_test_take(tstr_dup("corrupt snapshot")); check_not_null(bytes.bytes.data);
        check_true(workspace_write_snapshot(snapshot_file, bytes, &snapshot_created));
        wchar_t *argv[] = {L"cleartty.exe", L"--restore-session", snapshot_file};
        check_equal(gty_app_parse_options(&options_app, 3, argv), GTY_OK);
        check_equal(gty_app_configure_selected(&options_app,gty_heap_allocator(),&decoded), GTY_INVALID_DATA);
        check_null(decoded); check_null(options_process.restore); check_null(options_app.config_path.bytes.data); check_null(options_app.config_source);
    }
    it("saves through the production action then restores the Unicode file through the actual executable") {
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[0].id, vstr_from_cstr("Workspace root")), GTY_OK);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[1].id, vstr_from_cstr("Workspace other")), GTY_OK);
        check_equal(gty_app_detach(&f.app, false), GTY_OK);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(&f.process),tstr_dup(snapshot_path),GTY_CONFIG_MAX_PATH_BYTES,&f.process.restore_path),GTY_OK); check_not_null(f.process.restore_path.bytes.data);
        bool handled = false;
        gty_status status = gty_input_key(&gty_app_surface_at(&f.process, 1)->input, 'S', GTY_MOD_CONTROL | GTY_MOD_SHIFT, &handled);
        snapshot_created = f.process.checkpoint_result.state == SALTS_FS_REPLACE_PUBLISHED_DURABLE;
        check_equal(status, GTY_OK); check_true(handled); check_true(snapshot_created);
        check_equal(gty_win32_read_file(gty_heap_allocator(), snapshot_path, GTY_WORKSPACE_MAX_BYTES, &file_input), GTY_OK);
        check_equal(gty_workspace_decode(gty_heap_allocator(), file_input.bytes, &saved), GTY_OK);
        check_equal(saved->window_count, 2u); check_equal(saved->active_window, 1u);
        gty_owned_bytes_destroy(&f.process.restore_path); f.process.restore_path=(gty_owned_bytes){0};
        workspace_stop(&f);
        cli_job = CreateJobObjectW(NULL, NULL); check_not_null(cli_job);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0}; limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        check_true(SetInformationJobObject(cli_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) != 0);
        cli_command = tstr_format("\"{}\" --restore-session \"{}\"", CLEARTTY_APP_PATH, snapshot_path); check_not_null(cli_command);
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, cli_command, -1, cli_wide, 4096) > 0);
        STARTUPINFOW startup = {0}; startup.cb = sizeof(startup);
        check_true(CreateProcessW(NULL, cli_wide, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &startup, &cli) != 0);
        check_true(AssignProcessToJobObject(cli_job, cli.hProcess) != 0); cli_assigned = true;
        check_not_equal(ResumeThread(cli.hThread), (DWORD)-1);
        workspace_windows found = {.pid = cli.dwProcessId}; ULONGLONG deadline = GetTickCount64()+5000u;
        do {
            found.count = 0u; check_true(EnumWindows(workspace_enum, (LPARAM)&found) != 0);
            if (found.count == 2u) break;
            check_equal(WaitForSingleObject(cli.hProcess, 10u), (DWORD)WAIT_TIMEOUT);
        } while (GetTickCount64() < deadline);
        check_equal(found.count, 2u);
        bool root = false, other = false;
        for (unsigned i = 0u; i < found.count; ++i) {
            wchar_t title[256]; check_true(GetWindowTextW(found.handles[i], title, 256) > 0);
            if (wcsstr(title, L"Workspace root") != NULL) root = true;
            if (wcsstr(title, L"Workspace other") != NULL) other = true;
        }
        check_true(root); check_true(other);
        for (unsigned i = 0u; i < found.count; ++i) check_true(PostMessageW(found.handles[i], WM_CLOSE, 0u, 0) != 0);
        check_equal(WaitForSingleObject(cli.hProcess, 10000u), (DWORD)WAIT_OBJECT_0);
        DWORD code; check_true(GetExitCodeProcess(cli.hProcess, &code) != 0); check_equal(code, (DWORD)0u);
    }
}
