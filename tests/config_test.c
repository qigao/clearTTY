#include <cleartty/config_source.h>
#include <cleartty/input.h>
#include <cleartty/font_families.h>
#include <file/fs.h>
#include <cmeta/data.h>
#include <tinytest.h>
#include <limits.h>
#include <core/fmt.h>
#include <string.h>
#include <stdlib.h>

/* This fixture injects one immutable read result into the production owning
 * loader. All published source/diagnostic storage remains live until teardown,
 * including earlier successful generations used in rollback comparisons. */
enum { CONFIG_TEST_OWNERS = 64 };
static cleartty_config_source *config_test_sources[CONFIG_TEST_OWNERS];
static cleartty_config_diagnostic config_test_errors[CONFIG_TEST_OWNERS];
static size_t config_test_count;
static fs_buf_t config_example, keys_example;
static cleartty_status config_text_reader(void *context, vstr parent, vstr name,
    size_t max_bytes, cleartty_config_file *out) {
    (void)name;
    if (parent.len != 0u) return CLEARTTY_IO_ERROR;
    vstr input = *(const vstr *)context;
    if (input.len > max_bytes) return CLEARTTY_CAPACITY_EXCEEDED;
    cleartty_config_file file = {.path = vstr_from_cstr("/memory/config.ini"), .text = input,
        .device = 1u, .object = 1u};
    return cleartty_config_file_copy(cleartty_heap_allocator(),&file,out);
}
static cleartty_status config_load_text(vstr input, int generation, cleartty_config *out,
    cleartty_config_diagnostic *error) {
    if (config_test_count == CONFIG_TEST_OWNERS) abort();
    size_t slot = config_test_count++;
    cleartty_status status = cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("/memory/config.ini"), generation,
        config_text_reader, &input, out, &config_test_sources[slot], &config_test_errors[slot]);
    if (error != NULL) *error = config_test_errors[slot]; /* Borrow, fixture alone destroys. */
    return status;
}

suite("reflected immutable configuration") {
    it("accepts only top and bottom tab bar positions at startup") {
        cleartty_config config;
        cleartty_config_diagnostic error;
        cleartty_config_defaults(&config);
        check_true(vstr_empty(config.window.tab_bar_position));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[window]\ntab_bar_position=top\n"),
            1, &config, &error), CLEARTTY_OK);
        cleartty_config top = config;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[window]\ntab_bar_position=Bottom\n"),
            2, &config, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.window.tab_bar_position, vstr_from_cstr("Bottom")));
        vstr field = {0};
        check_equal(cleartty_config_check_reload(&top, &config, &field), CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field, vstr_from_cstr("window.tab_bar_position")));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[window]\ntab_bar_position=left\n"),
            3, &config, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.line, (size_t)4u);
        check_equal(config.generation, 2);
    }
    it("validates explicit startup-only file-drop quoting with atomic reload rejection") {
        cleartty_config config; cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[window]\ndrop_quoting=powershell\n"),1,&config,&error),CLEARTTY_OK);
        check_true(vstr_eq(config.window.drop_quoting,vstr_from_cstr("powershell")));
        cleartty_config previous=config;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[window]\ndrop_quoting=auto\n"),2,&config,&error),CLEARTTY_INVALID_DATA);
        check_equal(config.generation,1);
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[window]\ndrop_quoting=posix\n"),2,&config,&error),CLEARTTY_OK);
        vstr field={0}; check_equal(cleartty_config_check_reload(&previous,&config,&field),CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field,vstr_from_cstr("window.drop_quoting")));
    }
    it("loads reflected startup global chords and refuses malformed or changed bindings") {
        cleartty_config config; cleartty_config_diagnostic error;
        check_true(cmeta_data_desc_valid(cleartty_quick_terminal_config_data()));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[quick_terminal]\ntoggle_key=Ctrl+Alt+F11\nshow_key=none\nhide_key=Ctrl+Alt+F10\n"),1,&config,&error),CLEARTTY_OK);
        check_true(vstr_eq(config.quick_terminal.toggle_key,vstr_from_cstr("Ctrl+Alt+F11")) != 0);
        cleartty_config changed = config; changed.quick_terminal.hide_key = vstr_from_cstr("none"); vstr field = {0};
        check_equal(cleartty_config_check_reload(&config,&changed,&field),CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field,vstr_from_cstr("quick_terminal.hide_key")) != 0);
        const char *bad[] = {"toggle_key=Shift+A","toggle_key=Ctrl+F12","toggle_key=Prefix+A","toggle_key=Ctrl+",
            "toggle_key=Alt+Ctrl+F11\nshow_key=Ctrl+Alt+F11"};
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            tstr text = tstr_format("[font]\nfamily=Consolas\n[quick_terminal]\n{}\n",bad[i]); check_not_null(text);
            cleartty_status status = config_load_text(tstr_to_v(text),2,&config,&error); tstr_free(text);
            check_equal(status,CLEARTTY_INVALID_DATA); check_equal(config.generation,1);
            check_contains(error.token.data,i == 4u ? "quick_terminal.show_key" : "quick_terminal.toggle_key");
        }
    }
    it("reflects window appearance defaults and admits all three live settings") {
        cleartty_config before,after; cleartty_config_diagnostic error; vstr field;
        cleartty_config_defaults(&before);
        check_equal(before.window.opacity,1.f); check_false(before.window.blur); check_true(before.window.decorations); check_true(before.window.taskbar_progress);
        check_true(cmeta_data_desc_valid(cleartty_window_config_data()));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[window]\nopacity=0.65\nblur=true\ndecorations=false\n"),2,&after,&error),CLEARTTY_OK);
        check_within(after.window.opacity,.65f,.00001f); check_true(after.window.blur); check_false(after.window.decorations);
        before = after; after.window = (cleartty_window_config){.opacity=0.f,.decorations=true};
        check_equal(cleartty_config_check_reload(&before,&after,&field),CLEARTTY_OK);
        after.window.opacity = 1.f; check_equal(cleartty_config_check_reload(&before,&after,&field),CLEARTTY_OK);
    }
    it("validates immutable notification permission mode duration and reflection") {
        cleartty_config before,after; cleartty_config_diagnostic error; vstr field;
        cleartty_config_defaults(&before); check_false(before.notifications.desktop);
        check_equal(before.notifications.command_min_duration_ms,5000); check_equal(before.notifications.command_finished.len,(size_t)0u);
        check_true(cmeta_data_desc_valid(cleartty_notifications_config_data()));
        const char *modes[]={"never","unfocused","always"};
        for (size_t i=0u;i<3u;++i) {
            tstr text=tstr_format("[font]\nfamily=Consolas\n[notifications]\ndesktop=true\ncommand_finished={}\ncommand_min_duration_ms=0\n",modes[i]); check_not_null(text);
            cleartty_status status=config_load_text(tstr_to_v(text),2,&after,&error); tstr_free(text); check_equal(status,CLEARTTY_OK);
            check_true(after.notifications.desktop); check_equal(after.notifications.command_min_duration_ms,0);
            check_equal(cleartty_config_check_reload(&before,&after,&field),CLEARTTY_INVALID_STATE);
        }
        const char *bad[]={"desktop=maybe","command_finished=sometimes","command_min_duration_ms=-1","command_min_duration_ms=86400001"};
        for (size_t i=0u;i<4u;++i) {
            tstr text=tstr_format("[font]\nfamily=Consolas\n[notifications]\n{}\n",bad[i]); check_not_null(text);
            cleartty_status status=config_load_text(tstr_to_v(text),3,&before,&error); tstr_free(text);
            check_equal(status,CLEARTTY_INVALID_DATA); check_false(before.notifications.desktop);
        }
    }
    it("loads and reflects taskbar progress as a live independent policy") {
        cleartty_config before,after; cleartty_config_diagnostic error; vstr field;
        cleartty_config_defaults(&before);
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[window]\ntaskbar_progress=false\n"),2,&after,&error),CLEARTTY_OK);
        check_false(after.window.taskbar_progress);
        check_equal(cleartty_config_check_reload(&before,&after,&field),CLEARTTY_OK);
        const cmeta_data_struct_shape *shape=cleartty_window_config_data()->shape;
        bool found=false;
        for (size_t i=0u;i<shape->field_count;++i) {
            const cmeta_data_field_desc *entry=cmeta_data_struct_field(shape,i);
            if (strcmp(entry->name,"taskbar_progress")==0) { found=true; check_equal(entry->offset,offsetof(cleartty_window_config,taskbar_progress)); }
        }
        check_true(found);
    }
    it("rejects invalid appearance without publishing partial configuration") {
        const char *bad[] = {"opacity=-0.1","opacity=1.01","opacity=nan","opacity=inf","opacity=.","blur=maybe","decorations=maybe","taskbar_progress=maybe"};
        cleartty_config config; cleartty_config_defaults(&config); config.window.opacity = .75f;
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            tstr input = tstr_format("[font]\nfamily=Consolas\n[window]\n{}\n",bad[i]); check_not_null(input);
            cleartty_config_diagnostic error;
            cleartty_status status = config_load_text(tstr_to_v(input),1,&config,&error); tstr_free(input);
            check_equal(status,CLEARTTY_INVALID_DATA); check_equal(config.window.opacity,.75f);
        }
    }
    it("denies OSC52 by default and treats independent permissions as startup policy") {
        cleartty_config before,after; cleartty_config_diagnostic error; vstr field;
        cleartty_config_defaults(&before); check_false(before.clipboard.osc52_read); check_false(before.clipboard.osc52_write);
        check_true(cmeta_data_desc_valid(cleartty_clipboard_config_data()));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[clipboard]\nosc52_read=true\nosc52_write=false\n"),1,&after,&error),CLEARTTY_OK);
        check_true(after.clipboard.osc52_read); check_false(after.clipboard.osc52_write);
        before = after; after.clipboard.osc52_write = true;
        check_equal(cleartty_config_check_reload(&before,&after,&field),CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field,vstr_from_cstr("clipboard.osc52_write")));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[clipboard]\nosc52_read=maybe\n"),2,&after,&error),CLEARTTY_INVALID_DATA);
    }
    after_each() {
        for (size_t i = 0u; i < config_test_count; ++i) {
            cleartty_config_source_destroy(config_test_sources[i]); config_test_sources[i] = NULL;
            cleartty_config_diagnostic_destroy(&config_test_errors[i]);
        }
        config_test_count = 0u;
        fs_buf_free(&config_example); fs_buf_free(&keys_example);
    }
    it("loads the shipped daily example and its complete keyboard table") {
        check_equal(fs_read_file(CLEARTTY_EXAMPLE_CONFIG_PATH, &config_example), 0);
        check_equal(fs_read_file(CLEARTTY_EXAMPLE_KEYS_PATH, &keys_example), 0);
        cleartty_config config; cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_buf(config_example.base, config_example.len),
            1, &config, &error), CLEARTTY_OK);
        fs_buf_free(&config_example);
        check_true(vstr_eq(config.font.family, vstr_from_cstr("Consolas")));
        cleartty_font_families fallbacks;
        check_equal(cleartty_font_families_parse(config.font.fallback_families, &fallbacks), CLEARTTY_OK);
        check_equal(fallbacks.count, (size_t)0u);
        check_equal(config.surface.cols, 120); check_equal(config.surface.rows, 30);
        check_equal(config.surface.scrollback_lines, 1000); check_equal(config.cursor.style, 2);
        check_equal(config.colors.background, UINT32_C(0x1e1e2eff));
        check_equal(config.colors.foreground, UINT32_C(0xcdd6f4ff));
        check_equal(config.limits.windows_max, UINT64_C(10));
        check_equal(config.limits.sessions_max, UINT64_C(128));
        check_equal(config.limits.tabs_max, UINT64_C(128));
        check_equal(config.limits.runtime_threads_max, UINT64_C(267));
        check_equal(cleartty_config_profile_count(config_test_sources[0]), (size_t)2u);
        cleartty_keybind_table keys;
        check_equal(cleartty_input_parse_keys(vstr_from_buf(keys_example.base, keys_example.len), &keys), CLEARTTY_OK);
        check_equal(keys.count, (size_t)32u);
    }
    it("requires explicit positive uint64 thread quotas and rejects live changes") {
        cleartty_config config; cleartty_config_diagnostic error;
        cleartty_config_defaults(&config); check_equal(config.limits.runtime_threads_max, UINT64_C(0));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[limits]\nruntime_threads_max=18446744073709551615\npanes_per_tab_max=16"),
            1, &config, &error), CLEARTTY_OK);
        check_equal(config.limits.runtime_threads_max, UINT64_MAX);
        const char *bad[] = {"0", "-1", "+4", "4.0", "0x10", "18446744073709551616"};
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            tstr text = tstr_format("[font]\nfamily=SimSun\n[limits]\nruntime_threads_max={}\npanes_per_tab_max=16", bad[i]); check_not_null(text);
            cleartty_status status = config_load_text(tstr_to_v(text), 2, &config, &error); tstr_free(text);
            check_equal(status, CLEARTTY_INVALID_DATA); check_equal(config.limits.runtime_threads_max, UINT64_MAX);
            check_equal(config.generation, 1);
        }
        cleartty_config changed = config; changed.limits.runtime_threads_max = 4u; vstr field = {0};
        check_equal(cleartty_config_check_reload(&config, &changed, &field), CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field, vstr_from_cstr("limits.runtime_threads_max")) != 0);
    }
    it("parses an explicit tab quota and preserves its startup-only contract") {
        cleartty_config config, changed; cleartty_config_diagnostic error;
        cleartty_config_defaults(&config); check_equal(config.limits.tabs_max, UINT64_C(0));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[limits]\ntabs_max=9"), 1, &config, &error), CLEARTTY_OK);
        check_equal(config.limits.tabs_max, UINT64_C(9));
        const char *bad[] = {"0", "-1", "+1", "1.5", "18446744073709551616"};
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            tstr text = tstr_format("[font]\nfamily=SimSun\n[limits]\ntabs_max={}", bad[i]); check_not_null(text);
            cleartty_status status = config_load_text(tstr_to_v(text), 2, &config, &error); tstr_free(text);
            check_equal(status, CLEARTTY_INVALID_DATA); check_equal(config.limits.tabs_max, UINT64_C(9));
        }
        changed = config; changed.limits.tabs_max = 10u; vstr field = {0};
        check_equal(cleartty_config_check_reload(&config, &changed, &field), CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field, vstr_from_cstr("limits.tabs_max")) != 0);
    }
    it("parses explicit Session limits and rejects malformed or live limit changes") {
        cleartty_config config, before; cleartty_config_diagnostic error;
        cleartty_config_defaults(&config); check_equal(config.limits.sessions_max, UINT64_C(0));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[limits]\nsessions_max=18446744073709551615"),
            1, &config, &error), CLEARTTY_OK);
        check_equal(config.limits.sessions_max, UINT64_MAX); before = config;
        const char *bad[] = {"0", "-1", "+1", "1.0", "18446744073709551616"};
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            tstr text = tstr_format("[font]\nfamily=SimSun\n[limits]\nsessions_max={}", bad[i]); check_not_null(text);
            cleartty_status status = config_load_text(tstr_to_v(text), 2, &config, &error); tstr_free(text);
            check_equal(status, CLEARTTY_INVALID_DATA); check_equal(config.limits.sessions_max, UINT64_MAX);
        }
        config.limits.sessions_max = 2u; vstr field = {0};
        check_equal(cleartty_config_check_reload(&before, &config, &field), CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field, vstr_from_cstr("limits.sessions_max")) != 0);
    }
    it("admits required limits from the same schema independently of configuration IO") {
        cleartty_config config; cleartty_config_defaults(&config);
        config.limits = (cleartty_limits_config){.windows_max=10u,.sessions_max=128u,.tabs_max=128u,
            .runtime_threads_max=267u,.panes_per_tab_max=16u,.gpu_storage_bytes_max=1073741824u};
        vstr field = vstr_from_cstr("unchanged");
        check_equal(cleartty_config_check_limits(&config,&field),CLEARTTY_OK);
        check_true(vstr_eq(field,vstr_from_cstr("unchanged")) != 0);
        const cmeta_data_struct_shape *shape = cleartty_limits_config_data()->shape;
        for (size_t i = 0u; i < shape->field_count; ++i) {
            const cmeta_data_field_desc *entry = cmeta_data_struct_field(shape,i);
            uint64_t old,zero = 0u; void *address = (unsigned char *)&config.limits+entry->offset;
            memcpy(&old,address,sizeof(old)); memcpy(address,&zero,sizeof(zero));
            check_equal(cleartty_config_check_limits(&config,&field),CLEARTTY_INVALID_DATA);
            tstr expected = tstr_format("limits.{}",entry->name); check_not_null(expected);
            check_true(vstr_eq(field,tstr_to_v(expected)) != 0); tstr_free(expected);
            memcpy(address,&old,sizeof(old));
        }
        config.limits.panes_per_tab_max = 33u;
        check_equal(cleartty_config_check_limits(&config,&field),CLEARTTY_INVALID_DATA);
        config.limits.panes_per_tab_max = 32u; config.limits.gpu_storage_bytes_max = UINT64_MAX;
        check_equal(cleartty_config_check_limits(&config,&field),CLEARTTY_OK);
        check_equal(cleartty_config_check_limits(NULL,&field),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_check_limits(&config,NULL),CLEARTTY_INVALID_ARGUMENT);
    }
    it("parses strict GPU byte limits and rejects startup limit reloads") {
        cleartty_config config; cleartty_config_diagnostic error; uint64_t expected = UINT64_MAX;
        cleartty_config_defaults(&config); check_equal(config.limits.gpu_storage_bytes_max,UINT64_C(0));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[limits]\ngpu_storage_bytes_max=18446744073709551615\n"),1,&config,&error),CLEARTTY_OK);
        check_equal(config.limits.gpu_storage_bytes_max,expected);
        const char *bad[] = {"0","-1","+9","1.0","0x10","18446744073709551616"};
        for (size_t i = 0u; i < sizeof(bad)/sizeof(bad[0]); ++i) {
            tstr text = tstr_format("[font]\nfamily=SimSun\n[limits]\ngpu_storage_bytes_max={}\n",bad[i]); check_not_null(text);
            check_equal(config_load_text(tstr_to_v(text),2,&config,&error),CLEARTTY_INVALID_DATA);
            check_equal(config.limits.gpu_storage_bytes_max,expected); tstr_free(text);
        }
        cleartty_config changed = config; changed.limits.gpu_storage_bytes_max = 1024u; vstr field = {0};
        check_equal(cleartty_config_check_reload(&config,&changed,&field),CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field,vstr_from_cstr("limits.gpu_storage_bytes_max")) != 0);
    }
    it("requires the selected theme file through the owning loader") {
        cleartty_config config, before; cleartty_config_diagnostic error;
        cleartty_config_defaults(&config); before = config;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[app]\ntheme=night.ini"), 1, &config, &error), CLEARTTY_IO_ERROR);
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
        check_equal(error.status, CLEARTTY_IO_ERROR);
    }
    it("parses explicit positive uint64 window quotas without a default or truncation") {
        cleartty_config config; cleartty_config_diagnostic error;
        cleartty_config_defaults(&config); check_equal(config.limits.windows_max, UINT64_C(0));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[limits]\nwindows_max=18446744073709551615\n"), 1, &config, &error), CLEARTTY_OK);
        check_equal(config.limits.windows_max, UINT64_MAX);
        const cmeta_data_struct_shape *shape = cleartty_limits_config_data()->shape;
        check_equal(shape->field_count, (size_t)6u);
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n"), 2, &config, &error), CLEARTTY_OK);
        check_equal(config.limits.windows_max, UINT64_C(0)); /* Partial config, never an admitted process quota. */
    }
    it("rejects malformed zero or overflowing window quota and rejects live limit changes") {
        cleartty_config config; cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[limits]\nwindows_max=9\n"), 7, &config, &error), CLEARTTY_OK);
        const char *bad[] = {"0", "-1", "+9", "1.0", "0x10", "18446744073709551616", "184467440737095516150"};
        for (size_t i = 0u; i < sizeof(bad)/sizeof(bad[0]); ++i) {
            tstr text = tstr_format("[font]\nfamily=SimSun\n[limits]\nwindows_max={}", bad[i]); check_not_null(text);
            check_equal(config_load_text(tstr_to_v(text), 8, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(config.generation, 7); check_equal(config.limits.windows_max, UINT64_C(9)); tstr_free(text);
        }
        cleartty_config changed = config; changed.limits.windows_max = 10u; vstr field = {0};
        check_equal(cleartty_config_check_reload(&config, &changed, &field), CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field, vstr_from_cstr("limits.windows_max")) != 0);
    }

    it("checks all startup-only schema fields before a live resource update") {
        cleartty_config before, after; cleartty_config_defaults(&before); after = before;
        vstr field = vstr_from_cstr("untouched");
        after.font.size_pt = 17.0f; after.renderer.atlas_size = 2048; after.app.keybinds = vstr_from_cstr("new.keys");
        after.cursor.blink_interval_ms = 73;
        check_equal(cleartty_config_check_reload(&before, &after, &field), CLEARTTY_OK);
        check_true(vstr_eq(field, vstr_from_cstr("untouched")));
        const char *names[] = {"surface.rows", "surface.cols", "surface.scrollback_lines", "app.command", "app.default_profile", "cursor.style"};
        for (unsigned i = 0u; i < 6u; ++i) {
            after = before;
            if (i == 0u) after.surface.rows++;
            else if (i == 1u) after.surface.cols++;
            else if (i == 2u) after.surface.scrollback_lines++;
            else if (i == 3u) after.app.command = vstr_from_cstr("shell");
            else if (i == 4u) after.app.default_profile = vstr_from_cstr("shell");
            else after.cursor.style = CLEARTTY_CURSOR_BLINK_BAR;
            check_equal(cleartty_config_check_reload(&before, &after, &field), CLEARTTY_INVALID_STATE);
            check_true(vstr_eq(field, vstr_from_cstr(names[i])));
        }
        check_equal(cleartty_config_check_reload(NULL, &after, &field), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_check_reload(&before, &after, NULL), CLEARTTY_INVALID_ARGUMENT);
    }
    it("validates configured cursor style and finite blink half-period without publishing bad values") {
        cleartty_config config; cleartty_config_diagnostic error; cleartty_config_defaults(&config);
        check_equal(config.cursor.style, (int)CLEARTTY_CURSOR_DEFAULT_STYLE);
        check_equal(config.cursor.blink_interval_ms, 500);
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[cursor]\nstyle=5\nblink_interval_ms=0"), 7, &config, &error), CLEARTTY_OK);
        check_equal(config.cursor.style, 5); check_equal(config.cursor.blink_interval_ms, 0);
        const char *invalid[] = {"style=0", "style=7", "style=-1", "blink_interval_ms=-1", "blink_interval_ms=60001", "blink_interval_ms=4294967295"};
        for (size_t i = 0u; i < sizeof(invalid) / sizeof(*invalid); ++i) {
            tstr text = tstr_format("[font]\nfamily=SimSun\n[cursor]\n{}", invalid[i]); check_not_null(text);
            check_equal(config_load_text(tstr_to_v(text), 8, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(config.generation, 7); check_equal(config.cursor.style, 5); check_equal(config.cursor.blink_interval_ms, 0);
            tstr_free(text);
        }
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[cursor]\nstyle=6\nblink_interval_ms=60000"), 8, &config, &error), CLEARTTY_OK);
        check_equal(config.cursor.style, 6); check_equal(config.cursor.blink_interval_ms, 60000);
    }
    it("parses opaque terminal colors, rejects malformed colors and admits live theme replacement") {
        cleartty_config config, before; cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[colors]\nforeground=\"#AbCdEf\"\nbackground=\"#123456\"\nselection_foreground=\"#000000\"\nselection_background=\"#ffffff\"\ncursor=\"#123abc\"\ncursor_text=\"#fedcba\""), 7, &config, &error), CLEARTTY_OK);
        check_equal(config.colors.foreground, UINT32_C(0xabcdefff)); check_equal(config.colors.background, UINT32_C(0x123456ff));
        check_equal(config.colors.selection_foreground, UINT32_C(0x000000ff)); check_equal(config.colors.selection_background, UINT32_C(0xffffffff));
        check_equal(config.colors.cursor, UINT32_C(0x123abcff)); check_equal(config.colors.cursor_text, UINT32_C(0xfedcbaff));
        before = config;
        const char *invalid[] = {"#abc", "#12345678", "#xyz123", "0x123456", "red"};
        for (size_t i = 0u; i < sizeof(invalid) / sizeof(*invalid); ++i) {
            tstr text = tstr_format("[font]\nfamily=SimSun\n[colors]\nbackground={}", invalid[i]); check_not_null(text);
            check_equal(config_load_text(tstr_to_v(text), 8, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INVALID_VALUE); check_equal(error.line, (size_t)4u);
            check_equal(config.generation, 7); check_equal(config.colors.background, before.colors.background); tstr_free(text);
        }
        for (size_t i = 0u; i < 6u; ++i) {
            config = before; vstr field = {0};
            if (i == 0u) config.colors.foreground ^= UINT32_C(0x100);
            else if (i == 1u) config.colors.background ^= UINT32_C(0x100);
            else if (i == 2u) config.colors.selection_foreground ^= UINT32_C(0x100);
            else if (i == 3u) config.colors.selection_background ^= UINT32_C(0x100);
            else if (i == 4u) config.colors.cursor ^= UINT32_C(0x100);
            else config.colors.cursor_text ^= UINT32_C(0x100);
            check_equal(cleartty_config_check_reload(&before, &config, &field), CLEARTTY_OK);
            check_equal(field.len,(size_t)0u);
        }
    }
    it("parses all sixteen palette slots with readonly metadata and live update policy") {
        const char *text = "[font]\nfamily=SimSun\n[palette]\ncolor0=\"#010000\"\ncolor1=\"#020000\"\ncolor2=\"#030000\"\ncolor3=\"#040000\"\ncolor4=\"#050000\"\ncolor5=\"#060000\"\ncolor6=\"#070000\"\ncolor7=\"#080000\"\ncolor8=\"#090000\"\ncolor9=\"#0a0000\"\ncolor10=\"#0b0000\"\ncolor11=\"#0c0000\"\ncolor12=\"#0d0000\"\ncolor13=\"#0e0000\"\ncolor14=\"#0f0000\"\ncolor15=\"#100000\"\n";
        cleartty_config config, candidate; cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_cstr(text), 7, &config, &error), CLEARTTY_OK);
        const cmeta_data_struct_shape *shape = cleartty_palette_config_data()->shape;
        check_equal(shape->field_count, (size_t)16u);
        for (size_t i = 0u; i < 16u; ++i) {
            const cmeta_data_field_desc *field = cmeta_data_struct_field(shape, i);
            uint32_t color;
            memcpy(&color, (const unsigned char *)&config.palette + field->offset, sizeof(color));
            check_equal(color, ((uint32_t)(i + 1u) << 24u) | UINT32_C(255));
            candidate = config; color ^= UINT32_C(0x100);
            memcpy((unsigned char *)&candidate.palette + field->offset, &color, sizeof(color));
            vstr changed = {0};
            check_equal(cleartty_config_check_reload(&config, &candidate, &changed), CLEARTTY_OK);
            check_equal(changed.len,(size_t)0u);
        }
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[palette]\ncolor16=\"#123456\""), 8, &config, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY); check_equal(config.generation, 7);
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=SimSun\n[palette]\ncolor15=\"#12345678\""), 8, &config, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INVALID_VALUE); check_equal(config.generation, 7);
    }
    it("requires exactly one explicit font identity and preserves the old generation") {
        const char *inputs[] = {"", "[font]\nsize_pt=12", "[font]\nfile=one.ttf\nfamily=SimSun"};
        cleartty_config config, before; cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas"), 7, &config, &error), CLEARTTY_OK);
        before = config;
        for (size_t i = 0u; i < sizeof(inputs) / sizeof(*inputs); ++i) {
            check_equal(config_load_text(vstr_from_cstr(inputs[i]), 8, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(error.kind, i < 2u ? CLEARTTY_CONFIG_ERROR_REQUIRED : CLEARTTY_CONFIG_ERROR_INVALID_VALUE);
            check_equal(error.line, (size_t)0u);
            check_equal(memcmp(&config, &before, sizeof(config)), 0);
        }
        cleartty_config_defaults(&config);
        check_true(vstr_empty(config.font.file)); check_true(vstr_empty(config.font.family));
    }

    it("borrows exact UTF-8 font identities from the retained configuration source") {
        const char source[] = "[font]\nfile = ../Fonts/\xe4\xb8\xad\xe6\x96\x87 Font.ttc \n";
        cleartty_config config; cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_buf(source, sizeof(source) - 1u), 1, &config, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.font.file, vstr_from_cstr("../Fonts/\xe4\xb8\xad\xe6\x96\x87 Font.ttc")));
        check_false((uintptr_t)config.font.file.data >= (uintptr_t)source &&
            (uintptr_t)config.font.file.data < (uintptr_t)(source + sizeof(source)));
        check_true(vstr_empty(config.font.family));
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Segoe UI Emoji"), 2, &config, &error), CLEARTTY_OK);
        check_true(vstr_eq(config.font.family, vstr_from_cstr("Segoe UI Emoji")));
    }

    it("rejects malformed and control-bearing font identities transactionally") {
        const char malformed[] = "[font]\nfamily=bad\xff";
        const char nul[] = "[font]\nfile=a\0hidden.ttf";
        const char control[] = "[font]\nfamily=bad\x01name";
        const vstr inputs[] = {vstr_from_buf(malformed, sizeof(malformed) - 1u),
            vstr_from_buf(nul, sizeof(nul) - 1u), vstr_from_buf(control, sizeof(control) - 1u)};
        cleartty_config config, before; cleartty_config_diagnostic error;
        cleartty_config_defaults(&config); before = config;
        for (size_t i = 0u; i < sizeof(inputs) / sizeof(*inputs); ++i) {
            check_equal(config_load_text(inputs[i], 1, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(error.kind, i < 2u ? CLEARTTY_CONFIG_ERROR_NONE : CLEARTTY_CONFIG_ERROR_INVALID_VALUE);
            check_equal(memcmp(&config, &before, sizeof(config)), 0);
        }
    }

    it("admits the exact font-source byte bound and rejects excess without truncation") {
        char source[CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES + 16u] = "[font]\nfile=";
        const size_t prefix = sizeof("[font]\nfile=") - 1u;
        memset(source + prefix, 'x', CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES + 1u);
        cleartty_config config, before; cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_buf(source, prefix + CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES),
            1, &config, &error), CLEARTTY_OK);
        check_equal(config.font.file.len, (size_t)CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES);
        before = config;
        check_equal(config_load_text(vstr_from_buf(source, prefix + CLEARTTY_CONFIG_MAX_FONT_SOURCE_BYTES + 1u),
            2, &config, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_RANGE);
        check_equal(memcmp(&config, &before, sizeof(config)), 0);
    }

    it("rejects withdrawn font routing keys without publishing a generation") {
        const char *keys[] = {"fallback_axes", "fallback_ranges", "extra_axes0", "extra_axes3"};
        for (size_t i = 0u; i < sizeof(keys) / sizeof(*keys); ++i) {
            char input[128];
            cleartty_config config, before;
            cleartty_config_diagnostic error;
            cleartty_config_defaults(&config);
            before = config;
            int length = fmt(input, sizeof(input), "[font]\n{}=none", keys[i]);
            check_true(length > 0 && (size_t)length < sizeof(input));
            check_equal(config_load_text(vstr_from_buf(input, (size_t)length), 2u, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(error.kind, CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY);
            check_equal(memcmp(&config, &before, sizeof(config)), 0);
        }
    }
    it("parses sections into a new generation") {
        const char source[] =
            "[font]\nfamily=Consolas\nsize_pt = 14.5\nweight = 600\nligatures = false\nicon_height_scale=0.75\n"
            "[renderer]\nmin_contrast = 4.5\natlas_size = 2048\ndamage_driven = false\nlinear_correction = true\n"
            "[surface]\nrows = 40\ncols = 132\nresize_wait_ms = 75\nscrollback_lines = 50\n";
        cleartty_config config;
        cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_buf(source, sizeof(source) - 1u), 9u,
                                     &config, &error), CLEARTTY_OK);
        check_within(config.font.size_pt, 14.5f, 0.001f);
        check_equal(config.font.weight, 600);
        check_false(config.font.ligatures);
        check_equal(config.font.icon_height_scale, 0.75f);
        check_false(config.renderer.damage_driven);
        check_true(config.renderer.linear_correction);
        check_within(config.renderer.min_contrast, 4.5f, 0.001f);
        check_equal(config.renderer.atlas_size, 2048);
        check_equal(config.surface.rows, 40);
        check_equal(config.surface.cols, 132);
        check_equal(config.surface.resize_wait_ms, 75);
        check_equal(config.generation, 9);
        check_equal(config.surface.scrollback_lines, 50);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_NONE);
    }

    it("accepts the inclusive lower and upper bounds of every numeric field") {
        cleartty_config config;
        cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_cstr(
            "[font]\nfamily=Consolas\nsize_pt=4\nweight=100\nicon_height_scale=0.25\n"
            "[renderer]\nmin_contrast=1\natlas_size=256\n"
            "[surface]\nrows=1\ncols=1\nresize_wait_ms=0\nscrollback_lines=0"),
            1, &config, &error), CLEARTTY_OK);
        check_equal(config.font.size_pt, 4.0f);
        check_equal(config.font.weight, 100);
        check_equal(config.font.icon_height_scale, 0.25f);
        check_equal(config.renderer.min_contrast, 1.0f);
        check_equal(config.renderer.atlas_size, 256);
        check_equal(config.surface.rows, 1);
        check_equal(config.surface.cols, 1);
        check_equal(config.surface.resize_wait_ms, 0);
        check_equal(config.surface.scrollback_lines, 0);
        check_equal(config_load_text(vstr_from_cstr(
            "[font]\nfamily=Consolas\nsize_pt=96\nweight=1000\nicon_height_scale=2\n"
            "[renderer]\nmin_contrast=21\natlas_size=4096\n"
            "[surface]\nrows=4096\ncols=4096\nresize_wait_ms=5000\nscrollback_lines=10000"),
            INT_MAX, &config, &error), CLEARTTY_OK);
        check_equal(config.font.size_pt, 96.0f);
        check_equal(config.font.weight, 1000);
        check_equal(config.font.icon_height_scale, 2.0f);
        check_equal(config.renderer.min_contrast, 21.0f);
        check_equal(config.renderer.atlas_size, 4096);
        check_equal(config.surface.rows, 4096);
        check_equal(config.surface.cols, 4096);
        check_equal(config.surface.resize_wait_ms, 5000);
        check_equal(config.surface.scrollback_lines, 10000);
        check_equal(config.generation, INT_MAX);
    }

    it("preserves defaults and replaces duplicate assignments in input order") {
        cleartty_config config;
        cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_cstr(
            " # comment\r\n \t[font]\r\n family=Consolas\r\n ligatures = false \t\r\n"
            "weight=600\n[surface]\ncols=90\n[font]\nligatures=true\nweight=700"),
            3, &config, &error), CLEARTTY_OK);
        check_true(config.font.ligatures);
        check_equal(config.font.weight, 700);
        check_equal(config.font.size_pt, 12.0f);
        check_equal(config.font.icon_height_scale, 1.0f);
        check_true(config.renderer.damage_driven);
        check_false(config.renderer.linear_correction);
        check_equal(config.renderer.min_contrast, 1.0f);
        check_equal(config.renderer.atlas_size, 4096);
        check_equal(config.surface.rows, 30);
        check_equal(config.surface.cols, 90);
        check_equal(config.surface.resize_wait_ms, 100);
        check_equal(config.surface.scrollback_lines, 1000);
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas"), 0, &config, &error), CLEARTTY_OK);
        check_equal(config.font.weight, 400);
        check_equal(config.surface.cols, 120);
        check_equal(config.generation, 0);
    }

    it("resolves the added correction option through reflection and preserves boolean policy") {
        cleartty_config config;
        cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_cstr(
            "[font]\nfamily=Consolas\n[renderer]\nlinear_correction=true\nlinear_correction=false\nlinear_correction=true"),
            7, &config, &error), CLEARTTY_OK);
        check_true(config.renderer.linear_correction);
        check_equal(config_load_text(vstr_from_cstr("[renderer]\nlinear_correction=1"),
            8, &config, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INVALID_VALUE);
        check_equal(error.line, (size_t)2u);
        check_true(config.renderer.linear_correction);
        check_equal(config.generation, 7);
    }

    it("reports range errors at the value and preserves the entire published object") {
        const struct { const char *source; const char *token; } cases[] = {
            {"[font]\nsize_pt=3.99", "3.99"}, {"[font]\nsize_pt=96.01", "96.01"},
            {"[font]\nweight=99", "99"}, {"[font]\nweight=1001", "1001"},
            {"[font]\nicon_height_scale=0", "0"},
            {"[font]\nicon_height_scale=0.249", "0.249"},
            {"[font]\nicon_height_scale=2.001", "2.001"},
            {"[renderer]\nmin_contrast=0.99", "0.99"}, {"[renderer]\nmin_contrast=21.01", "21.01"},
            {"[renderer]\natlas_size=255", "255"}, {"[renderer]\natlas_size=4097", "4097"},
            {"[surface]\nrows=0", "0"}, {"[surface]\nrows=4097", "4097"},
            {"[surface]\ncols=0", "0"}, {"[surface]\ncols=4097", "4097"},
            {"[surface]\nresize_wait_ms=-1", "-1"}, {"[surface]\nresize_wait_ms=5001", "5001"},
            {"[surface]\nscrollback_lines=-1", "-1"}, {"[surface]\nscrollback_lines=10001", "10001"}
        };
        cleartty_config config;
        cleartty_config_diagnostic error;
        unsigned char before[sizeof(config)];
        size_t index;
        cleartty_config_defaults(&config);
        config.generation = 77;
        memcpy(before, &config, sizeof(config));
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            info("input: %s", cases[index].source);
            check_equal(config_load_text(vstr_from_cstr(cases[index].source),
                78, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(error.kind, CLEARTTY_CONFIG_ERROR_RANGE);
            check_equal(error.line, (size_t)2u);
            check_true(vstr_eq(error.token, vstr_from_cstr(cases[index].token)));
            check_equal(memcmp(&config, before, sizeof(config)), 0);
        }
    }

    it("rejects unknown sections and fields without treating root metadata as configuration") {
        const struct { const char *source; cleartty_config_error_kind kind; const char *token; size_t line; } cases[] = {
            {"[generation]", CLEARTTY_CONFIG_ERROR_UNKNOWN_SECTION, "generation", 1u},
            {"[]", CLEARTTY_CONFIG_ERROR_SYNTAX, "[]", 1u},
            {"[font]\nrows=10", CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY, "rows", 2u},
            {"[renderer]\nweight=600", CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY, "weight", 2u},
            {"[surface]\ngeneration=5", CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY, "generation", 2u},
            {"[surface]\ncols.extra=2", CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY, "cols.extra", 2u},
            {"weight=600", CLEARTTY_CONFIG_ERROR_SYNTAX, "weight", 1u}
        };
        size_t index;
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            cleartty_config config;
            cleartty_config_diagnostic error;
            unsigned char before[sizeof(config)];
            info("input: %s", cases[index].source);
            cleartty_config_defaults(&config);
            memcpy(before, &config, sizeof(config));
            check_equal(config_load_text(vstr_from_cstr(cases[index].source),
                5, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(error.kind, cases[index].kind);
            check_equal(error.line, cases[index].line);
            check_true(vstr_eq(error.token, vstr_from_cstr(cases[index].token)));
            check_equal(memcmp(&config, before, sizeof(config)), 0);
        }
    }

    it("keeps scalar grammar and late-error rollback independent of field lookup") {
        const struct { const char *source; const char *token; } cases[] = {
            {"[font]\nligatures=1", "1"}, {"[renderer]\ndamage_driven=True", "True"},
            {"[surface]\nrows=1.0", "1.0"}, {"[surface]\ncols=+12", "+12"},
            {"[font]\nweight=2147483648", "2147483648"},
            {"[font]\nweight=-2147483649", "-2147483649"},
            {"[font]\nweight=-", "-"}, {"[font]\nsize_pt=1e1", "1e1"},
            {"[font]\nsize_pt=-12", "-12"}, {"[renderer]\nmin_contrast=1.2.3", "1.2.3"},
            {"[font]\nicon_height_scale=nan", "nan"},
            {"[font]\nicon_height_scale=inf", "inf"},
            {"[font]\nicon_height_scale=-1", "-1"},
            {"[font]\nicon_height_scale=small", "small"}
        };
        size_t index;
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            cleartty_config config;
            cleartty_config_diagnostic error;
            unsigned char before[sizeof(config)];
            info("input: %s", cases[index].source);
            check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[surface]\ncols=80"),
                8, &config, &error), CLEARTTY_OK);
            memcpy(before, &config, sizeof(config));
            check_equal(config_load_text(vstr_from_cstr(cases[index].source),
                9, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(error.kind, CLEARTTY_CONFIG_ERROR_INVALID_VALUE);
            check_equal(error.line, (size_t)2u);
            check_true(vstr_eq(error.token, vstr_from_cstr(cases[index].token)));
            check_equal(memcmp(&config, before, sizeof(config)), 0);
        }
        {
            cleartty_config config;
            cleartty_config_diagnostic error;
            unsigned char before[sizeof(config)];
            const char source[] = "[font]\nweight=700\n[renderer]\ndamage_driven=false\n[surface]\ncols=0";
            cleartty_config_defaults(&config);
            memcpy(before, &config, sizeof(config));
            check_equal(config_load_text(vstr_from_cstr(source), 9, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(error.kind, CLEARTTY_CONFIG_ERROR_RANGE);
            check_equal(error.line, (size_t)6u);
            check_equal(error.token.data, source + sizeof(source) - 2u);
            check_equal(error.token.len, (size_t)1u);
            check_equal(memcmp(&config, before, sizeof(config)), 0);
        }
    }

    it("looks up bounded keys without accepting embedded NUL suffixes") {
        const char source[] = "[surface]\ncols\0extra=90";
        cleartty_config config;
        cleartty_config_diagnostic error;
        cleartty_config_defaults(&config);
        check_equal(config_load_text(vstr_from_buf(source, sizeof(source) - 1u),
            2, &config, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_NONE);
        check_equal(error.line, (size_t)0u); check_equal(error.path.data, "/memory/config.ini");
        check_equal(config.surface.cols, 120);
        check_equal(config.generation, 0);
    }

    it("preserves syntax diagnostics for incomplete assignments") {
        const char *cases[] = {"[font]\nweight", "[font]\n=600", "[font]\nweight=", "[font]\n[renderer"};
        size_t index;
        for (index = 0u; index < sizeof(cases) / sizeof(cases[0]); ++index) {
            cleartty_config config;
            cleartty_config_diagnostic error;
            cleartty_config_defaults(&config);
            info("input: %s", cases[index]);
            check_equal(config_load_text(vstr_from_cstr(cases[index]), 1, &config, &error), CLEARTTY_INVALID_DATA);
            check_equal(error.kind, index == 2u ? CLEARTTY_CONFIG_ERROR_INVALID_VALUE : CLEARTTY_CONFIG_ERROR_SYNTAX);
            check_equal(error.line, (size_t)2u);
            check_equal(error.token.data, index == 2u ? "" : cases[index]+7u);
            check_equal(config.generation, 0);
        }
    }

    it("rejects invalid owning-loader arguments before changing outputs") {
        cleartty_config config, before; cleartty_config_defaults(&config); before = config;
        cleartty_config_source *owner = NULL;
        cleartty_config_diagnostic error = {0};
        vstr input = vstr_from_cstr("[font]\nfamily=Consolas");
        vstr path = vstr_from_cstr("/memory/config.ini");
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),path, -1, config_text_reader, &input, &config, &owner, &error), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),path, 1, config_text_reader, &input, NULL, &owner, &error), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),path, 1, config_text_reader, &input, &config, &owner, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),path, 1, NULL, &input, &config, &owner, &error), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),path, 1, config_text_reader, &input, &config, NULL, &error), CLEARTTY_INVALID_ARGUMENT);
        check_equal(memcmp(&config, &before, sizeof(config)), 0); check_null(owner);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_NONE); check_equal(error.line, (size_t)0u);
        check_null(error.token.data); check_null(error.path.data);
    }

    it("validates the configurable scrollback capacity transactionally") {
        cleartty_config config;
        cleartty_config_diagnostic error;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[surface]\nscrollback_lines=0"),
                                     1, &config, &error), CLEARTTY_OK);
        check_equal(config.surface.scrollback_lines, 0);
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[surface]\nscrollback_lines=10000"),
                                     2, &config, &error), CLEARTTY_OK);
        check_equal(config.surface.scrollback_lines, 10000);
        check_equal(config_load_text(vstr_from_cstr("[surface]\nscrollback_lines=10001"),
                                     3, &config, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_RANGE);
        check_equal(config.surface.scrollback_lines, 10000);
        check_equal(config.generation, 2);
    }

    it("fails closed on unknown keys without publishing a partial value") {
        const char source[] = "[font]\nunknown = 1\n";
        cleartty_config config;
        cleartty_config before;
        cleartty_config_diagnostic error;
        cleartty_config_defaults(&config);
        before = config;
        check_equal(config_load_text(vstr_from_buf(source, sizeof(source) - 1u), 1u,
                                     &config, &error), CLEARTTY_INVALID_DATA);
        check_equal(error.kind, CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY);
        check_equal(error.line, (size_t)2u);
        check_equal(config.generation, before.generation);
        check_equal(config.font.weight, before.font.weight);
    }

    it("owns and validates the explicit ordered font coverage list and its live policy") {
        cleartty_config config; cleartty_config_diagnostic error; cleartty_font_families names;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\nfallback_families=\"SimSun, Segoe UI Emoji\""),1,&config,&error),CLEARTTY_OK);
        check_equal(cleartty_font_families_parse(config.font.fallback_families,&names),CLEARTTY_OK);
        check_equal(names.count,(size_t)2u); check_true(vstr_eq(names.names[0],vstr_from_cstr("SimSun")) != 0);
        check_true(vstr_eq(names.names[1],vstr_from_cstr("Segoe UI Emoji")) != 0);
        cleartty_config changed = config; changed.font.fallback_families = vstr_from_cstr("Microsoft YaHei UI");
        vstr field = {0}; check_equal(cleartty_config_check_reload(&config,&changed,&field),CLEARTTY_OK);
        const char *bad[] = {"SimSun,", ",SimSun", "SimSun,,Consolas", "SimSun,SimSun", "none,SimSun", " ", "a,b,c,d,e,f,g,h"};
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            tstr text = tstr_format("[font]\nfamily=Consolas\nfallback_families=\"{}\"",bad[i]); check_not_null(text);
            cleartty_status status = config_load_text(tstr_to_v(text),2,&config,&error); tstr_free(text);
            check_equal(status,CLEARTTY_INVALID_DATA); check_equal(error.line,(size_t)3u); check_equal(config.generation,1);
        }
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\nfallback_families=none"),2,&config,&error),CLEARTTY_OK);
        check_equal(cleartty_font_families_parse(config.font.fallback_families,&names),CLEARTTY_OK); check_equal(names.count,(size_t)0u);
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\nfallback_file=symbols.ttf\nfallback_families=a,b,c,d,e,f"),3,&config,&error),CLEARTTY_OK);
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\nfallback_file=symbols.ttf\nfallback_families=a,b,c,d,e,f,g"),4,&config,&error),CLEARTTY_INVALID_DATA);
        check_equal(cleartty_font_families_parse(vstr_from_cstr("a,b,c,d,e,f,g"),&names),CLEARTTY_OK); check_equal(names.count,(size_t)7u);
        cleartty_font_families before = names;
        check_equal(cleartty_font_families_parse(vstr_from_cstr("SimSun\n"),&names),CLEARTTY_INVALID_DATA);
        check_equal(&names,&before,sizeof(names));
    }
    it("publishes valid CMeta views for every section") {
        check_true(cmeta_data_desc_valid(cleartty_font_config_data()));
        check_true(cmeta_data_desc_valid(cleartty_renderer_config_data()));
        check_true(cmeta_data_desc_valid(cleartty_surface_config_data()));
        check_true(cmeta_data_desc_valid(cleartty_app_config_data()));
        check_true(cmeta_data_desc_valid(cleartty_cursor_config_data()));
        check_true(cmeta_data_desc_valid(cleartty_colors_config_data()));
        check_true(cmeta_data_desc_valid(cleartty_palette_config_data()));
        check_true(cmeta_data_desc_valid(cleartty_config_data()));
    }
    it("admits explicit live configuration watching and rejects invalid notification limits") {
        cleartty_config config, before; cleartty_config_diagnostic error;
        cleartty_config_defaults(&config);
        check_false(config.app.watch_config); check_equal(config.app.watch_debounce_ms,200);
        check_equal(config.app.watch_directories_max,128);
        before = config;
        check_equal(config_load_text(vstr_from_cstr("[font]\nfamily=Consolas\n[app]\nwatch_config=true\nwatch_debounce_ms=0\nwatch_directories_max=4096\n"),3,&config,&error),CLEARTTY_OK);
        check_true(config.app.watch_config); check_equal(config.app.watch_debounce_ms,0);
        check_equal(config.app.watch_directories_max,4096);
        vstr field = vstr_from_cstr("unchanged");
        check_equal(cleartty_config_check_reload(&before,&config,&field),CLEARTTY_OK);
        check_true(vstr_eq(field,vstr_from_cstr("unchanged")));
        const char *invalid[] = {"watch_config=maybe","watch_debounce_ms=-1","watch_debounce_ms=5001",
            "watch_directories_max=0","watch_directories_max=4097"};
        for (size_t i = 0u; i < sizeof(invalid)/sizeof(*invalid); ++i) {
            tstr text = tstr_format("[font]\nfamily=Consolas\n[app]\n{}\n",invalid[i]); check_not_null(text);
            cleartty_status status = config_load_text(tstr_to_v(text),4,&config,&error); tstr_free(text);
            check_equal(status,CLEARTTY_INVALID_DATA); check_equal(config.generation,3);
            check_true(config.app.watch_config); check_equal(config.app.watch_debounce_ms,0);
        }
    }

    it("validates the explicit startup-only per-tab pane quota") {
        cleartty_config config; cleartty_config_diagnostic error;
        cleartty_config_defaults(&config); check_equal(config.limits.panes_per_tab_max, UINT64_C(0));
        const char *valid[] = {"1", "32"};
        for (size_t i = 0u; i < 2u; ++i) {
            tstr text = tstr_format("[font]\nfamily=Consolas\n[limits]\npanes_per_tab_max={}", valid[i]); check_not_null(text);
            cleartty_status status = config_load_text(tstr_to_v(text), 1u, &config, &error);
            tstr_free(text); check_equal(status, CLEARTTY_OK);
            check_equal(config.limits.panes_per_tab_max, i == 0u ? UINT64_C(1) : UINT64_C(32));
        }
        const char *invalid[] = {"0", "33", "18446744073709551616"};
        for (size_t i = 0u; i < 3u; ++i) {
            tstr text = tstr_format("[font]\nfamily=Consolas\n[limits]\npanes_per_tab_max={}", invalid[i]); check_not_null(text);
            cleartty_status status = config_load_text(tstr_to_v(text), 2u, &config, &error);
            tstr_free(text); check_equal(status, CLEARTTY_INVALID_DATA);
            check_equal(config.limits.panes_per_tab_max, UINT64_C(32));
        }
        cleartty_config changed = config; changed.limits.panes_per_tab_max = 16u; vstr field = {0};
        check_equal(cleartty_config_check_reload(&config, &changed, &field), CLEARTTY_INVALID_STATE);
        check_true(vstr_eq(field, vstr_from_cstr("limits.panes_per_tab_max")) != 0);
    }
}
