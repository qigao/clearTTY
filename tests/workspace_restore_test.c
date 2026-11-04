#include <cleartty/workspace_restore.h>
#include <cleartty/workspace_capture.h>
#include <cleartty/transcript.h>
#include <tinytest.h>
#include "workspace_data_fixture.h"
#include <string.h>
#include "workspace_source_fixture.h"
#include "allocation_fixture.h"

enum { RESTORE_TEST_WINDOWS = 10, RESTORE_TEST_TABS = 12, RESTORE_TEST_EVENTS = 512 };
enum restore_event_kind { RESTORE_INIT, RESTORE_SURFACE, RESTORE_TAB, RESTORE_PANE,
    RESTORE_ACTIVATE, RESTORE_PUBLISH, RESTORE_FOCUS };
typedef struct restore_event { unsigned kind; uint32_t window, tab, pane; } restore_event;
typedef struct restore_fixture {
    const gty_workspace *saved;
    restore_event events[RESTORE_TEST_EVENTS];
    tstr resources[RESTORE_TEST_EVENTS]; /* Fake target owners, including partial allocation. */
    gty_pane_rect panes[RESTORE_TEST_WINDOWS][RESTORE_TEST_TABS][GTY_SPLIT_MAX_PANES];
    gty_restore_grid grids[RESTORE_TEST_WINDOWS];
    unsigned calls, fail_at, freed;
    gty_status failure;
} restore_fixture;

static gty_status restore_read(void *self, vstr parent, vstr name, size_t limit, gty_config_file *out) {
    (void)self; (void)parent; (void)name; (void)limit;
    gty_config_file file = {.device = 1u, .object = 2u};
    file.path = vstr_from_cstr("/cfg/root.ini"); file.text = vstr_from_cstr("[font]\nfamily=Fixture\n[surface]\nscrollback_lines=0\n");
    return gty_config_file_copy(gty_heap_allocator(),&file,out);
}
static void restore_close(restore_fixture *f) {
    for (unsigned i = 0u; i < f->calls; ++i) if (f->resources[i] != NULL) {
        tstr_free(f->resources[i]); f->resources[i] = NULL; ++f->freed;
    }
}
static void restore_reset(restore_fixture *f, const gty_workspace *saved) {
    restore_close(f);
    *f = (restore_fixture){.saved = saved, .failure = GTY_IO_ERROR, .grids = {{11u, 7u, 0u}, {13u, 9u, 0u}}};
}
static gty_status restore_enter(restore_fixture *f, unsigned kind, uint32_t window, uint32_t tab, uint32_t pane) {
    check_less(f->calls, (unsigned)RESTORE_TEST_EVENTS);
    f->events[f->calls] = (restore_event){kind, window, tab, pane};
    f->resources[f->calls] = tstr_dup("owned target resource"); check_not_null(f->resources[f->calls]);
    ++f->calls;
    return f->calls == f->fail_at ? f->failure : GTY_OK;
}
static gty_status restore_initialize(void *self, const gty_restore_window *request) {
    restore_fixture *f = self;
    check_true(request->saved == &f->saved->windows[request->index]);
    return restore_enter(f, RESTORE_INIT, request->index, 0u, 0u);
}
static gty_status restore_surface(void *self, const gty_restore_window *request, gty_restore_grid *out) {
    restore_fixture *f = self;
    check_true(request->saved == &f->saved->windows[request->index]);
    gty_status status = restore_enter(f, RESTORE_SURFACE, request->index, 0u, 0u);
    *out = f->grids[request->index]; /* Deliberately also written on failure. */
    return status;
}
static gty_status restore_tab(void *self, const gty_restore_tab *request) {
    restore_fixture *f = self;
    check_true(request->saved == &f->saved->windows[request->window].tabs[request->index]);
    return restore_enter(f, RESTORE_TAB, request->window, request->index, 0u);
}
static gty_status restore_pane(void *self, const gty_restore_pane *request) {
    restore_fixture *f = self;
    check_true(request->saved == &f->saved->windows[request->window].tabs[request->tab].panes[request->rect.pane]);
    check_not_null(request->saved->directory.bytes.data);
    f->panes[request->window][request->tab][request->rect.pane] = request->rect;
    return restore_enter(f, RESTORE_PANE, request->window, request->tab, request->rect.pane);
}
static gty_status restore_activate(void *self, const gty_restore_window *request) {
    restore_fixture *f = self;
    check_true(request->saved == &f->saved->windows[request->index]);
    return restore_enter(f, RESTORE_ACTIVATE, request->index, 0u, 0u);
}
static gty_status restore_publish(void *self, uint32_t index) { return restore_enter(self, RESTORE_PUBLISH, index, 0u, 0u); }
static gty_status restore_focus(void *self, uint32_t index) { return restore_enter(self, RESTORE_FOCUS, index, 0u, 0u); }
CMETA_IMPLEMENTS(gty_workspace_restore_target, restore_target, 0u, .initialize = restore_initialize,
    .surface = restore_surface, .tab = restore_tab, .pane = restore_pane,
    .activate = restore_activate, .publish = restore_publish, .focus = restore_focus);

static const restore_event expected_events[] = {
    {RESTORE_INIT, 0u, 0u, 0u}, {RESTORE_INIT, 1u, 0u, 0u},
    {RESTORE_SURFACE, 0u, 0u, 0u}, {RESTORE_SURFACE, 1u, 0u, 0u},
    {RESTORE_TAB, 0u, 0u, 0u}, {RESTORE_PANE, 0u, 0u, 0u}, {RESTORE_PANE, 0u, 0u, 2u},
    {RESTORE_TAB, 0u, 1u, 0u}, {RESTORE_PANE, 0u, 1u, 3u}, {RESTORE_ACTIVATE, 0u, 0u, 0u},
    {RESTORE_TAB, 1u, 0u, 0u}, {RESTORE_PANE, 1u, 0u, 0u}, {RESTORE_PANE, 1u, 0u, 2u},
    {RESTORE_TAB, 1u, 1u, 0u}, {RESTORE_PANE, 1u, 1u, 3u}, {RESTORE_ACTIVATE, 1u, 0u, 0u},
    {RESTORE_PUBLISH, 0u, 0u, 0u}, {RESTORE_PUBLISH, 1u, 0u, 0u}, {RESTORE_FOCUS, 1u, 0u, 0u}
};
static void restore_check_prefix(const restore_fixture *f) {
    check_less_equal(f->calls, (unsigned)(sizeof(expected_events)/sizeof(*expected_events)));
    for (unsigned i = 0u; i < f->calls; ++i) {
        check_equal(f->events[i].kind, expected_events[i].kind);
        check_equal(f->events[i].window, expected_events[i].window);
        check_equal(f->events[i].tab, expected_events[i].tab);
        check_equal(f->events[i].pane, expected_events[i].pane);
    }
}

suite("portable workspace restore schedule") {
    static gty_workspace *saved;
    static gty_config_diagnostic diagnostic;
    static restore_fixture f;
    static gty_workspace_restore_target target;
    static gty_owned_bytes before, after;
    static gty_workspace *large, *fault_graph;
    static capture_fixture source_fixture;
    static allocation_probe allocations;
    before_each() {
        allocations = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        check_equal(gty_workspace_create(gty_heap_allocator(), &saved), GTY_OK);
        check_equal(gty_workspace_grow_windows(saved, 2u), GTY_OK); saved->active_window = 1u;
        for (unsigned i = 0u; i < 2u; ++i) {
            check_equal(gty_workspace_grow_tabs(saved, i, 2u), GTY_OK);
            gty_workspace_window *w = &saved->windows[i];
            w->cols = 81u; w->rows = 25u; w->width = 800u; w->height = 600u;
            w->active_tab = i == 0u ? 1u : 0u;
            w->command = workspace_test_take(tstr_dup("shell")); w->config_path = workspace_test_take(tstr_dup("/cfg/root.ini"));
            check_not_null(w->command.bytes.data); check_not_null(w->config_path.bytes.data);
            check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),vstr_from_cstr("root.ini"), 3, restore_read, NULL,
                &w->config, &w->source, &diagnostic), GTY_OK);
            for (unsigned j = 0u; j < 2u; ++j) {
                gty_workspace_tab *tab = &w->tabs[j];
                tab->command = workspace_test_take(tstr_dup("child shell")); tab->directory = workspace_test_take(tstr_dup("/cwd"));
                check_not_null(tab->command.bytes.data); check_not_null(tab->directory.bytes.data);
                tab->focused_pane = j == 0u ? 2u : 3u;
                check_equal(gty_split_init(&tab->split, (uint8_t)tab->focused_pane), GTY_OK);
                if (j == 0u) { check_equal(gty_split_add(&tab->split, 2u, 0u, true), GTY_OK); tab->zoomed = true; }
                for (unsigned p = 0u; p < GTY_SPLIT_MAX_PANES; ++p) if (p == tab->focused_pane || (j == 0u && p == 0u)) {
                    tab->panes[p] = (gty_workspace_pane){.present = true, .rows = 25u, .cols = 81u,
                        .transcript = workspace_test_take(tstr_dup("abcdefgh\n")),.directory = workspace_test_take(tstr_format("/pane/{}",p))};
                    check_not_null(tab->panes[p].directory.bytes.data);
                    check_not_null(tab->panes[p].transcript.bytes.data);
                }
            }
        }
        restore_reset(&f, saved); target = gty_workspace_restore_target_bind(&f, &restore_target_vtable);
    }
    after_each() {
        restore_close(&f); check_equal(f.freed, f.calls); f = (restore_fixture){0};
        gty_workspace_destroy(saved); saved = NULL; gty_config_diagnostic_destroy(&diagnostic);
        gty_workspace_destroy(large); large = NULL; gty_workspace_destroy(fault_graph); fault_graph = NULL;
        gty_config_source_destroy(source_fixture.source); gty_config_diagnostic_destroy(&source_fixture.diagnostic);
        source_fixture = (capture_fixture){0};
        check_equal(allocations.used, (size_t)0u); allocations = (allocation_probe){0};
        gty_owned_bytes_destroy(&before); before=(gty_owned_bytes){0}; gty_owned_bytes_destroy(&after); after=(gty_owned_bytes){0};
    }
    it("preflights and restores nine windows with ten tabs and eleven Sessions each") {
        source_fixture = (capture_fixture){.windows = 9u, .tabs = 10u, .active = 8u, .empty = true};
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),vstr_from_cstr("root.ini"), 1, capture_read, &source_fixture,
            &source_fixture.config, &source_fixture.source, &source_fixture.diagnostic), GTY_OK);
        check_equal(gty_workspace_capture(gty_heap_allocator(), gty_workspace_source_bind(&source_fixture, &fixture_source_vtable),
            GTY_WORKSPACE_MAX_BYTES, &large), GTY_OK);
        restore_reset(&f, large);
        for (unsigned i = 0u; i < 9u; ++i) f.grids[i] = (gty_restore_grid){120u, 24u, 32u};
        check_equal(gty_workspace_restore(large, target), GTY_OK);
        check_greater(f.calls, 200u);
        check_equal(f.events[f.calls-1u].kind, (unsigned)RESTORE_FOCUS);
        check_equal(f.events[f.calls-1u].window, UINT32_C(8));
        check_equal(f.panes[8][9][2].cols, UINT32_C(120));
        check_equal(f.panes[8][0][2].cols, UINT32_C(120));
        check_greater(f.panes[8][0][0].cols, UINT32_C(0));
    }
    it("propagates validation plan and native-grid scratch rejection before launching any pane") {
        stl_allocator allocator = allocation_probe_allocator(&allocations);
        check_equal(gty_workspace_create(allocator, &fault_graph), GTY_OK);
        check_equal(gty_workspace_grow_windows(fault_graph, 1u), GTY_OK);
        check_equal(gty_workspace_grow_tabs(fault_graph, 0u, 1u), GTY_OK);
        gty_workspace_window *w = &fault_graph->windows[0];
        w->rows = 24u; w->cols = 80u; w->width = 800u; w->height = 600u;
        w->command = workspace_test_take(tstr_dup("shell")); w->config_path = workspace_test_take(tstr_dup("/cfg/root.ini"));
        check_not_null(w->command.bytes.data); check_not_null(w->config_path.bytes.data);
        check_equal(gty_config_source_clone(gty_heap_allocator(),saved->windows[0].source, 3, &w->config, &w->source), GTY_OK);
        gty_workspace_tab *tab = &w->tabs[0];
        tab->command = workspace_test_take(tstr_dup("child")); tab->directory = workspace_test_take(tstr_dup("/cwd"));
        check_not_null(tab->command.bytes.data); check_not_null(tab->directory.bytes.data);
        check_equal(gty_split_init(&tab->split, 0u), GTY_OK);
        tab->panes[0] = (gty_workspace_pane){.present = true, .rows = 24u, .cols = 80u,
            .transcript = workspace_test_take(tstr_dup("archive\n")),.directory = workspace_test_take(tstr_dup("/pane/zero"))};
        check_not_null(tab->panes[0].directory.bytes.data);
        check_not_null(tab->panes[0].transcript.bytes.data);
        check_equal(gty_workspace_validate(fault_graph), GTY_OK);
        restore_reset(&f, fault_graph);
        size_t calls = allocations.calls, retained = allocations.used;
        check_equal(gty_workspace_restore(fault_graph, target), GTY_OK);
        size_t plan_allocations = allocations.calls-calls; check_greater(plan_allocations, (size_t)0u);
        check_equal(allocations.used, retained);
        size_t early = 0u, prepared = 0u;
        const stl_status failures[] = {STL_OUT_OF_MEMORY, STL_CAPACITY_EXCEEDED};
        const gty_status results[] = {GTY_OUT_OF_MEMORY, GTY_CAPACITY_EXCEEDED};
        for (unsigned k = 0u; k < 2u; ++k) for (size_t i = 1u; i <= plan_allocations; ++i) {
            restore_reset(&f, fault_graph); allocations.fail_at = allocations.calls+i;
            allocations.failure = failures[k];
            check_equal(gty_workspace_restore(fault_graph, target), results[k]);
            if (f.calls == 0u) ++early;
            else {
                ++prepared; check_equal(f.calls, 2u);
                check_equal(f.events[0].kind, (unsigned)RESTORE_INIT);
                check_equal(f.events[1].kind, (unsigned)RESTORE_SURFACE);
            }
            check_equal(allocations.used, retained);
        }
        check_greater(early, (size_t)0u); check_greater(prepared, (size_t)0u);
    }
    it("preflights all native grids before launching hidden and focused sessions then publishes and focuses") {
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &before), GTY_OK);
        check_equal(gty_workspace_restore(saved, target), GTY_OK);
        check_equal(f.calls, 19u); restore_check_prefix(&f);
        check_equal(f.panes[0][0][2].cols, 11u); check_equal(f.panes[0][0][2].rows, 7u);
        check_equal(f.panes[0][0][2].col, 0u);
        check_equal(f.panes[0][0][0].cols, 5u); check_equal(f.panes[0][0][0].col, 6u);
        check_equal(f.panes[0][1][3].cols, 11u); check_equal(f.panes[1][0][2].cols, 13u);
        check_equal(f.panes[1][0][0].cols, 6u); check_equal(f.panes[1][1][3].rows, 9u);
        check_equal(f.freed, 0u); /* Only the target's host can destroy its resources. */
        check_equal(gty_workspace_encode(gty_heap_allocator(),saved, &after), GTY_OK); check_true(vstr_eq(before.bytes,after.bytes));
    }
    it("stops at every callback failure and leaves partial target owners for exactly one host cleanup") {
        const gty_status failures[] = {GTY_IO_ERROR, GTY_OUT_OF_MEMORY, GTY_INVALID_STATE, GTY_CAPACITY_EXCEEDED};
        for (unsigned i = 1u; i <= 19u; ++i) {
            restore_reset(&f, saved); f.fail_at = i; f.failure = failures[(i-1u)%4u];
            check_equal(gty_workspace_restore(saved, target), f.failure);
            check_equal(f.calls, i); check_equal(f.freed, 0u); restore_check_prefix(&f);
            for (unsigned r = 0u; r < f.calls; ++r) check_not_null(f.resources[r]);
            restore_close(&f); check_equal(f.freed, i);
        }
    }
    it("admits the complete graph and every method before calling the target") {
        gty_workspace_restore_target empty = {0};
        check_equal(gty_workspace_restore(saved, empty), GTY_INVALID_ARGUMENT);
        gty_workspace_restore_target_vtable incomplete = restore_target_vtable; incomplete.focus = NULL;
        gty_workspace_restore_target missing = gty_workspace_restore_target_bind(&f, &incomplete);
        check_equal(gty_workspace_restore(saved, missing), GTY_INVALID_ARGUMENT);
        check_equal(gty_workspace_restore(NULL, target), GTY_INVALID_ARGUMENT);
        saved->windows[1].tabs[1].focused_pane = 0u;
        check_equal(gty_workspace_restore(saved, target), GTY_INVALID_DATA); check_equal(f.calls, 0u);
    }
    it("rejects malformed or too-small actual grids before starting any child") {
        const gty_restore_grid invalid[] = {{0u, 9u, 0u}, {13u, 0u, 0u}, {4097u, 9u, 0u},
            {13u, 4097u, 0u}, {13u, 9u, GTY_HISTORY_MAX_ROWS+1u}};
        for (unsigned i = 0u; i < sizeof(invalid)/sizeof(*invalid); ++i) {
            restore_reset(&f, saved); f.grids[1] = invalid[i];
            check_equal(gty_workspace_restore(saved, target), GTY_INVALID_DATA);
            check_equal(f.calls, 4u); restore_check_prefix(&f);
        }
        restore_reset(&f, saved); f.grids[1].cols = 2u;
        check_equal(gty_workspace_restore(saved, target), GTY_CAPACITY_EXCEEDED);
        check_equal(f.calls, 4u); restore_check_prefix(&f);
    }
    it("uses the actual replayed history setting and admits exactly the byte ceiling before any launch") {
        f.grids[1] = (gty_restore_grid){4096u, 9u, 1024u};
        check_equal((uint64_t)1024u*4096u*sizeof(gty_cell), (uint64_t)GTY_HISTORY_MAX_BYTES);
        saved->windows[1].config.surface.scrollback_lines = GTY_HISTORY_MAX_ROWS; /* Cached field is not the target's replay. */
        check_equal(gty_workspace_restore(saved, target), GTY_OK); check_equal(f.calls, 19u);
        restore_reset(&f, saved); f.grids[1] = (gty_restore_grid){4096u, 9u, 1025u};
        check_equal(gty_workspace_restore(saved, target), GTY_CAPACITY_EXCEEDED);
        check_equal(f.calls, 4u); restore_check_prefix(&f);
    }
    it("checks hidden archive reflow at its changed width before the first child of any window") {
        gty_workspace_pane *hidden = &saved->windows[1].tabs[0].panes[0];
        gty_owned_bytes_destroy(&hidden->transcript); hidden->transcript = workspace_test_take(tstr_new_len(NULL, GTY_HISTORY_MAX_ROWS+2u));
        check_not_null(hidden->transcript.bytes.data);
        memset((void *)hidden->transcript.bytes.data, 'R', GTY_HISTORY_MAX_ROWS+1u); ((char *)hidden->transcript.bytes.data)[GTY_HISTORY_MAX_ROWS+1u] = '\n';
        check_equal(gty_workspace_validate(saved), GTY_OK); /* Valid at archived width81. */
        f.grids[1].cols = 3u; /* Hidden pane is one cell wide; the zoomed focus is three. */
        check_equal(gty_workspace_restore(saved, target), GTY_CAPACITY_EXCEEDED);
        check_equal(f.calls, 4u); restore_check_prefix(&f);
    }
}
