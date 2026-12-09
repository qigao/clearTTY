#define SYSTEM_THEME_HEAD "[font]\nfile=\"" CLEARTTY_PRIMARY_FONT_PATH "\"\n[app]\ntheme_light=day.ini\ntheme_dark=night.ini\nwatch_config=true\nwatch_debounce_ms=0\n"
#define SYSTEM_THEME_TAIL "[surface]\nrows=4\ncols=40\nscrollback_lines=32\nresize_wait_ms=3000\n" \
    "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n"
group("system theme integration:") {
    for (unsigned scenario = 0u; scenario < 4u; ++scenario) {
    it("selects immutable alternatives through the native resource owner scenario=%u",scenario) {
        int n = fmt(include_directory,sizeof(include_directory),CLEARTTY_TEST_DUMP_DIR "/system-theme-{}-{}-{}",GetCurrentProcessId(),GetTickCount64(),scenario);
        check_true(n > 0 && (size_t)n < sizeof(include_directory));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,include_directory,-1,include_root,1024) > 0);
        check_true(CreateDirectoryW(include_root,NULL) != 0); include_root_created = true;
        const char *names[] = {"root.ini","day.ini","night.ini"};
        const char *texts[] = {SYSTEM_THEME_HEAD SYSTEM_THEME_TAIL,
            "[colors]\nbackground=\"#e1e2e3\"\n[palette]\ncolor1=\"#a1a2a3\"\n",
            "[colors]\nbackground=\"#111213\"\n[palette]\ncolor1=\"#515253\"\n"};
        for (size_t i = 0u; i < 3u; ++i) {
            check_true(startup_path(include_directory,names[i],include_files[i]));
            check_true(startup_text(include_files[i],texts[i])); include_created[i] = true;
        }
        tstr option_text_18=tstr_format("{}/root.ini",include_directory);
        check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),option_text_18,CLEARTTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),CLEARTTY_OK); check_not_null(f.app.config_path.bytes.data);
        f.app.command_explicit = true;
        check_equal(app_configure_selected(&f.app,app_retained_allocator(&f.process),&theme_restored),CLEARTTY_OK);
        uint64_t retained=f.process.retained_bytes;
        check_greater(retained,UINT64_C(0)); check_equal(app_cpu_bytes(&f.process),retained); check_false(f.process.cpu_active);
        check_equal(f.app.config.colors.background,f.app.system_dark ? UINT32_C(0x111213ff) : UINT32_C(0xe1e2e3ff));
        f.failure = 4u;
        check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
        check_equal(f.process.retained_bytes,retained+component_memory.bytes+f.app.tab_set.items[0].launch.command.bytes.len+1u); check_greater(app_cpu_bytes(&f.process),retained);
        check_equal(startup_wait_title(f.app.termio,"strict-ready"),CLEARTTY_OK);
        /* Activation reconciliation and actual WM_SETTINGCHANGE routing query
         * the real OS. Alternative input below is supplied to the same private
         * value consumer; no OS registry modification or production test hook. */
        (void)SendMessageW(f.app.window,WM_TIMER,1u,0);
        check_equal(f.app.lifecycle.failure,CLEARTTY_OK); check_false(f.app.system_theme_pending);
        int generation = f.app.config.generation;
        bool initial_dark = f.app.system_dark;
        cleartty_config_source *source = f.app.config_source; cleartty_file_watch *watch = f.app.config_watch;
        cleartty_font *font = f.app.font; unsigned font_calls = f.fonts, renderer_calls = f.renderers;
        if (scenario == 0u) {
            check_equal(app_split(&f.app,true),CLEARTTY_OK); check_equal(app_new_tab(&f.app),CLEARTTY_OK);
            check_equal(startup_wait_title(f.app.termio,"strict-ready"),CLEARTTY_OK);
            unsigned before_fonts = f.fonts;
            check_equal(app_apply_system_theme(&f.app,!initial_dark),CLEARTTY_OK);
            check_equal(f.fonts,before_fonts); /* Retained assets, no factory reread. */
            check_true(f.app.system_dark != initial_dark); check_equal(f.app.config.generation,generation+1);
            check_true(f.app.config_source == source); check_true(f.app.config_watch == watch);
            uint32_t expected = !initial_dark ? UINT32_C(0x111213ff) : UINT32_C(0xe1e2e3ff);
            for (size_t tab = 0u; tab < f.app.tab_set.model.count; ++tab)
                for (size_t pane = 0u; pane < CLEARTTY_SPLIT_MAX_PANES; ++pane) if (f.app.tab_set.items[tab].owners[pane] != NULL) {
                    cleartty_termio *io = cleartty_session_io(f.app.tab_set.items[tab].owners[pane]);
                    uint32_t rows, cols; size_t copied;
                    check_equal(cleartty_termio_dimensions(io,&rows,&cols),CLEARTTY_OK);
                    check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&theme_snapshot,rows,cols),CLEARTTY_OK);
                    check_equal(cleartty_termio_sync_render_state(io,&theme_snapshot,&copied),CLEARTTY_OK);
                    check_equal(theme_snapshot.background_color,expected); cleartty_render_state_destroy(&theme_snapshot);
                }
            unsigned calls = f.fonts;
            check_equal(app_apply_system_theme(&f.app,!initial_dark),CLEARTTY_OK); check_equal(f.fonts,calls);
            /* Current disk edits are irrelevant to an OS event. */
            check_true(startup_text(include_files[1],"[colors]\nbackground=bad\n"));
            check_equal(app_apply_system_theme(&f.app,initial_dark),CLEARTTY_OK);
            check_equal(f.app.config.generation,generation+2); check_true(f.app.config_source == source);
            check_true(startup_text(include_files[1],texts[1]));
            check_equal(app_reload_config(&f.app),CLEARTTY_OK); check_equal(f.app.config.generation,generation+3);
        } else if (scenario == 1u) {
            (void)SendMessageW(f.app.window,WM_SETTINGCHANGE,0u,0);
            check_true(f.app.system_theme_pending);
            f.app.input.composing = true;
            /* Exercise the theme gate without pretending the hidden fixture
             * owns a live OS composition/caret for unrelated timer services. */
            check_equal(app_system_theme_tick(&f.app),CLEARTTY_OK);
            check_true(f.app.system_theme_pending); check_equal(f.app.config.generation,generation);
            f.app.input.composing = false;
            (void)ShowWindow(f.app.window,SW_MINIMIZE); check_true(IsIconic(f.app.window) != 0);
            (void)SendMessageW(f.app.window,WM_TIMER,1u,0); check_true(f.app.system_theme_pending);
            (void)ShowWindow(f.app.window,SW_RESTORE);
            (void)SendMessageW(f.app.window,WM_TIMER,1u,0);
            check_false(f.app.system_theme_pending); check_equal(f.app.config.generation,generation);
            check_equal(f.fonts,font_calls); check_equal(f.renderers,renderer_calls);
        } else if (scenario == 2u) {
            uint64_t budget, after; check_equal(cleartty_gpu_budget_usage(&f.process.gpu_budget,&budget),CLEARTTY_OK);
            cleartty_config previous = f.app.config;
            f.failure = 1u;
            check_equal(app_apply_system_theme(&f.app,!initial_dark),CLEARTTY_OUT_OF_MEMORY);
            check_equal(&f.app.config,&previous,sizeof(previous)); check_true(f.app.font == font);
            check_true(f.app.config_source == source); check_true(f.app.config_watch == watch);
            check_equal(f.app.system_dark,initial_dark); check_false(f.app.config_reloading);
            check_equal(cleartty_gpu_budget_usage(&f.process.gpu_budget,&after),CLEARTTY_OK);
            check_equal(after,budget); f.failure = 4u;
        } else {
            check_equal(workspace_fixture_capture(cleartty_heap_allocator(),&f.app,&theme_workspace),CLEARTTY_OK);
            check_equal(cleartty_workspace_encode(cleartty_heap_allocator(),theme_workspace,&theme_encoded),CLEARTTY_OK);
            check_true(startup_text(include_files[2],"[colors]\nbackground=bad\n"));
            check_equal(cleartty_workspace_decode(cleartty_heap_allocator(),theme_encoded.bytes,&theme_restored),CLEARTTY_OK);
            cleartty_config restored = theme_restored->windows[0].config;
            bool dark;
            check_equal(app_resolve_theme(&restored,theme_restored->windows[0].source,&dark),CLEARTTY_OK);
            check_equal(restored.colors.background,dark ? UINT32_C(0x111213ff) : UINT32_C(0xe1e2e3ff));
            check_equal(app_reload_config(&f.app),CLEARTTY_INVALID_DATA);
            check_true(f.app.config_source == source); check_true(f.app.config_watch == watch);
            check_equal(f.app.config.generation,generation);
        }
        check_equal(f.app.lifecycle.failure,CLEARTTY_OK);
    }
    }
}
#undef SYSTEM_THEME_HEAD
#undef SYSTEM_THEME_TAIL
