#include <cleartty/workspace.h>
#include <tinytest.h>
#include "allocation_fixture.h"

static gty_status populate_storage(const stl_allocator *allocator, gty_workspace **out) {
    gty_status status = gty_workspace_create(*allocator, out);
    if (status == GTY_OK) status = gty_workspace_grow_windows(*out, 1u);
    if (status == GTY_OK) status = gty_workspace_grow_tabs(*out, 0u, 1u);
    if (status == GTY_OK) {
        status=gty_owned_bytes_copy(*allocator,vstr_from_cstr("uniquely owned payload"),GTY_WORKSPACE_MAX_BYTES,&(*out)->windows[0].tabs[0].name);
    }
    if (status == GTY_OK) status = gty_workspace_grow_windows(*out, 9u);
    if (status == GTY_OK) status = gty_workspace_grow_tabs(*out, 0u, 10u);
    return status;
}
suite("workspace metadata allocation and growth ownership") {
    static allocation_probe probe;
    static gty_workspace *graph;
    static stl_allocator allocator;
    before_each() { probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY}; allocator = allocation_probe_allocator(&probe); }
    after_each() {
        gty_workspace_destroy(graph); graph = NULL;
        check_equal(probe.used, (size_t)0u); probe = (allocation_probe){0};
    }
    it("moves nested owners through growth and destroys allocated extents despite invalid public counts") {
        check_equal(populate_storage(&allocator, &graph), GTY_OK);
        check_equal(graph->window_count, UINT32_C(9)); check_equal(graph->windows[0].tab_count, UINT32_C(10));
        check_equal(graph->windows[0].tabs[0].name.bytes.data, "uniquely owned payload");
        check_equal(gty_workspace_grow_windows(graph, 8u), GTY_INVALID_STATE);
        check_equal(gty_workspace_grow_tabs(graph, 0u, 9u), GTY_INVALID_STATE);
        graph->windows[0].tab_count = UINT32_MAX; graph->window_count = UINT32_MAX;
        check_equal(gty_workspace_validate(graph), GTY_INVALID_DATA);
        /* Teardown walks actual private extents and frees the one payload. */
    }
    it("preserves existing record addresses and owned payloads on failed growth") {
        check_equal(gty_workspace_create(allocator, &graph), GTY_OK);
        check_equal(gty_workspace_grow_windows(graph, 1u), GTY_OK);
        check_equal(gty_workspace_grow_tabs(graph, 0u, 1u), GTY_OK);
        check_equal(gty_owned_bytes_copy(allocator,vstr_from_cstr("retained"),GTY_WORKSPACE_MAX_BYTES,&graph->windows[0].tabs[0].name),GTY_OK);
        gty_workspace_window *windows = graph->windows; gty_workspace_tab *tabs = windows[0].tabs;
        size_t bytes = probe.used;
        probe.fail_at = probe.calls+1u;
        check_equal(gty_workspace_grow_windows(graph, 9u), GTY_OUT_OF_MEMORY);
        check_true(graph->windows == windows); check_equal(graph->window_count, UINT32_C(1));
        check_equal(probe.used, bytes); check_equal(tabs[0].name.bytes.data, "retained");
        probe.fail_at = probe.calls+1u;
        check_equal(gty_workspace_grow_tabs(graph, 0u, 10u), GTY_OUT_OF_MEMORY);
        check_true(graph->windows[0].tabs == tabs); check_equal(graph->windows[0].tab_count, UINT32_C(1));
        check_equal(probe.used, bytes); check_equal(tabs[0].name.bytes.data, "retained");
    }
    it("releases every partial allocation when each metadata construction or relocation point fails") {
        check_equal(populate_storage(&allocator, &graph), GTY_OK);
        size_t calls = probe.calls; gty_workspace_destroy(graph); graph = NULL;
        check_equal(probe.used, (size_t)0u);
        for (size_t i = 1u; i <= calls; ++i) {
            probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY, .fail_at = i};
            check_equal(populate_storage(&allocator, &graph), GTY_OUT_OF_MEMORY);
            gty_workspace_destroy(graph); graph = NULL; check_equal(probe.used, (size_t)0u);
        }
    }
    it("rejects metadata-domain overflow before allocating and preserves empty or existing outputs") {
        check_equal(gty_workspace_create(allocator, &graph), GTY_OK);
        size_t calls = probe.calls;
        check_equal(gty_workspace_grow_windows(graph, UINT32_MAX), GTY_CAPACITY_EXCEEDED);
        check_equal(probe.calls, calls); check_equal(graph->window_count, UINT32_C(0)); check_null(graph->windows);
        check_equal(gty_workspace_grow_windows(graph, 1u), GTY_OK); calls = probe.calls;
        check_equal(gty_workspace_grow_tabs(graph, 0u, UINT32_MAX), GTY_CAPACITY_EXCEEDED);
        check_equal(probe.calls, calls); check_equal(graph->windows[0].tab_count, UINT32_C(0));
        check_equal(gty_workspace_grow_windows(graph, 0u), GTY_INVALID_ARGUMENT);
        check_equal(gty_workspace_grow_tabs(graph, 1u, 1u), GTY_INVALID_STATE);
        check_equal(gty_workspace_create(allocator, &graph), GTY_INVALID_STATE);
    }
}
