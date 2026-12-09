#include <cleartty/workspace_capture.h>
#include <tinytest.h>
#include <core/fmt.h>
#include <string.h>

#include "workspace_source_fixture.h"
#include "allocation_fixture.h"

suite("portable workspace capture controller") {
    static capture_fixture f;
    static cleartty_workspace_source source;
    static cleartty_workspace *saved, *decoded;
    static cleartty_owned_bytes bytes;
    static allocation_probe probe,foreign;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        foreign = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        f = (capture_fixture){.windows = 2u, .tabs = 2u, .active = 1u};
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"), 17, capture_read, &f,
            &f.config, &f.source, &f.diagnostic), CLEARTTY_OK);
        const cleartty_keybind key = {'C', CLEARTTY_MOD_CONTROL, CLEARTTY_ACTION_COPY};
        check_equal(cleartty_keybind_table_init(&f.keys, &key, 1u), CLEARTTY_OK);
        source = cleartty_workspace_source_bind(&f, &fixture_source_vtable);
    }
    after_each() {
        cleartty_config_source_destroy(f.source); cleartty_config_diagnostic_destroy(&f.diagnostic);
        cleartty_workspace_destroy(saved); saved = NULL; cleartty_workspace_destroy(decoded); decoded = NULL;
        cleartty_owned_bytes_destroy(&bytes); bytes=(cleartty_owned_bytes){0};
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
        check_equal(foreign.used, (size_t)0u); check_equal(foreign.live, (size_t)0u);
    }
    it("rejects absent allocators before callbacks or output mutation") {
        stl_allocator absent = {0};
        check_equal(cleartty_workspace_create(absent, &saved), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_workspace_capture(absent, source, 0u, &saved), CLEARTTY_INVALID_ARGUMENT);
        vstr empty = {0};
        check_equal(cleartty_workspace_decode(absent, empty, &saved), CLEARTTY_INVALID_ARGUMENT);
        check_null(saved); check_equal(f.calls, 0u);
    }
    it("copies allocator descriptors and releases validation scratch before returning") {
        f.windows = f.tabs = 1u; f.active = 0u;
        stl_allocator selected = allocation_probe_allocator(&probe);
        check_equal(cleartty_workspace_capture(selected, source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
        selected = (stl_allocator){0};
        check_null(selected.allocate); check_greater(probe.used, (size_t)0u);
        size_t retained = probe.used, calls = probe.calls;
        check_equal(cleartty_workspace_validate(saved), CLEARTTY_OK);
        check_greater(probe.calls, calls); check_equal(probe.used, retained);
        check_greater(probe.peak, retained);
        check_equal(cleartty_workspace_encode(cleartty_heap_allocator(),saved, &bytes), CLEARTTY_OK);
        check_equal(probe.used, retained);
    }
    for (unsigned target=0u;target<2u;++target) {
    it("rejects provider ownership outside the requested domain and releases the actual owners target=%u",target) {
        f.windows=f.tabs=1u; f.active=0u; f.foreign_allocator=allocation_probe_allocator(&foreign);
        f.wrong_pane_allocator=target==0u; f.wrong_path_allocator=target==1u;
        check_equal(cleartty_workspace_capture(allocation_probe_allocator(&probe),source,CLEARTTY_WORKSPACE_MAX_BYTES,&saved),CLEARTTY_INVALID_DATA);
        check_null(saved); check_greater(foreign.calls,(size_t)0u);
        check_equal(foreign.used,(size_t)0u); check_equal(probe.used,(size_t)0u);
    }
    it("rejects a malformed successful provider view without dereferencing its missing bytes target=%u",target) {
        f.windows=f.tabs=1u; f.active=0u;
        f.invalid_pane_view=target==0u; f.invalid_path_view=target==1u;
        check_equal(cleartty_workspace_capture(allocation_probe_allocator(&probe),source,CLEARTTY_WORKSPACE_MAX_BYTES,&saved),CLEARTTY_INVALID_DATA);
        check_null(saved); check_equal(probe.used,(size_t)0u);
    }
    }
    it("encodes to one exact selected owner that survives graph and provider retirement") {
        f.windows=f.tabs=1u; f.active=0u;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(),source,CLEARTTY_WORKSPACE_MAX_BYTES,&saved),CLEARTTY_OK);
        stl_allocator selected=allocation_probe_allocator(&probe);
        check_equal(cleartty_workspace_encode(selected,saved,&bytes),CLEARTTY_OK);
        check_equal(probe.calls,(size_t)1u); check_equal(probe.used,bytes.bytes.len+1u); check_equal(probe.live,(size_t)1u);
        check_true(bytes.allocator.context==&probe); size_t length=bytes.bytes.len;
        cleartty_workspace_destroy(saved); saved=NULL; cleartty_config_source_destroy(f.source); f.source=NULL;
        memset(f.scratch,'!',sizeof(f.scratch));
        check_equal(cleartty_workspace_decode(cleartty_heap_allocator(),bytes.bytes,&decoded),CLEARTTY_OK);
        check_equal(decoded->windows[0].command.bytes.data,"root shell"); check_equal(probe.used,length+1u);
    }
    it("rejects selected encoding refusal and one byte short capacity without changing output or graph") {
        f.windows=f.tabs=1u; f.active=0u;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(),source,CLEARTTY_WORKSPACE_MAX_BYTES,&saved),CLEARTTY_OK);
        stl_allocator selected=allocation_probe_allocator(&probe);
        check_equal(cleartty_workspace_encode(selected,saved,&bytes),CLEARTTY_OK); size_t required=bytes.bytes.len+1u;
        cleartty_owned_bytes_destroy(&bytes);
        const stl_status failures[]={STL_OUT_OF_MEMORY,STL_CAPACITY_EXCEEDED};
        const cleartty_status expected[]={CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED};
        for (size_t i=0u;i<2u;++i) {
            size_t calls=probe.calls; probe.fail_at=calls+1u; probe.failure=failures[i];
            check_equal(cleartty_workspace_encode(selected,saved,&bytes),expected[i]);
            check_equal(probe.calls,calls+1u); check_null(bytes.bytes.data); check_equal(probe.used,(size_t)0u);
            check_equal(cleartty_workspace_validate(saved),CLEARTTY_OK);
        }
        probe.fail_at=0u; probe.limit=required-1u;
        check_equal(cleartty_workspace_encode(selected,saved,&bytes),CLEARTTY_CAPACITY_EXCEEDED); check_null(bytes.bytes.data);
        probe.limit=required;
        check_equal(cleartty_workspace_encode(selected,saved,&bytes),CLEARTTY_OK); check_equal(probe.used,required);
    }
    it("admits encoder allocator empty output and graph before selected allocation") {
        f.windows=f.tabs=1u; f.active=0u;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(),source,CLEARTTY_WORKSPACE_MAX_BYTES,&saved),CLEARTTY_OK);
        stl_allocator selected=allocation_probe_allocator(&probe),missing={0};
        check_equal(cleartty_workspace_encode(missing,saved,&bytes),CLEARTTY_INVALID_ARGUMENT);
        saved->active_window=saved->window_count;
        check_equal(cleartty_workspace_encode(selected,saved,&bytes),CLEARTTY_INVALID_DATA); check_equal(probe.calls,(size_t)0u);
        saved->active_window=0u;
        check_equal(cleartty_owned_bytes_copy(selected,vstr_from_cstr("existing"),CLEARTTY_WORKSPACE_MAX_BYTES,&bytes),CLEARTTY_OK);
        const char *original=bytes.bytes.data; size_t calls=probe.calls;
        check_equal(cleartty_workspace_encode(selected,saved,&bytes),CLEARTTY_INVALID_STATE);
        check_true(bytes.bytes.data==original); check_equal(bytes.bytes.data,"existing"); check_equal(probe.calls,calls);
    }
    it("admits the measured peak exactly and rejects one byte less without retaining a candidate") {
        f.windows = f.tabs = 1u; f.active = 0u;
        stl_allocator selected = allocation_probe_allocator(&probe);
        check_equal(cleartty_workspace_capture(selected, source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
        size_t peak = probe.peak; check_greater(peak, probe.used);
        cleartty_workspace_destroy(saved); saved = NULL;
        probe = (allocation_probe){.limit = peak};
        check_equal(cleartty_workspace_capture(selected, source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
        check_equal(probe.peak, peak); cleartty_workspace_destroy(saved); saved = NULL;
        probe = (allocation_probe){.limit = peak-1u};
        check_equal(cleartty_workspace_capture(selected, source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(saved); check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
    }
    it("propagates every capture metadata and validation scratch rejection without publication") {
        f.windows = f.tabs = 1u; f.active = 0u;
        stl_allocator selected = allocation_probe_allocator(&probe);
        check_equal(cleartty_workspace_capture(selected, source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
        size_t count = probe.calls; check_greater(count, (size_t)5u);
        cleartty_workspace_destroy(saved); saved = NULL;
        const stl_status failures[] = {STL_OUT_OF_MEMORY, STL_CAPACITY_EXCEEDED};
        const cleartty_status results[] = {CLEARTTY_OUT_OF_MEMORY, CLEARTTY_CAPACITY_EXCEEDED};
        for (unsigned k = 0u; k < 2u; ++k) for (size_t i = 1u; i <= count; ++i) {
            probe = (allocation_probe){.limit = SIZE_MAX, .failure = failures[k], .fail_at = i};
            check_equal(cleartty_workspace_capture(selected, source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), results[k]);
            check_null(saved); check_equal(probe.calls, i);
            check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
        }
    }
    it("decodes with the chosen owner and releases every partial graph and replay scratch on rejection") {
        f.windows = f.tabs = 1u; f.active = 0u;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
        check_equal(cleartty_workspace_encode(cleartty_heap_allocator(),saved, &bytes), CLEARTTY_OK);
        stl_allocator selected = allocation_probe_allocator(&probe);
        check_equal(cleartty_workspace_decode(selected, bytes.bytes, &decoded), CLEARTTY_OK);
        size_t count = probe.calls; check_greater(count, (size_t)5u);
        cleartty_workspace_destroy(decoded); decoded = NULL;
        const stl_status failures[] = {STL_OUT_OF_MEMORY, STL_CAPACITY_EXCEEDED};
        const cleartty_status results[] = {CLEARTTY_OUT_OF_MEMORY, CLEARTTY_CAPACITY_EXCEEDED};
        for (unsigned k = 0u; k < 2u; ++k) for (size_t i = 1u; i <= count; ++i) {
            probe = (allocation_probe){.limit = SIZE_MAX, .failure = failures[k], .fail_at = i};
            check_equal(cleartty_workspace_decode(selected, bytes.bytes, &decoded), results[k]);
            check_null(decoded); check_equal(probe.calls, i);
            check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
        }
        ((char *)bytes.bytes.data)[0] = '!'; probe.fail_at = 0u; size_t calls = probe.calls;
        check_equal(cleartty_workspace_decode(selected, bytes.bytes, &decoded), CLEARTTY_INVALID_DATA);
        check_equal(probe.calls, calls); check_null(decoded);
    }
    it("captures and roundtrips nine windows ten tabs each and more than eight Sessions per window") {
        f.windows = 9u; f.tabs = 10u; f.active = 8u;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
        check_equal(saved->window_count, UINT32_C(9)); check_equal(saved->active_window, UINT32_C(8));
        check_equal(saved->windows[8].tab_count, UINT32_C(10));
        check_equal(saved->windows[8].tabs[9].panes[2].transcript.bytes.data, "archive\n");
        check_true(saved->windows[8].tabs[0].panes[0].present);
        check_equal(cleartty_workspace_encode(cleartty_heap_allocator(),saved, &bytes), CLEARTTY_OK);
        check_equal(cleartty_workspace_decode(cleartty_heap_allocator(), bytes.bytes, &decoded), CLEARTTY_OK);
        check_equal(decoded->window_count, UINT32_C(9)); check_equal(decoded->windows[8].active_tab, UINT32_C(9));
        check_equal(decoded->windows[8].tabs[9].command.bytes.data, "child shell"); check_equal(f.reads, 1u);
    }
    it("captures native-free sparse panes focus zoom keys paths and independent configuration") {
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
        check_equal(saved->window_count, UINT32_C(2)); check_equal(saved->active_window, UINT32_C(1));
        check_equal(saved->windows[1].tab_count, UINT32_C(2)); check_equal(saved->windows[0].active_tab, UINT32_C(1));
        check_true(saved->windows[1].maximized); check_true(saved->windows[0].tabs[0].zoomed);
        check_true(saved->windows[0].tabs[0].panes[0].present); check_false(saved->windows[0].tabs[0].panes[1].present);
        check_equal(saved->windows[0].tabs[0].focused_pane, UINT32_C(2));
        check_equal(saved->windows[0].config_path.bytes.data, "/cfg/root.ini"); check_equal(saved->windows[0].keybind_path.bytes.data, "/cwd/keys.conf");
        check_equal(saved->windows[0].tabs[0].directory.bytes.data, "/cwd/.");
        check_equal(saved->windows[0].tabs[0].panes[0].directory.bytes.data,"/cwd/pane-0");
        check_equal(saved->windows[0].tabs[0].panes[2].directory.bytes.data,"/cwd/pane-2");
        check_equal(saved->windows[0].tabs[0].panes[2].transcript.bytes.data, "archive\n");
        check_equal(f.reads, 1u); f.keys.entries[0].action = CLEARTTY_ACTION_NONE;
        cleartty_config_source_destroy(f.source); f.source = NULL; memset(f.scratch, 0, sizeof(f.scratch));
        check_equal(saved->windows[0].keys.entries[0].action, CLEARTTY_ACTION_COPY);
        check_equal(saved->windows[0].tabs[0].command.bytes.data, "child shell");
        check_true(vstr_eq(saved->windows[1].config.font.family, vstr_from_cstr("Fixture")));
        check_equal(cleartty_workspace_encode(cleartty_heap_allocator(),saved, &bytes), CLEARTTY_OK);
        check_equal(cleartty_workspace_decode(cleartty_heap_allocator(), bytes.bytes, &decoded), CLEARTTY_OK);
        check_equal(decoded->windows[0].tabs[0].name.bytes.data, "name");
    }
    it("copies every view before the next callback can overwrite or destroy its storage") {
        f.windows = 1u; f.tabs = 1u; f.active = 0u; f.expire = true; f.drop_source = true;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
        check_null(f.source);
        check_equal(saved->windows[0].command.bytes.data, "root shell"); check_equal(saved->windows[0].keybind_path.bytes.data, "/cwd/keys.conf");
        check_equal(saved->windows[0].tabs[0].name.bytes.data, "name"); check_equal(saved->windows[0].tabs[0].profile.bytes.data, "profile");
        check_equal(saved->windows[0].tabs[0].command.bytes.data, "child shell"); check_equal(saved->windows[0].tabs[0].directory.bytes.data, "/cwd/.");
        check_equal(saved->windows[0].tabs[0].title.bytes.data, "title");
    }
    it("propagates every callback failure and destroys partial owned outputs without consuming the provider") {
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
        unsigned calls = f.calls; cleartty_workspace_destroy(saved); saved = NULL;
        for (unsigned i = 1u; i <= calls; ++i) {
            f.calls = 0u; f.fail_at = i; f.partial_error = true;
            check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_IO_ERROR);
            check_null(saved); check_equal(f.calls, i); check_equal(cleartty_config_source_file_count(f.source), (size_t)1u);
        }
        f.fail_at = 0u;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_OK);
    }
    it("admits an exact byte allowance and rejects one-over even if a provider ignores it") {
        f.windows = 1u; f.tabs = 1u; f.active = 0u;
        f.empty_directory = true;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, 16u, &saved), CLEARTTY_OK); check_equal(f.remaining_seen, (size_t)0u);
        check_equal(saved->windows[0].tabs[0].directory.bytes.data, "/cwd");
        cleartty_workspace_destroy(saved); saved = NULL;
        f.ignore_allowance = true;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, 15u, &saved), CLEARTTY_CAPACITY_EXCEEDED); check_null(saved);
        f.empty = true;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, 0u, &saved), CLEARTTY_OK);
        check_equal(saved->windows[0].tabs[0].panes[2].transcript.bytes.len, (size_t)0u);
    }
    for (unsigned fault = 1u; fault <= 5u; ++fault) {
    it("rejects missing invalid oversized and absent-pane directories without a partial graph fault=%u",fault) {
        f.windows = 1u; f.tabs = 1u; f.active = 0u; f.directory_fault = fault;
        check_equal(cleartty_workspace_capture(allocation_probe_allocator(&probe),source,CLEARTTY_WORKSPACE_MAX_BYTES,&saved),
            fault == 3u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA);
        check_null(saved); check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
    }
    }
    it("rejects bad interfaces counts and hidden sessions before publishing a graph") {
        cleartty_workspace_source invalid = {0};
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), invalid, 0u, &saved), CLEARTTY_INVALID_ARGUMENT); check_equal(f.calls, 0u);
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, (size_t)CLEARTTY_WORKSPACE_MAX_BYTES+1u, &saved), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, 0u, NULL), CLEARTTY_INVALID_ARGUMENT); check_equal(f.calls, 0u);
        f.windows = UINT32_MAX;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, 0u, &saved), CLEARTTY_CAPACITY_EXCEEDED); check_equal(f.calls, 1u);
        f.windows = 1u; f.active = 1u;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, 0u, &saved), CLEARTTY_INVALID_DATA);
        f.active = 0u; f.tabs = UINT32_MAX; f.pane_calls = 0u;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, 0u, &saved), CLEARTTY_CAPACITY_EXCEEDED); check_equal(f.pane_calls, 0u);
        f.tabs = 1u; f.ghost = true;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_INVALID_DATA); check_null(saved);
        f.ghost = false; f.invalid_absent = true;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, CLEARTTY_WORKSPACE_MAX_BYTES, &saved), CLEARTTY_INVALID_DATA); check_null(saved);
        f.invalid_absent = false;
        check_equal(cleartty_workspace_create(cleartty_heap_allocator(), &saved), CLEARTTY_OK);
        unsigned previous = f.calls;
        check_equal(cleartty_workspace_capture(cleartty_heap_allocator(), source, 0u, &saved), CLEARTTY_INVALID_STATE); check_equal(f.calls, previous);
    }
}
