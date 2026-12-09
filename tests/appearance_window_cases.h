group("window appearance integration:") {
    for (unsigned scenario = 0u; scenario < 7u; ++scenario) {
    it("owns native appearance startup and live publication scenario=%u",scenario) {
        int n = fmt(include_directory,sizeof(include_directory),CLEARTTY_TEST_DUMP_DIR "/appearance-{}-{}-{}",GetCurrentProcessId(),GetTickCount64(),scenario);
        check_true(n > 0 && (size_t)n < sizeof(include_directory));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,include_directory,-1,include_root,1024) > 0);
        check_true(CreateDirectoryW(include_root,NULL) != 0); include_root_created = true;
        check_true(startup_path(include_directory,"root.ini",include_files[0]));
        const char *initial = scenario == 0u ? APPEARANCE_CLEAR : scenario == 4u ? APPEARANCE_BLUR : APPEARANCE_OPAQUE;
        check_true(startup_text(include_files[0],initial)); include_created[0] = true;
        tstr option_text_11=tstr_format("{}/root.ini",include_directory);
        check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),option_text_11,CLEARTTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),CLEARTTY_OK); check_not_null(f.app.config_path.bytes.data);
        stl_allocator reader = cleartty_heap_allocator();
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),f.app.config_path.bytes,1,app_config_reader,&reader,
            &f.app.config,&f.app.config_source,&f.app.config_error),CLEARTTY_OK);
        check_equal(app_setup_input(&f.app,NULL),CLEARTTY_OK); f.failure = 4u;
        check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
        check_equal(startup_wait_title(f.app.termio,"strict-ready"),CLEARTTY_OK);
        cleartty_termio *io = f.app.termio; cleartty_render_thread *worker = f.app.render_thread;
        RECT client; POINT origin = {0};
        check_true(GetClientRect(f.app.window,&client) != 0); check_true(ClientToScreen(f.app.window,&origin) != 0);
        appearance_probe = (startup_appearance_probe){.app=&f.app};
        if (scenario == 0u) {
            check_false(f.app.native_decorations); check_equal(f.app.native_backdrop,WIN32_BACKDROP_TRANSPARENT);
            check_within(f.observed_transparency,.35f,.00001f);
            DWORD style = (DWORD)GetWindowLongPtrW(f.app.window,GWL_STYLE);
            check_equal(style&WS_CAPTION,(DWORD)0u); check_not_equal(style&WS_THICKFRAME,(DWORD)0u);
            RECT outer; check_true(GetWindowRect(f.app.window,&outer) != 0);
            check_equal(client.right,outer.right-outer.left-GetSystemMetricsForDpi(SM_CXVSCROLL,GetDpiForWindow(f.app.window)));
            check_equal(client.bottom,outer.bottom-outer.top);
            check_equal(SendMessageW(f.app.window,WM_NCHITTEST,0u,MAKELPARAM(outer.left+1,outer.top+1)),(LRESULT)HTTOPLEFT);
            HMENU menu = GetSystemMenu(f.app.window,FALSE); check_not_null(menu);
            check_not_equal(GetMenuState(menu,SC_MOVE,MF_BYCOMMAND),(UINT)-1);
            check_not_equal(GetMenuState(menu,SC_SIZE,MF_BYCOMMAND),(UINT)-1);
            check_not_equal(GetMenuState(menu,SC_CLOSE,MF_BYCOMMAND),(UINT)-1);
            check_true(SetWindowSubclass(f.app.window,startup_appearance_reentry,51u,(DWORD_PTR)&appearance_probe) != 0);
            check_true(GetKeyboardState(saved_keyboard) != 0); keyboard_saved = true;
            BYTE state[256] = {0}; state[VK_MENU] = 0x80u; check_true(SetKeyboardState(state) != 0);
            (void)SendMessageW(f.app.window,WM_SYSKEYDOWN,VK_SPACE,(LPARAM)(1ul<<29));
            check_equal(appearance_probe.menus,1u);
            check_true(PostMessageW(f.app.window,WM_SYSKEYDOWN,VK_SPACE,(LPARAM)(1ul|(1ul<<29))) != 0);
            check_equal(startup_keyboard_drain(&f.process),CLEARTTY_OK);
            check_equal(appearance_probe.menus,2u);
        } else if (scenario == 2u) {
            cleartty_config_source *source = f.app.config_source; cleartty_font *font = f.app.font;
            uint64_t gpu; check_equal(cleartty_gpu_budget_usage(&f.process.gpu_budget,&gpu),CLEARTTY_OK);
            check_true(startup_text(include_files[0],APPEARANCE_CLEAR)); f.failure = 1u;
            check_equal(app_reload_config(&f.app),CLEARTTY_OUT_OF_MEMORY);
            check_equal(f.app.config.generation,1); check_true(f.app.config_source == source); check_true(f.app.font == font);
            check_true(f.app.native_decorations); check_equal(f.app.native_backdrop,WIN32_BACKDROP_OPAQUE);
            uint64_t now; check_equal(cleartty_gpu_budget_usage(&f.process.gpu_budget,&now),CLEARTTY_OK); check_equal(now,gpu);
        } else if (scenario == 4u) {
            check_equal(f.app.native_backdrop,WIN32_BACKDROP_ACRYLIC);
            enum DWM_SYSTEMBACKDROP_TYPE value;
            check_true(SUCCEEDED(DwmGetWindowAttribute(f.app.window,DWMWA_SYSTEMBACKDROP_TYPE,&value,sizeof(value))));
            check_equal((int)value,(int)DWMSBT_TRANSIENTWINDOW);
            (void)SendMessageW(f.app.window,WM_ENTERSIZEMOVE,0u,0);
            (void)SendMessageW(f.app.window,WM_DWMCOMPOSITIONCHANGED,0u,0);
            check_true(f.app.backdrop_pending); check_equal(app_backdrop_tick(&f.app),CLEARTTY_OK);
            check_true(f.app.backdrop_pending); check_equal(app_reload_config(&f.app),CLEARTTY_INVALID_STATE);
            (void)SendMessageW(f.app.window,WM_EXITSIZEMOVE,0u,0);
            check_equal(app_backdrop_tick(&f.app),CLEARTTY_OK); check_equal(f.app.config.generation,1);
            check_true(startup_text(include_files[0],APPEARANCE_OPAQUE));
            check_equal(app_reload_config(&f.app),CLEARTTY_OK);
            check_equal(f.app.native_backdrop,WIN32_BACKDROP_OPAQUE);
            check_true(SUCCEEDED(DwmGetWindowAttribute(f.app.window,DWMWA_SYSTEMBACKDROP_TYPE,&value,sizeof(value))));
            check_equal((int)value,(int)DWMSBT_NONE);
        } else {
            if (scenario == 3u) { (void)ShowWindow(f.app.window,SW_MAXIMIZE); check_true(IsZoomed(f.app.window) != 0); }
            if (scenario >= 5u) {
                appearance_probe.action = scenario == 5u ? 1u : 2u;
                check_true(GetWindowRect(f.app.window,&appearance_probe.latest) != 0);
                check_true(SetWindowSubclass(f.app.window,startup_appearance_reentry,51u,(DWORD_PTR)&appearance_probe) != 0);
            }
            check_true(startup_text(include_files[0],APPEARANCE_CLEAR));
            cleartty_status status = app_reload_config(&f.app);
            if (scenario == 6u) {
                check_equal(status,CLEARTTY_CLOSED); check_true(appearance_probe.fired); check_true(appearance_probe.guarded);
                check_null(f.app.window); check_null(f.app.render_thread); check_null(f.app.font);
            } else {
                check_equal(status,CLEARTTY_OK); check_equal(f.app.config.generation,2);
                check_false(f.app.native_decorations); check_equal(f.app.native_backdrop,WIN32_BACKDROP_TRANSPARENT);
                check_within(f.observed_transparency,.35f,.00001f);
                if (scenario == 1u) {
                    RECT next; POINT anchor = {0}; check_true(GetClientRect(f.app.window,&next) != 0);
                    check_true(ClientToScreen(f.app.window,&anchor) != 0);
                    check_equal(next.right,client.right); check_equal(next.bottom,client.bottom);
                    check_equal(anchor.x,origin.x); check_equal(anchor.y,origin.y);
                } else if (scenario == 3u) {
                    RECT work,next; POINT anchor = {0}; check_equal(app_frame_work(f.app.window,&work),CLEARTTY_OK);
                    check_true(GetClientRect(f.app.window,&next) != 0); check_true(ClientToScreen(f.app.window,&anchor) != 0);
                    check_equal(anchor.x,work.left); check_equal(anchor.y,work.top);
                    check_equal(next.bottom,work.bottom-work.top);
                    check_equal(next.right,work.right-work.left-GetSystemMetricsForDpi(SM_CXVSCROLL,GetDpiForWindow(f.app.window)));
                } else if (scenario == 5u) {
                    check_true(appearance_probe.fired); check_true(appearance_probe.guarded);
                    check_equal(f.app.appearance_dpi,(UINT)0u); check_equal(f.observed_font_generation,2);
                    check_equal(f.observed_pixels,(uint32_t)20u);
                    RECT next; check_true(GetWindowRect(f.app.window,&next) != 0);
                    check_equal(next.left,appearance_probe.latest.left); check_equal(next.top,appearance_probe.latest.top);
                    check_equal(next.right,appearance_probe.latest.right); check_equal(next.bottom,appearance_probe.latest.bottom);
                }
                check_true(startup_text(include_files[0],APPEARANCE_OPAQUE));
                check_equal(app_reload_config(&f.app),CLEARTTY_OK);
                check_true(f.app.native_decorations); check_equal(f.app.native_backdrop,WIN32_BACKDROP_OPAQUE);
                check_equal(f.observed_transparency,0.f);
                if (scenario == 3u) { (void)ShowWindow(f.app.window,SW_RESTORE); check_false(IsZoomed(f.app.window) != 0); }
            }
        }
        if (scenario != 6u) { check_true(f.app.termio == io); check_true(f.app.render_thread == worker); }
        check_false(f.app.applying_appearance); check_false(f.app.config_reloading);
    }
    }
}
