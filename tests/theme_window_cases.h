/* Included in the native surface fixture; uses its actual production reload,
 * Session topology, resource factories, file reader and render worker. */
#define THEME_ROOT "[font]\nfile=\"" CLEARTTY_PRIMARY_FONT_PATH "\"\n" \
    "[app]\ntheme=theme.ini\n[surface]\nrows=12\ncols=80\nscrollback_lines=32\nresize_wait_ms=3000\n" \
    "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n"
#define THEME_INITIAL "[colors]\nforeground=\"#ffffff\"\nbackground=\"#102030\"\ncursor=\"#aabbcc\"\n" \
    "selection_foreground=\"#010203\"\nselection_background=\"#405060\"\ncursor_text=\"#223344\"\n[palette]\ncolor1=\"#d02030\"\n"
#define THEME_CHANGED "[colors]\nforeground=\"#b0c0d0\"\nbackground=\"#203040\"\ncursor=\"#ddeeff\"\n" \
    "selection_foreground=\"#112233\"\nselection_background=\"#506070\"\ncursor_text=\"#445566\"\n[palette]\ncolor1=\"#e06c75\"\n"

group("live theme integration:") {
    for (unsigned refusal = 0u; refusal < 4u; ++refusal) {
    it("updates retained and new Sessions and preserves admission on refusal=%u",refusal) {
        int n = fmt(include_directory,sizeof(include_directory),CLEARTTY_TEST_DUMP_DIR "/live-theme-{}-{}-{}",
            GetCurrentProcessId(),GetTickCount64(),refusal);
        check_true(n > 0 && (size_t)n < sizeof(include_directory));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,include_directory,-1,include_root,1024) > 0);
        check_true(CreateDirectoryW(include_root,NULL) != 0); include_root_created = true;
        check_true(startup_path(include_directory,"root.ini",include_files[0]));
        check_true(startup_path(include_directory,"theme.ini",include_files[1]));
        check_true(startup_text(include_files[0],THEME_ROOT)); include_created[0] = true;
        check_true(startup_text(include_files[1],THEME_INITIAL)); include_created[1] = true;
        tstr option_text_19=tstr_format("{}/root.ini",include_directory);
        check_equal(app_fixture_option_take(app_retained_allocator(f.app.process),option_text_19,CLEARTTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),CLEARTTY_OK); check_not_null(f.app.config_path.bytes.data);
        stl_allocator reader = cleartty_heap_allocator();
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),f.app.config_path.bytes,1,app_config_reader,&reader,
            &f.app.config,&f.app.config_source,&f.app.config_error),CLEARTTY_OK);
        check_equal(startup_tab_command(&f),CLEARTTY_OK);
        check_equal(app_components_start(component_owner_allocator(&component_memory,app_retained_allocator(&f.process)),&host,&factories,&f.process.components),CLEARTTY_OK);
        cleartty_termio *owned[4] = {0};
        for (size_t i = 0u; i < 3u; ++i) {
            if (i == 1u) check_equal(app_new_tab(&f.app),CLEARTTY_OK);
            if (i == 2u) check_equal(app_split(&f.app,true),CLEARTTY_OK);
            owned[i] = f.app.termio;
            check_equal(startup_wait_title(owned[i],"tab-blue"),CLEARTTY_OK);
            check_equal(cleartty_termio_enqueue_input(owned[i],(const uint8_t *)"p",1u),CLEARTTY_OK);
            check_equal(startup_wait_title(owned[i],"tab-palette"),CLEARTTY_OK);
        }
        check_equal(f.app.tab_set.model.count,(size_t)2u);
        check_equal(f.app.render_layout.count,2u);
        cleartty_font *old_font = f.app.font; cleartty_config_source *old_source = f.app.config_source;
        cleartty_render_thread *worker = f.app.render_thread;
        if (refusal == 3u) {
            allocation_probe refused = {.limit = SIZE_MAX,.fail_at = 1u,.failure = STL_CAPACITY_EXCEEDED};
            cleartty_termio **sources = NULL; size_t count = 0u, bytes = 0u;
            check_equal(app_theme_sources(&f.app,allocation_probe_allocator(&refused),&sources,&count,&bytes),CLEARTTY_CAPACITY_EXCEEDED);
            check_null(sources); check_equal(count,(size_t)0u); check_equal(bytes,(size_t)0u);
            check_equal(refused.calls,(size_t)1u); check_equal(refused.live,(size_t)0u);
        } else {
            check_true(startup_text(include_files[1],refusal == 2u ? "[colors]\nbackground=\"#bad\"\n" : THEME_CHANGED));
            if (refusal == 1u) f.failure = 1u; /* Actual renderer factory refuses. */
            check_equal(app_reload_config(&f.app),refusal == 0u ? CLEARTTY_OK :
                refusal == 1u ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_INVALID_DATA);
            f.failure = 4u;
        }
        check_true(f.app.render_thread == worker);
        check_equal(f.app.config.generation,refusal == 0u ? 2 : 1);
        if (refusal != 0u) {
            check_true(f.app.font == old_font); check_true(f.app.config_source == old_source);
        } else {
            check_equal(workspace_fixture_capture(cleartty_heap_allocator(),&f.app,&theme_workspace),CLEARTTY_OK);
            check_equal(theme_workspace->window_count,1u);
            check_equal(theme_workspace->windows[0].config.colors.background,UINT32_C(0x203040ff));
            check_equal(theme_workspace->windows[0].config.palette.color1,UINT32_C(0xe06c75ff));
            check_equal(cleartty_workspace_encode(cleartty_heap_allocator(),theme_workspace,&theme_encoded),CLEARTTY_OK);
            /* Restore uses the committed immutable theme, not today's file. */
            check_true(startup_text(include_files[1],THEME_INITIAL));
            check_equal(cleartty_workspace_decode(cleartty_heap_allocator(),theme_encoded.bytes,&theme_restored),CLEARTTY_OK);
            check_equal(theme_restored->windows[0].config.colors.background,UINT32_C(0x203040ff));
            check_equal(theme_restored->windows[0].config.colors.cursor_text,UINT32_C(0x445566ff));
            check_equal(theme_restored->windows[0].config.palette.color1,UINT32_C(0xe06c75ff));
            check_equal(app_new_tab(&f.app),CLEARTTY_OK); owned[3] = f.app.termio;
            check_equal(startup_wait_title(owned[3],"tab-blue"),CLEARTTY_OK);
            check_equal(cleartty_termio_enqueue_input(owned[3],(const uint8_t *)"p",1u),CLEARTTY_OK);
            check_equal(startup_wait_title(owned[3],"tab-palette"),CLEARTTY_OK);
        }
        check_equal(cleartty_render_thread_stop(worker),CLEARTTY_OK);
        for (size_t i = 0u; i < (refusal == 0u ? 4u : 3u); ++i) {
            uint32_t rows, cols; size_t copied;
            check_equal(cleartty_termio_dimensions(owned[i],&rows,&cols),CLEARTTY_OK);
            check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&theme_snapshot,rows,cols),CLEARTTY_OK);
            check_equal(cleartty_termio_sync_render_state(owned[i],&theme_snapshot,&copied),CLEARTTY_OK);
            check_equal(theme_snapshot.cells[0].foreground,refusal == 0u ? UINT32_C(0xe06c75ff) : UINT32_C(0xd02030ff));
            check_equal(theme_snapshot.cells[0].background,refusal == 0u ? UINT32_C(0x203040ff) : UINT32_C(0x102030ff));
            check_equal(theme_snapshot.cursor_color,refusal == 0u ? UINT32_C(0xddeeffff) : UINT32_C(0xaabbccff));
            check_equal(cleartty_termio_selection_begin(owned[i],0u,0u),CLEARTTY_OK);
            check_equal(cleartty_termio_selection_update(owned[i],0u,3u,false),CLEARTTY_OK);
            check_equal(cleartty_termio_selection_end(owned[i]),CLEARTTY_OK);
            check_equal(cleartty_termio_sync_render_state(owned[i],&theme_snapshot,&copied),CLEARTTY_OK);
            check_equal(theme_snapshot.cells[0].foreground,refusal == 0u ? UINT32_C(0x112233ff) : UINT32_C(0x010203ff));
            check_equal(theme_snapshot.cells[0].background,refusal == 0u ? UINT32_C(0x506070ff) : UINT32_C(0x405060ff));
            cleartty_render_state_destroy(&theme_snapshot);
        }
        check_equal(f.app.lifecycle.failure,CLEARTTY_OK);
    }
    }
}
#undef THEME_ROOT
#undef THEME_INITIAL
#undef THEME_CHANGED
