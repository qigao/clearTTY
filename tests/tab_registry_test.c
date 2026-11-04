/* Private access only for exhausted-ID and deterministic allocation tests. */
#include "../src/control/tab_registry.c"
#include <tinytest.h>

enum { TAB_INDEX_TEST_ENTRIES = 40, TAB_INDEX_TEST_BLOCKS = 128 };
typedef struct tab_test_block { void *data; size_t bytes; } tab_test_block;
typedef struct tab_test_fixture {
    gty_count_budget budget;
    gty_count_reservation group;
    gty_tab_registry *registry, *other;
    gty_window_registry *windows;
    gty_window_token windows_tokens[3];
    gty_tab_registration *tabs[TAB_INDEX_TEST_ENTRIES];
    tab_test_block blocks[TAB_INDEX_TEST_BLOCKS];
    size_t calls, fail_at, bytes, live;
    stl_allocator allocator;
    int window_owners[2];
} tab_test_fixture;
static stl_status tab_test_allocate(void *self, size_t bytes, void **out) {
    tab_test_fixture *f = self; *out = NULL;
    if (++f->calls == f->fail_at) return STL_OUT_OF_MEMORY;
    size_t slot = 0u; while (slot < TAB_INDEX_TEST_BLOCKS && f->blocks[slot].data != NULL) ++slot;
    check_less(slot, (size_t)TAB_INDEX_TEST_BLOCKS);
    void *data = malloc(bytes); if (data == NULL) return STL_OUT_OF_MEMORY;
    f->blocks[slot] = (tab_test_block){data, bytes}; f->bytes += bytes; ++f->live;
    *out = data; return STL_OK;
}
static void tab_test_deallocate(void *self, void *data, size_t bytes) {
    tab_test_fixture *f = self; size_t slot = 0u;
    while (slot < TAB_INDEX_TEST_BLOCKS && f->blocks[slot].data != data) ++slot;
    check_less(slot, (size_t)TAB_INDEX_TEST_BLOCKS); check_equal(f->blocks[slot].bytes, bytes);
    check_less_equal(bytes, f->bytes); check_greater(f->live, (size_t)0u);
    f->blocks[slot] = (tab_test_block){0}; f->bytes -= bytes; --f->live; free(data);
}
static void tab_test_clear(tab_test_fixture *f) {
    for (size_t i = 0u; i < TAB_INDEX_TEST_ENTRIES; ++i) {
        gty_tab_registration_destroy(f->tabs[i]); f->tabs[i] = NULL;
    }
    gty_tab_registry_destroy(f->registry); f->registry = NULL;
    gty_tab_registry_destroy(f->other); f->other = NULL;
    gty_count_reservation_cancel(&f->group);
}
suite("process tab identity and location ownership") {
    static tab_test_fixture f;
    before_each() {
        f = (tab_test_fixture){0}; f.allocator = (stl_allocator){&f, tab_test_allocate, tab_test_deallocate};
        check_equal(gty_count_budget_init(&f.budget, TAB_INDEX_TEST_ENTRIES), GTY_OK);
        check_equal(gty_count_budget_reserve(&f.budget, TAB_INDEX_TEST_ENTRIES, &f.group), GTY_OK);
        check_equal(gty_window_registry_create(3u, &f.allocator, &f.windows), GTY_OK);
        check_equal(gty_window_registry_reserve(f.windows, 3u, f.windows_tokens), GTY_OK);
        for (size_t i = 0u; i < 2u; ++i)
            check_equal(gty_window_registry_publish(f.windows, f.windows_tokens[i], &f.window_owners[i]), GTY_OK);
    }
    after_each() {
        tab_test_clear(&f); check_equal(f.budget.used, UINT64_C(0));
        gty_count_budget_destroy(&f.budget);
        for (size_t i = 0u; i < 3u; ++i)
            check_equal(gty_window_registry_retire(f.windows, f.windows_tokens[i], i < 2u ? &f.window_owners[i] : NULL), GTY_OK);
        gty_window_registry_destroy(f.windows); f.windows = NULL;
        check_equal(f.bytes, (size_t)0u); check_equal(f.live, (size_t)0u);
    }
    it("requires explicit budget window registry allocator matching reservation and empty output") {
        gty_count_budget empty = {0}; stl_allocator incomplete = {0};
        check_equal(gty_tab_registry_create(NULL, f.windows, &f.allocator, &f.registry), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_registry_create(&empty, f.windows, &f.allocator, &f.registry), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_registry_create(&f.budget, NULL, &f.allocator, &f.registry), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_registry_create(&f.budget, f.windows, &incomplete, &f.registry), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_registry_create(&f.budget, f.windows, &f.allocator, &f.registry), GTY_OK);
        check_equal(gty_tab_registry_create(&f.budget, f.windows, &f.allocator, &f.registry), GTY_INVALID_STATE);
        check_equal(gty_tab_registration_create(NULL, &f.group, &f.tabs[0]), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_registration_create(f.registry, NULL, &f.tabs[0]), GTY_INVALID_ARGUMENT);
        gty_count_reservation empty_group = {0};
        check_equal(gty_tab_registration_create(f.registry, &empty_group, &f.tabs[0]), GTY_INVALID_STATE);
        check_equal(gty_tab_registration_create(f.registry, &f.group, &f.tabs[0]), GTY_OK);
        size_t calls = f.calls;
        check_equal(gty_tab_registration_create(f.registry, &f.group, &f.tabs[0]), GTY_INVALID_STATE);
        check_equal(f.calls, calls);
        gty_count_budget foreign_budget = {0}; gty_count_reservation foreign = {0};
        check_equal(gty_count_budget_init(&foreign_budget, 1u), GTY_OK);
        check_equal(gty_count_budget_reserve(&foreign_budget, 1u, &foreign), GTY_OK);
        check_equal(gty_tab_registration_create(f.registry, &foreign, &f.tabs[1]), GTY_INVALID_ARGUMENT);
        check_equal(foreign.remaining, UINT64_C(1)); check_null(f.tabs[1]);
        gty_count_reservation_cancel(&foreign); gty_count_budget_destroy(&foreign_budget);
    }
    it("distinguishes equal local IDs and relocates without changing process identity or allocating") {
        check_equal(gty_tab_registry_create(&f.budget, f.windows, &f.allocator, &f.registry), GTY_OK);
        for (size_t i = 0u; i < 2u; ++i) {
            check_equal(gty_tab_registration_create(f.registry, &f.group, &f.tabs[i]), GTY_OK);
            check_equal(gty_tab_registration_bind(f.tabs[i], f.windows_tokens[i], 1u), GTY_OK);
        }
        gty_tab_token first = gty_tab_registration_identity(f.tabs[0]), second = gty_tab_registration_identity(f.tabs[1]);
        check_not_equal(first.id, second.id); size_t calls = f.calls;
        gty_tab_location location;
        check_equal(gty_tab_registry_lookup(f.registry, first, &location), GTY_OK);
        check_equal(location.window.id, f.windows_tokens[0].id); check_equal(location.local_id, UINT32_C(1));
        check_equal(gty_tab_registration_bind(f.tabs[0], f.windows_tokens[1], 1u), GTY_INVALID_STATE);
        check_equal(gty_tab_registration_bind(f.tabs[0], f.windows_tokens[1], 7u), GTY_OK);
        check_equal(gty_tab_registry_lookup(f.registry, first, &location), GTY_OK);
        check_equal(location.window.id, f.windows_tokens[1].id); check_equal(location.local_id, UINT32_C(7));
        check_equal(gty_tab_registration_identity(f.tabs[0]).id, first.id); check_equal(f.calls, calls);
        gty_tab_registration_close(f.tabs[0]); gty_tab_registration_close(f.tabs[0]);
        check_equal(gty_tab_registry_lookup(f.registry, first, &location), GTY_INVALID_STATE);
        check_equal(gty_tab_registration_bind(f.tabs[0], f.windows_tokens[0], 1u), GTY_INVALID_STATE);
        check_equal(gty_tab_registry_used(f.registry), (size_t)2u);
        check_equal(f.budget.used, (uint64_t)TAB_INDEX_TEST_ENTRIES); /* Closing still charged. */
        gty_tab_registration_destroy(f.tabs[0]); f.tabs[0] = NULL;
        check_equal(f.budget.used, (uint64_t)TAB_INDEX_TEST_ENTRIES-1u);
        check_equal(gty_tab_registry_lookup(f.registry, second, &location), GTY_OK);
        check_equal(gty_tab_registration_create(f.registry, &f.group, &f.tabs[0]), GTY_OK);
        check_greater(gty_tab_registration_identity(f.tabs[0]).id, second.id);
    }
    it("rejects pending zero unknown foreign and unbound tokens with unchanged outputs") {
        check_equal(gty_tab_registry_create(&f.budget, f.windows, &f.allocator, &f.registry), GTY_OK);
        check_equal(gty_tab_registry_create(&f.budget, f.windows, &f.allocator, &f.other), GTY_OK);
        check_equal(gty_tab_registration_create(f.registry, &f.group, &f.tabs[0]), GTY_OK);
        check_equal(gty_tab_registration_create(f.other, &f.group, &f.tabs[1]), GTY_OK);
        gty_tab_token pending = gty_tab_registration_identity(f.tabs[0]);
        gty_tab_location location = {.local_id = 123u};
        const gty_tab_token invalid[] = {{0}, {99u, f.registry}, pending, gty_tab_registration_identity(f.tabs[1])};
        for (size_t i = 0u; i < sizeof(invalid)/sizeof(*invalid); ++i) {
            check_equal(gty_tab_registry_lookup(f.registry, invalid[i], &location), GTY_INVALID_STATE);
            check_equal(location.local_id, UINT32_C(123));
        }
        check_equal(gty_tab_registry_lookup(NULL, pending, &location), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_registry_lookup(f.registry, pending, NULL), GTY_INVALID_ARGUMENT);
        check_equal(gty_tab_registration_bind(f.tabs[0], f.windows_tokens[2], 1u), GTY_INVALID_STATE);
        check_equal(gty_tab_registration_bind(f.tabs[0], f.windows_tokens[0], 0u), GTY_INVALID_ARGUMENT);
        gty_window_token wrong = f.windows_tokens[0]; ++wrong.id;
        check_equal(gty_tab_registration_bind(f.tabs[0], wrong, 1u), GTY_INVALID_STATE);
        check_equal(gty_tab_registration_identity(NULL).id, UINT64_C(0));
    }
    it("accepts a full uint64 logical limit while allocating only actual entries and never wraps IDs") {
        gty_count_reservation_cancel(&f.group); gty_count_budget_destroy(&f.budget);
        check_equal(gty_count_budget_init(&f.budget, UINT64_MAX), GTY_OK);
        check_equal(gty_count_budget_reserve(&f.budget, 2u, &f.group), GTY_OK);
        check_equal(gty_tab_registry_create(&f.budget, f.windows, &f.allocator, &f.registry), GTY_OK);
        f.registry->index.next_id = UINT64_MAX-1u;
        check_equal(gty_tab_registration_create(f.registry, &f.group, &f.tabs[0]), GTY_OK);
        check_equal(gty_tab_registration_identity(f.tabs[0]).id, UINT64_MAX-1u); check_less(f.bytes, (size_t)16384u);
        check_equal(gty_tab_registration_create(f.registry, &f.group, &f.tabs[1]), GTY_CAPACITY_EXCEEDED);
        check_null(f.tabs[1]); check_equal(f.group.remaining, UINT64_C(1));
        gty_tab_registration_destroy(f.tabs[0]); f.tabs[0] = NULL;
        check_equal(gty_tab_registration_create(f.registry, &f.group, &f.tabs[1]), GTY_CAPACITY_EXCEEDED);
    }
    it("preserves registration group and previous identities at every exercised allocation failure") {
        size_t base_bytes = f.bytes, baseline_calls = 0u;
        for (size_t fault = 0u; fault <= baseline_calls; ++fault) {
            f.calls = 0u; f.fail_at = fault; size_t count = 0u;
            gty_status status = gty_tab_registry_create(&f.budget, f.windows, &f.allocator, &f.registry);
            if (status == GTY_OK) for (; count < TAB_INDEX_TEST_ENTRIES; ++count) {
                size_t bytes = f.bytes; uint64_t remaining = f.group.remaining;
                status = gty_tab_registration_create(f.registry, &f.group, &f.tabs[count]);
                if (status != GTY_OK) {
                    check_null(f.tabs[count]); check_equal(f.group.remaining, remaining); check_equal(f.bytes, bytes); break;
                }
                check_equal(gty_tab_registration_bind(f.tabs[count], f.windows_tokens[0], (uint32_t)count+1u), GTY_OK);
            }
            if (fault == 0u) { check_equal(status, GTY_OK); baseline_calls = f.calls; }
            else check_equal(status, GTY_OUT_OF_MEMORY);
            if (f.registry != NULL) {
                check_equal(gty_tab_registry_used(f.registry), count);
                for (size_t i = 0u; i < count; ++i) {
                    gty_tab_location location;
                    check_equal(gty_tab_registry_lookup(f.registry, gty_tab_registration_identity(f.tabs[i]), &location), GTY_OK);
                    check_equal(location.local_id, (uint32_t)i+1u);
                }
            }
            tab_test_clear(&f); check_equal(f.bytes, base_bytes); check_equal(f.budget.used, UINT64_C(0));
            check_equal(gty_count_budget_reserve(&f.budget, TAB_INDEX_TEST_ENTRIES, &f.group), GTY_OK);
        }
    }
}
