group("quick-terminal window integration:") {
    for (unsigned scenario = 0u; scenario < 9u; ++scenario) {
    it("routes process hotkeys through visibility and native lifetime scenario=%u",scenario) {
        int n = fmt(include_directory,sizeof(include_directory),CLEARTTY_TEST_DUMP_DIR "/quick-{}-{}-{}",GetCurrentProcessId(),GetTickCount64(),scenario);
        check_true(n > 0 && (size_t)n < sizeof(include_directory));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,include_directory,-1,include_root,1024) > 0);
        check_true(CreateDirectoryW(include_root,NULL) != 0); include_root_created = true;
        check_true(startup_path(include_directory,"root.ini",include_files[0]));
        check_true(startup_text(include_files[0],QUICK_ROOT)); include_created[0] = true;
        check_equal(startup_tab_command(&f),CLEARTTY_OK);
        tstr option_text_17=tstr_format("{}/root.ini",include_directory);
        check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),option_text_17,CLEARTTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),CLEARTTY_OK); check_not_null(f.app.config_path.bytes.data);
        stl_allocator reader = cleartty_heap_allocator();
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),f.app.config_path.bytes,1,app_config_reader,&reader,
            &f.app.config,&f.app.config_source,&f.app.config_error),CLEARTTY_OK);
        check_equal(app_setup_input(&f.app,NULL),CLEARTTY_OK);
        quick_trace.enabled = scenario == 6u;
        if (scenario == 2u) {
            win32_hotkey held[WIN32_HOTKEY_COUNT] = {{VK_F9,MOD_CONTROL|MOD_ALT|MOD_SHIFT}};
            check_equal(win32_hotkeys_open(&quick_blocker,held),CLEARTTY_OK);
            check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_DEPENDENCY_ERROR);
            check_null(f.app.window); check_null(f.process.hotkeys.window); check_equal(f.process.hotkeys.mask,0u);
            check_not_equal(f.process.hotkeys.error,(DWORD)0u); check_true(IsWindow(quick_blocker.window) != 0);
            check_equal(f.process.threads.used,UINT64_C(0));
            check_true(f.process.quick_start_failed);
            check_equal(app_bootstrap_reason(app_retained_allocator(&f.process),&bootstrap_context,CLEARTTY_DEPENDENCY_ERROR,&binding_name),CLEARTTY_OK);
            check_contains(binding_name.bytes.data,"Global quick-terminal hotkey setup failed");
            check_contains(binding_name.bytes.data,"quick_terminal"); check_contains(binding_name.bytes.data,"Windows hotkey error");
        } else {
            check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
            check_equal(startup_wait_title(f.app.termio,"tab-blue"),CLEARTTY_OK);
            HWND receiver = f.process.hotkeys.window; check_not_null(receiver); check_equal(f.process.hotkeys.mask,7u);
            check_true(app_quick_same(f.process.quick_target,f.app.registry_token));
            cleartty_termio *io = f.app.termio; cleartty_render_thread *worker = f.app.render_thread;
            if (scenario == 0u) {
                check_equal(startup_quick_dispatch(&f.process,CLEARTTY_QUICK_SHOW),CLEARTTY_OK);
                check_true(IsWindowVisible(f.app.window) != 0);
                check_true(f.process.quick_result == APP_QUICK_ACTIVE || f.process.quick_result == APP_QUICK_INACTIVE);
                if (f.process.quick_result == APP_QUICK_ACTIVE) check_true(GetFocus() == f.app.window);
                else { wchar_t title[192]; check_greater(GetWindowTextW(f.app.window,title,192),0); check_not_null(wcsstr(title,L"activation denied")); }
                check_equal(startup_quick_dispatch(&f.process,CLEARTTY_QUICK_HIDE),CLEARTTY_OK); check_false(IsWindowVisible(f.app.window) != 0);
                check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"g",1u),CLEARTTY_OK);
                check_equal(startup_wait_title(io,"tab-green"),CLEARTTY_OK);
                check_equal(startup_quick_dispatch(&f.process,CLEARTTY_QUICK_TOGGLE),CLEARTTY_OK); check_true(IsWindowVisible(f.app.window) != 0);
            } else if (scenario == 1u) {
                (void)SendMessageW(f.app.window,WM_ENTERSIZEMOVE,0u,0);
                win32_hotkey show = f.process.quick_keys[CLEARTTY_QUICK_SHOW];
                (void)SendMessageW(receiver,WM_HOTKEY,CLEARTTY_QUICK_SHOW,MAKELPARAM(show.modifiers,show.key));
                check_equal(f.process.control.failure,CLEARTTY_OK); check_true(f.process.quick_pending);
                check_true(f.process.quick_visible); check_false(IsWindowVisible(f.app.window) != 0);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_TOGGLE),CLEARTTY_OK); check_false(f.process.quick_visible);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_TOGGLE),CLEARTTY_OK); check_true(f.process.quick_visible);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_HIDE),CLEARTTY_OK); check_false(f.process.quick_visible);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_SHOW),CLEARTTY_OK);
                (void)SendMessageW(f.app.window,WM_EXITSIZEMOVE,0u,0);
                (void)SendMessageW(f.app.window,WM_TIMER,1u,0);
                check_false(f.process.quick_pending); check_true(IsWindowVisible(f.app.window) != 0);
                (void)SendMessageW(f.app.window,WM_ENTERMENULOOP,0u,0);
                check_false(app_config_eligible(&f.app)); check_equal(app_reload_config(&f.app),CLEARTTY_INVALID_STATE);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_HIDE),CLEARTTY_OK); check_true(f.process.quick_pending);
                (void)SendMessageW(f.app.window,WM_EXITMENULOOP,0u,0);
                check_equal(app_quick_tick(&f.process),CLEARTTY_OK); check_false(IsWindowVisible(f.app.window) != 0);
            } else if (scenario == 3u) {
                quick_probe = (startup_quick_probe){0};
                check_true(SetWindowSubclass(f.app.window,startup_quick_close,69u,(DWORD_PTR)&quick_probe) != 0);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_SHOW),CLEARTTY_CLOSED);
                check_true(quick_probe.closed); check_true(quick_probe.guarded);
                check_null(f.app.window); check_null(f.app.font); check_null(f.app.render_thread);
                check_false(f.process.quick_executing); check_false(f.process.quick_pending);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_SHOW),CLEARTTY_OK);
            } else if (scenario == 4u) {
                (void)ShowWindow(f.app.window,SW_MAXIMIZE); check_true(IsZoomed(f.app.window) != 0);
                RECT before,after; check_true(GetWindowRect(f.app.window,&before) != 0);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_HIDE),CLEARTTY_OK); check_false(IsWindowVisible(f.app.window) != 0);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_SHOW),CLEARTTY_OK); check_true(IsZoomed(f.app.window) != 0);
                check_true(GetWindowRect(f.app.window,&after) != 0);
                check_equal(before.left,after.left); check_equal(before.top,after.top); check_equal(before.right,after.right); check_equal(before.bottom,after.bottom);
                (void)ShowWindow(f.app.window,SW_MINIMIZE); check_true(IsIconic(f.app.window) != 0);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_TOGGLE),CLEARTTY_OK); check_false(IsIconic(f.app.window) != 0);
            } else if (scenario == 5u) {
                cleartty_config_source *source = f.app.config_source;
                check_true(startup_text(include_files[0],QUICK_ROOT "hide_key=none\n"));
                check_equal(app_reload_config(&f.app),CLEARTTY_INVALID_STATE);
                check_true(f.app.config_source == source); check_equal(f.app.config.generation,1);
                check_true(f.process.hotkeys.window == receiver); check_equal(f.process.hotkeys.mask,7u);
            } else if (scenario == 8u) {
                /* Own native shapes explicitly; these are resource tests, not
                 * fabricated focus events or keyboard/foreground input. */
                check_true(CreateCaret(f.app.window,NULL,1,1) != 0);
                GUITHREADINFO gui = {0}; gui.cbSize = sizeof(gui);
                check_true(GetGUIThreadInfo(GetCurrentThreadId(),&gui) != 0); check_true(gui.hwndCaret == f.app.window);
                check_equal(app_release_caret(f.app.window),CLEARTTY_OK);
                check_true(GetGUIThreadInfo(GetCurrentThreadId(),&gui) != 0); check_null(gui.hwndCaret);
                check_equal(app_release_caret(f.app.window),CLEARTTY_OK);
                check_equal(app_new_tab(&f.app),CLEARTTY_OK); check_equal(app_detach(&f.app,false),CLEARTTY_OK);
                win32_app *child = app_surface_at(&f.process,1u); check_not_null(child);
                check_true(CreateCaret(child->window,NULL,1,1) != 0);
                check_equal(app_release_caret(f.app.window),CLEARTTY_OK);
                check_true(GetGUIThreadInfo(GetCurrentThreadId(),&gui) != 0); check_true(gui.hwndCaret == child->window);
                check_equal(app_release_caret(child->window),CLEARTTY_OK);
                check_true(GetGUIThreadInfo(GetCurrentThreadId(),&gui) != 0); check_null(gui.hwndCaret);
                check_equal(f.process.control.failure,CLEARTTY_OK);
            } else if (scenario == 7u) {
                cleartty_process_record_error(&f.process.control,CLEARTTY_INVALID_DATA);
                win32_hotkey show = f.process.quick_keys[CLEARTTY_QUICK_SHOW];
                (void)SendMessageW(receiver,WM_HOTKEY,CLEARTTY_QUICK_SHOW,MAKELPARAM(show.modifiers,show.key));
                check_false(IsWindowVisible(f.app.window) != 0); check_false(f.process.quick_pending);
                check_equal(f.process.quick_result,APP_QUICK_NONE);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_SHOW),CLEARTTY_INVALID_DATA);
            } else if (scenario == 6u) {
                check_equal(app_new_tab(&f.app),CLEARTTY_OK); check_equal(app_detach(&f.app,false),CLEARTTY_OK);
                check_equal(f.process.control.failure,CLEARTTY_OK);
                win32_app *child = app_surface_at(&f.process,1u); check_not_null(child);
                cleartty_window_token retired = f.app.registry_token;
                /* Select a hidden target as controller state; a fabricated
                 * WM_ACTIVATE would make DefWindowProc focus a hidden HWND. */
                f.process.quick_target = f.app.registry_token;
                (void)SendMessageW(f.app.window,WM_ENTERSIZEMOVE,0u,0);
                check_equal(app_quick_request(&f.process,CLEARTTY_QUICK_HIDE),CLEARTTY_OK); check_true(f.process.quick_pending);
                (void)SendMessageW(f.app.window,WM_CLOSE,0u,0);
                info("quick retire: process=%d root=%d child=%d",f.process.control.failure,f.app.lifecycle.failure,child->lifecycle.failure);
                check_equal(f.process.control.failure,CLEARTTY_OK);
                check_false(f.process.quick_pending); check_true(app_quick_same(f.process.quick_target,child->registry_token));
                check_true(f.process.hotkeys.window == receiver); check_equal(f.process.hotkeys.mask,7u);
                check_equal(cleartty_process_collect(&f.process.control,app_process_bind(&f.process),f.process.window_capacity),CLEARTTY_OK);
                check_equal(app_new_tab(child),CLEARTTY_OK); check_equal(f.process.control.failure,CLEARTTY_OK);
                check_equal(app_detach(child,false),CLEARTTY_OK);
                win32_app *reused = app_surface_at(&f.process,0u); check_not_null(reused);
                info("quick second detach: process=%d child=%d reused=%d native-msg=%u native-id=%llu native-status=%d last-error=%lu caret-before=%p focus-before=%p window=%p key-failed=%d gui-ok=%d",
                    f.process.control.failure,child->lifecycle.failure,reused->lifecycle.failure,quick_trace.message,
                    (unsigned long long)quick_trace.window_id,quick_trace.status,(unsigned long)quick_trace.error,
                    (void *)quick_trace.caret_before,(void *)quick_trace.focus_before,(void *)quick_trace.window,quick_trace.keyboard_failed,quick_trace.gui_ok);
                check_equal(f.process.control.failure,CLEARTTY_OK);
                check_not_equal(reused->registry_token.id,retired.id);
                win32_app *untouched = child;
                check_equal(app_quick_resolve(&f.process,retired,&untouched),CLEARTTY_INVALID_STATE); check_true(untouched == child);
                f.process.quick_target = child->registry_token;
                info("quick reused: process=%d child=%d reused=%d focus=%p child=%p reused=%p",f.process.control.failure,
                    child->lifecycle.failure,reused->lifecycle.failure,(void *)GetFocus(),(void *)child->window,(void *)reused->window);
                check_equal(startup_quick_dispatch(&f.process,CLEARTTY_QUICK_HIDE),CLEARTTY_OK); check_false(IsWindowVisible(child->window) != 0);
                check_true(app_quick_same(f.process.quick_target,child->registry_token));
                check_equal(startup_quick_dispatch(&f.process,CLEARTTY_QUICK_SHOW),CLEARTTY_OK); check_true(IsWindowVisible(child->window) != 0);
            }
            if (scenario != 3u && scenario != 6u) { check_true(f.app.termio == io); check_true(f.app.render_thread == worker); }
        }
    }
    }
}
