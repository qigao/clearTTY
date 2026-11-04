#define GTY_WATCH_HEAD "[font]\nfile=\"" CLEARTTY_PRIMARY_FONT_PATH "\"\n[app]\nwatch_config=true\nwatch_debounce_ms=0\nwatch_directories_max=128\ntheme=theme.ini\nkeybinds=keys.ini\n"
#define GTY_WATCH_TAIL "[surface]\nrows=4\ncols=40\nscrollback_lines=32\nresize_wait_ms=3000\n" \
    "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n" \
    "[profile.watch]\ncommand=cmd.exe /d\ndirectory=.\ntitle=Watch\n"
group("configuration watch integration:") {
    for (unsigned scenario = 0u; scenario < 10u; ++scenario) {
    it("uses the actual GUI reload owner for native dependency events scenario=%u",scenario) {
        int n = fmt(include_directory,sizeof(include_directory),CLEARTTY_TEST_DUMP_DIR "/auto-watch-{}-{}-{}",GetCurrentProcessId(),GetTickCount64(),scenario);
        check_true(n > 0 && (size_t)n < sizeof(include_directory));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,include_directory,-1,include_root,1024) > 0);
        check_true(CreateDirectoryW(include_root,NULL) != 0); include_root_created = true;
        const char *names[] = {"root.ini","extra.ini","theme.ini","keys.ini","next.ini","other.txt"};
        const char *texts[] = {GTY_WATCH_HEAD "include=extra.ini\n" GTY_WATCH_TAIL,
            "[font]\nsize_pt=12\n","[colors]\nbackground=\"#112233\"\n","F8=reload_config\n","[font]\nsize_pt=16\n","unrelated"};
        for (size_t i = 0u; i < 6u; ++i) {
            check_true(startup_path(include_directory,names[i],include_files[i]));
            check_true(startup_text(include_files[i],texts[i])); include_created[i] = true;
        }
        if (scenario == 5u || scenario == 9u) check_true(startup_text(include_files[0],GTY_WATCH_HEAD "watch_debounce_ms=1000\ninclude=extra.ini\n" GTY_WATCH_TAIL));
        tstr option_text_20=tstr_format("{}/root.ini",include_directory);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_20,GTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),GTY_OK); check_not_null(f.app.config_path.bytes.data);
        stl_allocator reader = gty_heap_allocator();
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),f.app.config_path.bytes,1,gty_app_config_reader,&reader,
            &f.app.config,&f.app.config_source,&f.app.config_error),GTY_OK);
        check_equal(gty_app_key_path(&f.app,&f.app.config,f.app.config_source,&f.app.keybind_path),GTY_OK);
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK); f.failure = 4u;
        if (scenario == 3u || scenario == 4u) {
            f.app.config_from_snapshot = scenario == 3u;
            check_true(startup_text(include_files[2],"[colors]\nbackground=\"#223344\"\n"));
            check_true(startup_text(include_files[3],"F9=reload_config\n"));
        }
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(startup_wait_title(f.app.termio,"strict-ready"),GTY_OK);
        check_not_null(f.app.config_watch); check_null(f.app.watch_candidate);
        gty_action action;
        if (scenario == 0u) {
            check_true(startup_text(include_files[2],"[colors]\nbackground=\"#223344\"\n"));
            check_equal(startup_watch_generation(&f.app,2),GTY_OK);
            check_equal(f.app.config.colors.background,UINT32_C(0x223344ff));
            check_true(startup_text(include_files[1],"[font]\nsize_pt=14\n"));
            check_equal(startup_watch_generation(&f.app,3),GTY_OK); check_equal(f.app.config.font.size_pt,14.0f);
            check_true(startup_text(include_files[3],"F9=reload_config\n"));
            check_equal(startup_watch_generation(&f.app,4),GTY_OK);
            check_true(gty_keybind_table_lookup(&f.app.input.keys,VK_F9,0u,&action)); check_equal(action,GTY_ACTION_RELOAD_CONFIG);
            check_false(gty_keybind_table_lookup(&f.app.input.keys,VK_F8,0u,&action));
            check_true(startup_text(include_files[0],GTY_WATCH_HEAD "include=next.ini\n" GTY_WATCH_TAIL));
            check_equal(startup_watch_generation(&f.app,5),GTY_OK); check_equal(f.app.config.font.size_pt,16.0f);
            check_true(startup_text(include_files[1],"[font]\nsize_pt=24\n"));
            check_true(startup_text(include_files[5],"unrelated change"));
            check_equal(startup_watch_quiet(&f.app,5),GTY_OK);
            uint64_t before_gpu; check_equal(gty_gpu_budget_usage(&f.process.gpu_budget,&before_gpu),GTY_OK);
            check_true(startup_text(include_files[4],"[font]\nsize_pt=12\n"));
            gty_status update = startup_watch_generation(&f.app,6);
            if (update != GTY_OK) {
                uint64_t after_gpu; check_equal(gty_gpu_budget_usage(&f.process.gpu_budget,&after_gpu),GTY_OK);
                info("watch resize status=%d font=%d renderer=%d fonts=%u renderers=%u pixels=%u worker=%d grid=%ux%u gpu=%llu->%llu limit=%llu",
                    (int)update,(int)f.last_font_status,(int)f.last_renderer_status,f.fonts,f.renderers,f.observed_pixels,
                    (int)gty_render_thread_last_status(f.app.render_thread),f.app.cols,f.app.rows,
                    (unsigned long long)before_gpu,(unsigned long long)after_gpu,(unsigned long long)f.process.gpu_budget.limit);
            }
            check_equal(update,GTY_OK); check_equal(f.app.config.font.size_pt,12.0f);
            check_true(startup_text(include_files[0],GTY_WATCH_HEAD "watch_config=false\ninclude=next.ini\n" GTY_WATCH_TAIL));
            check_equal(startup_watch_generation(&f.app,7),GTY_OK); check_null(f.app.config_watch);
            check_true(startup_text(include_files[4],"invalid while explicitly disabled"));
            check_equal(startup_watch_quiet(&f.app,7),GTY_OK);
            check_true(startup_text(include_files[4],"[font]\nsize_pt=12\n"));
            check_true(startup_text(include_files[0],GTY_WATCH_HEAD "include=next.ini\n" GTY_WATCH_TAIL));
            check_equal(gty_app_reload_config(&f.app),GTY_OK); check_equal(f.app.config.generation,8);
            check_not_null(f.app.config_watch);
            check_true(startup_text(include_files[2],"[colors]\nbackground=\"#445566\"\n"));
            check_equal(startup_watch_generation(&f.app,9),GTY_OK);
            check_equal(f.app.config.colors.background,UINT32_C(0x445566ff));
        } else if (scenario == 1u) {
            check_equal(gty_app_profiles(&f.app),GTY_OK); check_not_null(f.app.profile_dialog);
            check_true(startup_text(include_files[1],"[renderer]\natlas_size=0\n"));
            check_equal(startup_watch_quiet(&f.app,1),GTY_OK); check_true(f.app.watch_state.pending);
            (void)SendMessageW(f.app.profile_dialog,WM_COMMAND,IDCANCEL,0); check_null(f.app.profile_dialog);
            check_equal(startup_watch_generation(&f.app,2),GTY_INVALID_DATA);
            check_equal(f.app.config.generation,1); check_equal(f.app.lifecycle.failure,GTY_INVALID_DATA);
        } else if (scenario == 2u) {
            check_true(DeleteFileW(include_files[2]) != 0); include_created[2] = false;
            check_equal(startup_watch_generation(&f.app,2),GTY_IO_ERROR);
            check_equal(f.app.config.generation,1); check_equal(f.app.lifecycle.failure,GTY_IO_ERROR);
        } else if (scenario == 5u) {
            HANDLE file = CreateFileW(include_files[1],GENERIC_WRITE,0u,NULL,TRUNCATE_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
            check_true(file != INVALID_HANDLE_VALUE); watch_write_lock = file;
            static const char edited[] = "[font]\nsize_pt=14\n";
            DWORD written; check_true(WriteFile(file,edited,(DWORD)(sizeof(edited)-1u),&written,NULL) != 0);
            check_equal(written,(DWORD)(sizeof(edited)-1u)); check_true(FlushFileBuffers(file) != 0);
            for (unsigned attempt = 0u; attempt < 20u && !f.app.watch_state.pending; ++attempt) {
                (void)SendMessageW(f.app.window,WM_TIMER,1u,0); Sleep(5u);
            }
            check_true(f.app.watch_state.pending); check_equal(f.app.lifecycle.failure,GTY_OK);
            (void)SendMessageW(f.app.window,WM_TIMER,1u,0);
            check_equal(f.app.lifecycle.failure,GTY_OK); check_equal(f.app.config.generation,1);
            check_true(CloseHandle(watch_write_lock) != 0); watch_write_lock = NULL;
            check_equal(startup_watch_generation(&f.app,2),GTY_OK); check_equal(f.app.config.font.size_pt,14.0f);
        } else if (scenario == 6u) {
            gty_file_watch *original = f.app.config_watch;
            check_true(startup_text(include_files[0],GTY_WATCH_HEAD "watch_directories_max=1\ninclude=extra.ini\n" GTY_WATCH_TAIL));
            check_equal(startup_watch_generation(&f.app,2),GTY_CAPACITY_EXCEEDED);
            check_equal(f.app.config.generation,1); check_true(f.app.config_watch == original); check_null(f.app.watch_candidate);
        } else if (scenario == 8u) {
            (void)ShowWindow(f.app.window,SW_MINIMIZE); check_true(IsIconic(f.app.window) != 0);
            check_true(startup_text(include_files[2],"[colors]\nbackground=\"#223344\"\n"));
            check_equal(startup_watch_quiet(&f.app,1),GTY_OK); check_true(f.app.watch_state.pending);
            (void)ShowWindow(f.app.window,SW_RESTORE); check_false(IsIconic(f.app.window) != 0);
            check_equal(startup_watch_generation(&f.app,2),GTY_OK);
            check_equal(f.app.config.colors.background,UINT32_C(0x223344ff));
        } else if (scenario == 9u) {
            check_true(startup_text(include_files[2],"[colors]\nbackground=\"#223344\"\n"));
            for (unsigned attempt = 0u; attempt < 20u && !f.app.watch_state.pending; ++attempt) {
                (void)SendMessageW(f.app.window,WM_TIMER,1u,0); Sleep(5u);
            }
            check_true(f.app.watch_state.pending);
            (void)SendMessageW(f.app.window,WM_CLOSE,0u,0);
            check_null(f.app.window); check_null(f.app.config_watch); check_null(f.app.watch_candidate);
            check_true(startup_text(include_files[2],"[colors]\nbackground=\"#334455\"\n"));
        } else if (scenario == 7u) {
            gty_file_watch *original = f.app.config_watch;
            uint64_t before, after; check_equal(gty_gpu_budget_usage(&f.process.gpu_budget,&before),GTY_OK);
            check_true(startup_text(include_files[1],"[renderer]\natlas_size=256\n"));
            check_equal(startup_watch_generation(&f.app,2),GTY_CAPACITY_EXCEEDED);
            check_equal(f.last_font_status,GTY_CAPACITY_EXCEEDED); check_equal(f.renderers,1u);
            check_equal(gty_gpu_budget_usage(&f.process.gpu_budget,&after),GTY_OK); check_equal(after,before);
            check_equal(f.app.config.generation,1); check_true(f.app.config_watch == original); check_null(f.app.watch_candidate);
        } else {
            check_true(gty_keybind_table_lookup(&f.app.input.keys,scenario == 3u ? VK_F8 : VK_F9,0u,&action));
            if (scenario == 3u) {
                check_equal(startup_watch_quiet(&f.app,1),GTY_OK);
                check_equal(f.app.config.colors.background,UINT32_C(0x112233ff));
                check_true(startup_text(include_files[2],"[colors]\nbackground=\"#334455\"\n"));
            }
            check_equal(startup_watch_generation(&f.app,2),GTY_OK);
            check_equal(f.app.config.colors.background,scenario == 3u ? UINT32_C(0x334455ff) : UINT32_C(0x223344ff));
            check_true(gty_keybind_table_lookup(&f.app.input.keys,VK_F9,0u,&action));
            check_false(f.app.config_from_snapshot); check_false(f.app.watch_initial_change);
            check_equal(startup_watch_quiet(&f.app,2),GTY_OK);
        }
    }
    }
}
#undef GTY_WATCH_HEAD
#undef GTY_WATCH_TAIL
