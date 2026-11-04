/* Actual private window/input/config/ConPTY paths, with native providers. */
#include "../src/apprt/win32/app.c"
#include "app_option_fixture.h"
#include "component_owner_fixture.h"
#include <tinytest.h>

static uint32_t profile_observed_period;
static gty_status profile_observe_renderer(void *self, const gty_gl_renderer_config *config, gty_gl_renderer **out) {
    *(uint32_t *)self = config->cursor_blink_interval_ms;
    return gty_gl_renderer_create(config, out);
}
CMETA_IMPLEMENTS(gty_app_render_factory, profile_observed_renderers, 0u, .create = profile_observe_renderer);

static gty_status profile_wait_title(gty_termio *termio, const char *expected) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        char text[GTY_VT_MAX_TITLE_BYTES + 1u]; size_t length; uint64_t generation;
        gty_status status = gty_termio_copy_title(termio, text, sizeof(text), &length, &generation);
        if (status != GTY_OK) return status;
        if (strcmp(text, expected) == 0) return GTY_OK;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return GTY_TIMEOUT;
}
static bool profile_contains_directory(gty_termio *termio) {
    wchar_t input[1024], canonical[1024]; char expected[4096], text[16384]; size_t bytes;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, CLEARTTY_PROFILE_DIRECTORY, -1, input, 1024) <= 0) return false;
    DWORD units = GetFullPathNameW(input, 1024u, canonical, NULL);
    if (units == 0u || units >= 1024u || WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        canonical, -1, expected, sizeof(expected), NULL, NULL) <= 0) return false;
    if (gty_termio_copy_for_clipboard(termio, text, sizeof(text), &bytes) != GTY_OK) return false;
    if (bytes >= sizeof(text)) return false;
    text[bytes] = '\0';
    return strstr(text, expected) != NULL;
}
static bool profile_write_new(const wchar_t *path, vstr text, bool *created) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0u, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    *created = true; DWORD written;
    bool ok = text.len <= MAXDWORD && WriteFile(file, text.data, (DWORD)text.len, &written, NULL) && written == text.len;
    if (!CloseHandle(file)) ok = false;
    return ok;
}

static gty_status profile_wait_directory(gty_termio *io, const char *path) {
    ULONGLONG deadline = GetTickCount64()+5000u;
    do {
        gty_shell_directory directory;
        gty_status status = gty_termio_directory(io,&directory);
        if (status != GTY_OK) return status;
        if (strcmp(directory.path,path) == 0) return GTY_OK;
        status = gty_termio_wait_damage(io,20u);
        if (status != GTY_OK && status != GTY_TIMEOUT) return status;
    } while (GetTickCount64() < deadline);
    return GTY_TIMEOUT;
}

suite("native launch profile ownership") {
    static gty_app app;
    static gty_app_process process;
    static gty_app_component_host host;
    static DPI_AWARENESS_CONTEXT previous_dpi;
    static gty_app_launch launch;
    static tstr reload_path, reload_text, command_text;
    static gty_owned_bytes reason;
    static component_owner_fixture component_memory;
    static wchar_t reload_file[1024];
    static bool reload_created;
    before_each() {
        app = (gty_app){0}; process = (gty_app_process){0};
        component_memory=(component_owner_fixture){0};
        app.process = &process; process.initial = &app;
        check_equal(gty_app_memory_open(&process,gty_heap_allocator()),GTY_OK);
        app.instance = GetModuleHandleW(NULL); app.show = SW_SHOWNORMAL;
        previous_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); check_not_null(previous_dpi);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(app.process),tstr_dup(CLEARTTY_PROFILES_CONFIG_PATH),GTY_CONFIG_MAX_PATH_BYTES,&app.config_path),GTY_OK); check_not_null(app.config_path.bytes.data);
        tstr option_text_2=tstr_format("\"{}\" --tab-session", CLEARTTY_PTY_CHILD_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(app.process),option_text_2,INT_MAX,&app.command),GTY_OK); check_not_null(app.command.bytes.data);
        stl_allocator config_file_allocator_1 = gty_heap_allocator();
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),app.config_path.bytes, 1, gty_app_config_reader, &config_file_allocator_1,
            &app.config, &app.config_source, &app.config_error), GTY_OK);
        app.cols = (uint32_t)app.config.surface.cols; app.rows = (uint32_t)app.config.surface.rows;
        check_equal(gty_app_setup_input(&app, NULL), GTY_OK);
        host = (gty_app_component_host){&process, gty_app_process_open, gty_app_process_close, gty_app_run};
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&process)),&host, NULL, &process.components), GTY_OK);
        check_true(KillTimer(app.window, 1u) != 0);
        check_equal(profile_wait_title(app.termio, "tab-blue"), GTY_OK);
    }
    after_each() {
        gty_owned_bytes_destroy(&reason);
        gty_app_launch_destroy(&launch); tstr_free(command_text); command_text=NULL;
        gty_app_components_destroy(process.components); process.components = NULL;
        check_null(component_memory.storage); check_equal(component_memory.bytes,(size_t)0u);
        gty_app_process_close(&process); gty_app_release_storage(&app);
        check_equal(gty_app_memory_close(&process),GTY_OK);
        if (reload_created) { check_true(DeleteFileW(reload_file) != 0); reload_created = false; }
        tstr_free(reload_path); reload_path = NULL; tstr_free(reload_text); reload_text = NULL;
        MSG message; while (PeekMessageW(&message, NULL, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
        if (previous_dpi != NULL) (void)SetThreadDpiAwarenessContext(previous_dpi); previous_dpi = NULL;
    }
    it("starts independent explicit reload attempts with fresh diagnostic ownership") {
        reload_path=tstr_format("{}/diagnostic-reload-{}.ini",CLEARTTY_TEST_DUMP_DIR,GetCurrentProcessId()); check_not_null(reload_path);
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,reload_path,-1,reload_file,1024)>0);
        gty_config_source *committed=app.config_source; gty_termio *io=app.termio; int generation=app.config.generation;
        tstr selected=tstr_dup(reload_path); check_not_null(selected); gty_owned_bytes_destroy(&app.config_path); check_equal(app_fixture_option_take(gty_app_retained_allocator(app.process),selected,GTY_CONFIG_MAX_PATH_BYTES,&app.config_path),GTY_OK);
        const char *sections[]={"bad_one","bad_two"};
        for (size_t i=0u;i<2u;++i) {
            reload_text=tstr_format("include={}\n[{}]\nx=y\n",CLEARTTY_PROFILES_CONFIG_PATH,sections[i]); check_not_null(reload_text);
            check_true(profile_write_new(reload_file,tstr_to_v(reload_text),&reload_created));
            check_equal(gty_app_reload_config(&app),GTY_INVALID_DATA);
            check_true(app.config_source==committed); check_true(app.termio==io); check_equal(app.config.generation,generation);
            check_equal(app.config_error.kind,GTY_CONFIG_ERROR_UNKNOWN_SECTION); check_equal(app.config_error.token.data,sections[i]);
            check_equal(app.config_error.line,(size_t)2u); check_not_null(app.config_error.path.data);
            check_true(DeleteFileW(reload_file)!=0); reload_created=false; tstr_free(reload_text); reload_text=NULL;
        }
        reload_text=tstr_format("include={}\n[colors]\nbackground=\"#123456\"\n",CLEARTTY_PROFILES_CONFIG_PATH); check_not_null(reload_text);
        check_true(profile_write_new(reload_file,tstr_to_v(reload_text),&reload_created));
        check_equal(gty_app_reload_config(&app),GTY_OK); check_true(app.termio==io); check_equal(app.config.generation,generation+1);
        check_equal(app.config.colors.background,UINT32_C(0x123456ff)); check_equal(app.config_error.status,GTY_OK);
        check_null(app.config_error.path.data); check_null(app.config_error.token.data); check_null(app.config_error.allocator.allocate);
        check_equal(process.control.failure,GTY_OK); /* No global failure consumption or automatic retry in this fixture. */
    }
    it("formats charged diagnostics after native runtime retirement before final memory close") {
        uint64_t component_bytes=(uint64_t)component_memory.bytes; check_greater(component_bytes,UINT64_C(0));
        const gty_app_launch *running=&app.tab_set.items[0].launch;
        const gty_owned_bytes *fields[]={&running->id,&running->command,&running->directory,&running->title};
        uint64_t launch_bytes=0u;
        for (size_t i=0u;i<sizeof(fields)/sizeof(*fields);++i)
            if (fields[i]->bytes.data!=NULL) launch_bytes+=fields[i]->bytes.len+1u;
        check_equal(process.retained_bytes,component_bytes+launch_bytes+app_fixture_option_bytes(&app));
        check_equal(app_fixture_option_take(gty_app_retained_allocator(app.process),tstr_dup("missing"),GTY_CONFIG_MAX_PATH_BYTES,&app.startup_profile),GTY_OK); check_not_null(app.startup_profile.bytes.data);
        check_equal(gty_app_initial_launch(gty_app_retained_allocator(&process),&app,&launch),GTY_INVALID_DATA);
        check_equal(app.config_error.token.data,"profile.missing");
        check_true(app.config_error.allocator.allocate==gty_app_retained_allocate);
        uint64_t option_bytes=app_fixture_option_bytes(&app);
        uint64_t report_bytes=app.config_error.path.len+app.config_error.token.len+2u;
        check_equal(process.retained_bytes,component_bytes+launch_bytes+option_bytes+report_bytes);
        check_equal(gty_app_components_stop(process.components),GTY_OK);
        check_false(process.cpu_active); check_true(process.memory_open);
        check_equal(gty_app_cpu_bytes(&process),component_bytes+option_bytes+report_bytes); check_null(app.config_source);
        check_equal(process.retained_bytes,component_bytes+option_bytes+report_bytes);
        check_equal(gty_app_memory_close(&process),GTY_INVALID_STATE);
        gty_app_bootstrap_context context={.app=&app,.process=&process};
        check_equal(gty_app_bootstrap_reason(gty_app_retained_allocator(&process),&context,GTY_INVALID_DATA,&reason),GTY_OK);
        check_true(strstr(reason.bytes.data,"Token: profile.missing")!=NULL); check_true(strstr(reason.bytes.data,app.config_path.bytes.data)!=NULL);
        check_equal(app.config_error.path.data,app.config_path.bytes.data);
        uint64_t reason_bytes=reason.bytes.len+1u;
        check_equal(gty_app_cpu_bytes(&process),component_bytes+option_bytes+report_bytes+reason_bytes);
        gty_config_diagnostic_destroy(&app.config_error);
        check_equal(gty_app_cpu_bytes(&process),component_bytes+option_bytes+reason_bytes);
        gty_owned_bytes_destroy(&reason);
        check_equal(gty_app_cpu_bytes(&process),component_bytes+option_bytes);
        gty_app_release_storage(&app);
        check_equal(gty_app_cpu_bytes(&process),component_bytes); check_equal(process.retained_bytes,component_bytes);
        check_equal(gty_app_memory_close(&process),GTY_INVALID_STATE);
        gty_app_components_destroy(process.components); process.components=NULL;
        check_equal(component_memory.bytes,(size_t)0u);
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(0)); check_equal(process.retained_bytes,UINT64_C(0));
    }
    it("honors an explicitly selected profile directory over an active OSC7 report") {
        command_text = tstr_format("\"{}\" --directory-report file:///C:/Windows",CLEARTTY_PTY_CHILD_PATH);
        check_not_null(command_text);
        check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&process),tstr_to_v(command_text),INT_MAX,&launch.command),GTY_OK);
        check_equal(gty_app_new_tab_launch(&app,&launch),GTY_OK);
        check_equal(profile_wait_title(app.termio,"directory-ready"),GTY_OK);
        gty_shell_directory report;
        check_equal(gty_session_directory(gty_app_active_session(&app),&report),GTY_OK);
        check_equal(report.path,"/C:/Windows");
        check_equal(gty_app_profiles(&app),GTY_OK);
        check_not_null(app.profile_dialog);
        check_equal(SendDlgItemMessageW(app.profile_dialog,GTY_IDC_PROFILES_LIST,LB_SETCURSEL,1u,0),1);
        check_equal(gty_app_profile_create(&app),GTY_OK);
        check_equal(profile_wait_title(app.termio,"directory-ready"),GTY_OK);
        check_true(profile_contains_directory(app.termio));
        check_true(strstr(app.tab_set.items[2].launch.directory.bytes.data,"Windows") == NULL);
    }
    it("launches an explicitly configured PowerShell hook and inherits its actual reported directory") {
        reload_path = tstr_format("{}/powershell-profile-{}.ini",CLEARTTY_TEST_DUMP_DIR,GetCurrentProcessId()); check_not_null(reload_path);
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,reload_path,-1,reload_file,1024) > 0);
        reload_text = tstr_format("include={}\n[profile.powershell]\n"
            "command='\"{}\" -NoLogo -NoProfile -NoExit -File \"{}\" -Integration \"{}\" -HistoryPath \"{}/powershell-profile-history-{}.txt\"'\n"
            "directory={}\ntitle=PowerShell integration\n",CLEARTTY_PROFILES_CONFIG_PATH,
            CLEARTTY_TEST_PWSH,CLEARTTY_POWERSHELL_FIXTURE,CLEARTTY_POWERSHELL_INTEGRATION,
            CLEARTTY_TEST_DUMP_DIR,GetCurrentProcessId(),CLEARTTY_PROFILE_DIRECTORY); check_not_null(reload_text);
        check_true(profile_write_new(reload_file,tstr_to_v(reload_text),&reload_created));
        tstr selected = tstr_from_v(tstr_to_v(reload_path)); check_not_null(selected);
        gty_owned_bytes_destroy(&app.config_path); check_equal(app_fixture_option_take(gty_app_retained_allocator(app.process),selected,GTY_CONFIG_MAX_PATH_BYTES,&app.config_path),GTY_OK);
        check_equal(gty_app_reload_config(&app),GTY_OK);
        check_equal(gty_config_profile_count(app.config_source),(size_t)3u);
        check_equal(gty_app_profile_launch(gty_app_retained_allocator(&process),&app,2u,&launch),GTY_OK);
        check_equal(gty_app_new_tab_launch(&app,&launch),GTY_OK);
        check_equal(profile_wait_title(app.termio,"pwsh-prompt-1"),GTY_OK);
        check_equal(strcmp(app.tab_set.items[1].launch.id.bytes.data,"powershell"),0);
        check_equal(gty_session_enqueue_input(gty_app_active_session(&app),
            vstr_from_cstr("Set-Location -LiteralPath C:/Windows\r")),GTY_OK);
        check_equal(profile_wait_directory(app.termio,"/C:/Windows"),GTY_OK);
        check_equal(gty_app_new_tab(&app),GTY_OK);
        check_equal(profile_wait_directory(app.termio,"/C:/Windows"),GTY_OK);
        vstr directory;
        check_equal(gty_session_launch_directory(gty_app_active_session(&app),&directory),GTY_OK);
        check_true(vstr_ieq(directory,vstr_from_cstr("C:\\Windows")));
        check_equal(strcmp(app.tab_set.items[2].launch.id.bytes.data,"powershell"),0);
    }
    it("reloads INI key sources and cursor timing through the acknowledged native renderer replacement") {
        app.services.renderers = gty_app_render_factory_bind(&profile_observed_period, &profile_observed_renderers_vtable);
        reload_path = tstr_format(CLEARTTY_TEST_DUMP_DIR "/cleartty-key-source-{}-{}.ini", GetCurrentProcessId(), GetTickCount64()); check_not_null(reload_path);
        reload_text = tstr_format("include=\"{}\"\ninclude=\"{}/configured-keys.ini\"\n[cursor]\nblink_interval_ms=73\n", app.config_path.bytes.data, CLEARTTY_PROFILE_DIRECTORY "/data");
        check_not_null(reload_text);
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reload_path, -1, reload_file, 1024) > 0);
        check_true(profile_write_new(reload_file, tstr_to_v(reload_text), &reload_created));
        gty_owned_bytes_destroy(&app.config_path); check_equal(app_fixture_option_take(gty_app_retained_allocator(app.process),tstr_dup(reload_path),GTY_CONFIG_MAX_PATH_BYTES,&app.config_path),GTY_OK); check_not_null(app.config_path.bytes.data);
        check_equal(gty_app_reload_config(&app), GTY_OK); check_equal(app.config.generation, 2);
        check_equal(app.config.cursor.blink_interval_ms, 73); check_equal(profile_observed_period, UINT32_C(73));
        check_contains(app.keybind_path.bytes.data, "profiles.keys"); check_false(app.keybinds_explicit);
        gty_action action;
        check_true(gty_keybind_table_lookup(&app.input.keys, VK_F1, 0u, &action)); check_equal(action, GTY_ACTION_NEW_TAB_PROFILE);
        check_true(DeleteFileW(reload_file) != 0); reload_created = false;
        tstr_free(reload_text); reload_text = tstr_format("include=\"{}\"\n[cursor]\nblink_interval_ms=0\n", CLEARTTY_PROFILES_CONFIG_PATH); check_not_null(reload_text);
        check_true(profile_write_new(reload_file, tstr_to_v(reload_text), &reload_created));
        check_equal(gty_app_reload_config(&app), GTY_OK); check_equal(app.config.generation, 3);
        check_equal(app.config.cursor.blink_interval_ms, 0); check_equal(profile_observed_period, UINT32_C(0));
        check_null(app.keybind_path.bytes.data); check_false(gty_keybind_table_lookup(&app.input.keys, VK_F1, 0u, &action));
        check_true(gty_keybind_table_lookup(&app.input.keys, 'S', GTY_MOD_CONTROL | GTY_MOD_SHIFT, &action));
        check_equal(action, GTY_ACTION_SAVE_SESSION);
    }
    it("opens a labelled native picker previews exact launch settings and isolates modal terminal input") {
        gty_termio *original = app.termio;
        check_equal(gty_app_search(&app), GTY_OK); HWND find = app.find_dialog; check_not_null(find);
        check_equal(gty_app_profiles(&app), GTY_OK); HWND dialog = app.profile_dialog; check_not_null(dialog);
        check_true(app.profile_gate.active); check_false(IsWindowEnabled(app.window) != 0); check_false(IsWindowEnabled(find) != 0);
        check_equal(SendDlgItemMessageW(dialog, GTY_IDC_PROFILES_LIST, LB_GETCOUNT, 0u, 0), (LRESULT)2);
        check_equal(gty_app_profiles(&app), GTY_OK); check_true(app.profile_dialog == dialog);
        check_equal(SendDlgItemMessageW(dialog, GTY_IDC_PROFILES_LIST, LB_SETCURSEL, 1u, 0), (LRESULT)1);
        (void)SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(GTY_IDC_PROFILES_LIST, LBN_SELCHANGE), 0);
        wchar_t text[1024]; check_true(GetDlgItemTextW(dialog, GTY_IDC_PROFILES_COMMAND, text, 1024) > 0);
        check_equal(wcscmp(text, L"cleartty_pty_child.exe --directory-session"), 0);
        bool handled = false;
        check_equal(gty_input_action(&app.input, GTY_ACTION_TEXT, vstr_from_cstr("never sent"), &handled), GTY_OK); check_true(handled);
        check_equal(gty_input_action(&app.input, GTY_ACTION_NEW_TAB, vstr_from_cstr(""), &handled), GTY_OK); check_true(handled);
        check_equal(app.tab_set.model.count, (size_t)1u); check_true(app.termio == original);
        (void)SendMessageW(app.window, WM_CHAR, 0xd800u, 0); check_equal(app.input.high_surrogate, (uint16_t)0u);
        check_equal(gty_app_reload_config(&app), GTY_INVALID_STATE); check_equal(gty_app_detach(&app, false), GTY_INVALID_STATE);
        (void)SendMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
        check_null(app.profile_dialog); check_false(app.profile_gate.active); check_true(IsWindowEnabled(app.window) != 0);
        check_true(IsWindowEnabled(find) != 0); check_equal(app.tab_set.model.count, (size_t)1u);
        check_equal(process.control.failure, GTY_OK);
    }
    for (unsigned pane = 0u; pane < 2u; ++pane) {
    it("creates the selected native command and directory and preserves its launch across reload split and detach pane=%u", pane) {
        gty_termio *original = app.termio;
        check_equal(gty_app_profiles(&app), GTY_OK);
        check_equal(SendDlgItemMessageW(app.profile_dialog, GTY_IDC_PROFILES_LIST, LB_SETCURSEL, 1u, 0), (LRESULT)1);
        (void)SendMessageW(app.profile_dialog, WM_COMMAND, IDOK, 0);
        check_equal(process.control.failure, GTY_OK); check_null(app.profile_dialog); check_equal(app.tab_set.model.count, (size_t)2u);
        check_equal(profile_wait_title(app.termio, "directory-ready"), GTY_OK); check_true(profile_contains_directory(app.termio));
        check_equal(strcmp(app.tab_set.items[1].launch.id.bytes.data, "cwd"), 0); check_equal(strcmp(app.tab_set.items[1].name.bytes.data, "Directory console"), 0);
        const char *identity = app.tab_set.items[1].launch.command.bytes.data;
        const gty_profile_config *catalogue; check_equal(gty_config_profile_at(app.config_source, 1u, &catalogue), GTY_OK);
        check_true(identity != catalogue->command.data);
        check_equal(gty_app_reload_config(&app), GTY_OK); check_true(app.tab_set.items[1].launch.command.bytes.data == identity);
        check_equal(gty_app_new_tab(&app), GTY_OK); check_equal(profile_wait_title(app.termio, "directory-ready"), GTY_OK);
        check_true(profile_contains_directory(app.termio)); check_true(app.tab_set.items[2].launch.command.bytes.data != identity);
        check_equal(gty_app_split(&app, true), GTY_OK); check_equal(profile_wait_title(app.termio, "directory-ready"), GTY_OK);
        check_true(profile_contains_directory(app.termio));
        const char *moved_command = app.tab_set.items[2].launch.command.bytes.data;
        check_equal(gty_app_detach(&app, pane != 0u), GTY_OK);
        gty_app *child = gty_app_surface_at(&process, 1); check_not_null(child);
        if (pane != 0u) check_true(child->tab_set.items[0].launch.command.bytes.data != moved_command);
        else check_true(child->tab_set.items[0].launch.command.bytes.data == moved_command);
        check_equal(strcmp(child->tab_set.items[0].launch.id.bytes.data, "cwd"), 0);
        check_true(gty_app_tab_termio(&app.tab_set.items[0]) == original);
        (void)SendMessageW(app.window, WM_CLOSE, 0u, 0);
        check_equal(gty_app_new_tab(child), GTY_OK); check_equal(profile_wait_title(child->termio, "directory-ready"), GTY_OK);
        check_true(profile_contains_directory(child->termio)); check_equal(process.control.failure, GTY_OK);
    }
    }
    it("keeps running launch snapshots while new selection uses a genuinely changed profile generation") {
        check_equal(gty_app_profile_launch(gty_app_retained_allocator(&process),&app,1u,&launch), GTY_OK);
        check_equal(gty_app_new_tab_launch(&app, &launch), GTY_OK);
        check_equal(profile_wait_title(app.termio, "directory-ready"), GTY_OK);
        const char *original_command = app.tab_set.items[1].launch.command.bytes.data;
        reload_path = tstr_format(CLEARTTY_TEST_DUMP_DIR "/cleartty-profiles-reload-{}-{}.ini", GetCurrentProcessId(), GetTickCount64()); check_not_null(reload_path);
        reload_text = tstr_format("include={}\n[profile.cwd]\ncommand=cleartty_pty_child.exe --tab-session\ndirectory=.\ntitle=Changed console\n", app.config_path.bytes.data); check_not_null(reload_text);
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reload_path, -1, reload_file, 1024) > 0);
        check_true(profile_write_new(reload_file, tstr_to_v(reload_text), &reload_created));
        gty_owned_bytes_destroy(&app.config_path); check_equal(app_fixture_option_take(gty_app_retained_allocator(app.process),reload_path,GTY_CONFIG_MAX_PATH_BYTES,&app.config_path),GTY_OK); reload_path = NULL;
        check_equal(gty_app_reload_config(&app), GTY_OK); check_equal(app.config.generation, 2);
        check_true(app.tab_set.items[1].launch.command.bytes.data == original_command);
        check_equal(strcmp(original_command, "cleartty_pty_child.exe --directory-session"), 0);
        check_equal(gty_app_new_tab(&app), GTY_OK); check_equal(profile_wait_title(app.termio, "directory-ready"), GTY_OK);
        check_true(profile_contains_directory(app.termio)); check_equal(strcmp(app.tab_set.items[2].name.bytes.data, "Directory console"), 0);
        check_equal(gty_app_profiles(&app), GTY_OK);
        check_equal(SendDlgItemMessageW(app.profile_dialog, GTY_IDC_PROFILES_LIST, LB_SETCURSEL, 1u, 0), (LRESULT)1);
        (void)SendMessageW(app.profile_dialog, WM_COMMAND, IDOK, 0);
        check_equal(process.control.failure, GTY_OK); check_equal(profile_wait_title(app.termio, "tab-blue"), GTY_OK);
        check_equal(strcmp(app.tab_set.items[3].name.bytes.data, "Changed console"), 0);
        check_equal(strcmp(app.tab_set.items[3].launch.command.bytes.data, "cleartty_pty_child.exe --tab-session"), 0);
    }
    it("reports an unknown explicitly selected profile with owned diagnostic identity and no launch output") {
        check_equal(app_fixture_option_take(gty_app_retained_allocator(app.process),tstr_dup("missing"),GTY_CONFIG_MAX_PATH_BYTES,&app.startup_profile),GTY_OK); check_not_null(app.startup_profile.bytes.data);
        check_equal(gty_app_initial_launch(gty_app_retained_allocator(&process),&app,&launch), GTY_INVALID_DATA); check_null(launch.command.bytes.data);
        check_equal(app.config_error.kind, GTY_CONFIG_ERROR_INVALID_VALUE);
        check_equal(strcmp(app.config_error.token.data, "profile.missing"), 0);
        check_equal(strcmp(app.config_error.path.data, app.config_path.bytes.data), 0);
    }
    it("dispatches profile creation from the palette and uses its inherited launch title for new tabs") {
        check_equal(gty_app_command_palette(&app), GTY_OK);
        check_true(SetDlgItemTextW(app.palette_dialog, GTY_IDC_PALETTE_FILTER, L"new_tab_profile") != 0);
        check_equal(app.palette_result.count, (size_t)1u);
        (void)SendMessageW(app.palette_dialog, WM_COMMAND, IDOK, 0);
        check_null(app.palette_dialog); check_not_null(app.profile_dialog);
        (void)SendMessageW(app.profile_dialog, WM_COMMAND, IDOK, 0);
        check_equal(process.control.failure, GTY_OK); check_equal(app.tab_set.model.count, (size_t)2u);
        check_equal(profile_wait_title(app.termio, "tab-blue"), GTY_OK);
        check_equal(strcmp(app.tab_set.items[1].launch.id.bytes.data, "blue"), 0); check_equal(strcmp(app.tab_set.items[1].name.bytes.data, "Blue console"), 0);
        check_equal(gty_app_new_tab(&app), GTY_OK); check_equal(strcmp(app.tab_set.items[2].launch.id.bytes.data, "blue"), 0);
        check_equal(strcmp(app.tab_set.items[2].name.bytes.data, "Blue console"), 0);
    }
    it("rejects full capacity without opening a picker or evicting any session") {
        while (app.tab_set.model.count < app.process->tabs.limit) check_equal(gty_app_new_tab(&app), GTY_OK);
        uint64_t available; check_equal(gty_app_palette_available(&app, &available), GTY_OK);
        check_equal(available & gty_action_mask(GTY_ACTION_NEW_TAB_PROFILE), UINT64_C(0));
        gty_termio *current = app.termio; check_equal(gty_app_profiles(&app), GTY_CAPACITY_EXCEEDED);
        check_null(app.profile_dialog); check_true(app.termio == current); check_equal(app.tab_set.model.count, (size_t)app.process->tabs.limit);
    }
    it("retains unpublished launch strings and current sessions on native directory rejection") {
        check_equal(gty_app_profile_launch(gty_app_retained_allocator(&process),&app,0u,&launch), GTY_OK);
        gty_owned_bytes_destroy(&launch.directory);
        check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&process),vstr_from_cstr("C:/cleartty-missing-profile-directory-20261030"),GTY_CONFIG_MAX_PATH_BYTES,&launch.directory),GTY_OK);
        const char *command = launch.command.bytes.data; gty_termio *original = app.termio;
        check_equal(gty_app_new_tab_launch(&app, &launch), GTY_DEPENDENCY_ERROR);
        check_true(launch.command.bytes.data == command); check_true(app.termio == original); check_equal(app.tab_set.model.count, (size_t)1u);
        gty_app_input_result(&app, GTY_DEPENDENCY_ERROR); check_equal(gty_app_run(&process), 1);
    }
}
