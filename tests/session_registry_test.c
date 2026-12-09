/* Private access only for exhausted-ID and allocator failure protocol tests. */
#include "../src/control/session_registry.c"
#include <tinytest.h>

enum { SESSION_INDEX_TEST_ENTRIES = 80, SESSION_INDEX_TEST_BLOCKS = 16 };
typedef struct index_test_block { void *data; size_t bytes; } index_test_block;
typedef struct index_test_fixture {
    cleartty_count_budget budget;
    cleartty_session_registry *registry, *other;
    index_test_block blocks[SESSION_INDEX_TEST_BLOCKS];
    size_t calls, fail_at, bytes, live;
    stl_allocator allocator;
    int owners[SESSION_INDEX_TEST_ENTRIES];
} index_test_fixture;
static stl_status index_test_allocate(void *self, size_t bytes, void **out) {
    index_test_fixture *f = self; *out = NULL;
    if (++f->calls == f->fail_at) return STL_OUT_OF_MEMORY;
    size_t slot = 0u;
    while (slot < SESSION_INDEX_TEST_BLOCKS && f->blocks[slot].data != NULL) ++slot;
    check_less(slot, (size_t)SESSION_INDEX_TEST_BLOCKS);
    void *data = malloc(bytes); if (data == NULL) return STL_OUT_OF_MEMORY;
    f->blocks[slot] = (index_test_block){data, bytes};
    f->bytes += bytes; ++f->live; *out = data; return STL_OK;
}
static void index_test_deallocate(void *self, void *data, size_t bytes) {
    index_test_fixture *f = self; size_t slot = 0u;
    while (slot < SESSION_INDEX_TEST_BLOCKS && f->blocks[slot].data != data) ++slot;
    check_less(slot, (size_t)SESSION_INDEX_TEST_BLOCKS); check_equal(f->blocks[slot].bytes, bytes);
    check_less_equal(bytes, f->bytes); check_greater(f->live, (size_t)0u);
    f->blocks[slot] = (index_test_block){0}; f->bytes -= bytes; --f->live; free(data);
}
static void index_test_cleanup(cleartty_session_registry **out) {
    if (*out == NULL) return;
    cleartty_session_registry *registry = *out;
    while (cleartty_session_registry_used(registry) != 0u) {
        identity_entry entry = *(identity_entry *)vec_alloc_at(registry->index.entries, 0u);
        cleartty_session_token token = {entry.id, registry};
        if (entry.owner != NULL) session_registry_unpublish(registry, token, entry.owner);
        session_registry_remove(registry, token);
    }
    cleartty_session_registry_destroy(registry); *out = NULL;
}
suite("process Session identity registry") {
    static index_test_fixture f;
    before_each() {
        f = (index_test_fixture){0}; f.allocator = (stl_allocator){&f, index_test_allocate, index_test_deallocate};
        check_equal(cleartty_count_budget_init(&f.budget, SESSION_INDEX_TEST_ENTRIES), CLEARTTY_OK);
    }
    after_each() {
        index_test_cleanup(&f.registry); index_test_cleanup(&f.other);
        check_equal(f.bytes, (size_t)0u); check_equal(f.live, (size_t)0u);
        cleartty_count_budget_destroy(&f.budget);
    }
    it("requires a live budget, complete allocator and an empty output") {
        cleartty_count_budget empty = {0}; stl_allocator incomplete = {0};
        check_equal(cleartty_session_registry_create(NULL, &f.allocator, &f.registry), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_registry_create(&empty, &f.allocator, &f.registry), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_registry_create(&f.budget, NULL, &f.registry), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_registry_create(&f.budget, &incomplete, &f.registry), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_registry_create(&f.budget, &f.allocator, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(f.calls, (size_t)0u);
        check_equal(cleartty_session_registry_create(&f.budget, &f.allocator, &f.registry), CLEARTTY_OK);
        size_t calls = f.calls;
        check_equal(cleartty_session_registry_create(&f.budget, &f.allocator, &f.registry), CLEARTTY_INVALID_STATE);
        check_equal(f.calls, calls);
    }
    it("keeps sorted identities and stable owners through growth and middle removal") {
        check_equal(cleartty_session_registry_create(&f.budget, &f.allocator, &f.registry), CLEARTTY_OK);
        cleartty_session_token tokens[SESSION_INDEX_TEST_ENTRIES] = {0};
        for (size_t i = 0u; i < SESSION_INDEX_TEST_ENTRIES; ++i) {
            check_equal(session_registry_reserve(f.registry, &tokens[i]), CLEARTTY_OK);
            check_equal(tokens[i].id, (uint64_t)i+1u);
            session_registry_publish(f.registry, tokens[i], (cleartty_session *)&f.owners[i]);
        }
        cleartty_session_token over = {0}; size_t calls = f.calls;
        check_equal(session_registry_reserve(f.registry, &over), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(over.id, UINT64_C(0)); check_null(over.registry); check_equal(f.calls, calls);
        for (size_t i = 1u; i < SESSION_INDEX_TEST_ENTRIES; i += 2u) {
            session_registry_unpublish(f.registry, tokens[i], (cleartty_session *)&f.owners[i]);
            session_registry_remove(f.registry, tokens[i]);
        }
        check_equal(f.calls, calls); /* Retirement does not allocate. */
        for (size_t i = 0u; i < SESSION_INDEX_TEST_ENTRIES; ++i) {
            cleartty_session *resolved = NULL;
            check_equal(cleartty_session_registry_lookup(f.registry, tokens[i], &resolved), (i%2u) ? CLEARTTY_INVALID_STATE : CLEARTTY_OK);
            check_true(resolved == ((i%2u) ? NULL : (cleartty_session *)&f.owners[i]));
        }
        check_equal(cleartty_session_registry_used(f.registry), (size_t)SESSION_INDEX_TEST_ENTRIES/2u);
        check_equal(session_registry_reserve(f.registry, &over), CLEARTTY_OK);
        check_equal(over.id, (uint64_t)SESSION_INDEX_TEST_ENTRIES+1u);
    }
    it("rejects zero unknown foreign pending and closing tokens without changing output") {
        check_equal(cleartty_session_registry_create(&f.budget, &f.allocator, &f.registry), CLEARTTY_OK);
        check_equal(cleartty_session_registry_create(&f.budget, &f.allocator, &f.other), CLEARTTY_OK);
        cleartty_session_token token = {0}, foreign = {0};
        check_equal(session_registry_reserve(f.registry, &token), CLEARTTY_OK);
        check_equal(session_registry_reserve(f.other, &foreign), CLEARTTY_OK);
        cleartty_session *sentinel = (cleartty_session *)&f.owners[1], *out = sentinel;
        check_equal(cleartty_session_registry_lookup(NULL, token, &out), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_registry_lookup(f.registry, token, NULL), CLEARTTY_INVALID_ARGUMENT);
        const cleartty_session_token invalid[] = {{0}, {99u, f.registry}, foreign, token};
        for (size_t i = 0u; i < sizeof(invalid)/sizeof(*invalid); ++i) {
            check_equal(cleartty_session_registry_lookup(f.registry, invalid[i], &out), CLEARTTY_INVALID_STATE);
            check_true(out == sentinel);
        }
        session_registry_publish(f.registry, token, (cleartty_session *)&f.owners[0]);
        session_registry_unpublish(f.registry, token, (cleartty_session *)&f.owners[0]);
        check_equal(cleartty_session_registry_lookup(f.registry, token, &out), CLEARTTY_INVALID_STATE); check_true(out == sentinel);
        session_registry_remove(f.registry, token);
        check_equal(cleartty_session_registry_lookup(f.registry, token, &out), CLEARTTY_INVALID_STATE); check_true(out == sentinel);
    }
    it("admits a full uint64 logical quota without allocating a quota-sized table and never wraps IDs") {
        cleartty_count_budget_destroy(&f.budget); check_equal(cleartty_count_budget_init(&f.budget, UINT64_MAX), CLEARTTY_OK);
        check_equal(cleartty_session_registry_create(&f.budget, &f.allocator, &f.registry), CLEARTTY_OK);
        f.registry->index.next_id = UINT64_MAX-1u;
        cleartty_session_token token = {0}, over = {0};
        check_equal(session_registry_reserve(f.registry, &token), CLEARTTY_OK);
        check_equal(token.id, UINT64_MAX-1u); check_less(f.bytes, (size_t)16384u);
        size_t calls = f.calls;
        check_equal(session_registry_reserve(f.registry, &over), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(f.calls, calls); check_equal(over.id, UINT64_C(0)); check_null(over.registry);
        session_registry_remove(f.registry, token);
        check_equal(session_registry_reserve(f.registry, &over), CLEARTTY_CAPACITY_EXCEEDED);
    }
    it("rolls back every exercised root owner staging and growth allocation failure") {
        size_t baseline_calls = 0u;
        for (size_t fault = 0u; fault <= baseline_calls; ++fault) {
            f.calls = 0u; f.fail_at = fault;
            cleartty_status status = cleartty_session_registry_create(&f.budget, &f.allocator, &f.registry);
            cleartty_session_token tokens[SESSION_INDEX_TEST_ENTRIES] = {0}; size_t count = 0u;
            if (status == CLEARTTY_OK) for (; count < SESSION_INDEX_TEST_ENTRIES; ++count) {
                status = session_registry_reserve(f.registry, &tokens[count]);
                if (status != CLEARTTY_OK) {
                    check_equal(tokens[count].id, UINT64_C(0)); check_null(tokens[count].registry);
                    check_equal(f.registry->index.next_id, (uint64_t)count+1u); break;
                }
                session_registry_publish(f.registry, tokens[count], (cleartty_session *)&f.owners[count]);
            }
            if (fault == 0u) { check_equal(status, CLEARTTY_OK); baseline_calls = f.calls; check_greater(baseline_calls, (size_t)2u); }
            else check_equal(status, CLEARTTY_OUT_OF_MEMORY);
            if (f.registry != NULL) {
                check_equal(cleartty_session_registry_used(f.registry), count);
                for (size_t i = 0u; i < count; ++i) {
                    cleartty_session *resolved = NULL;
                    check_equal(cleartty_session_registry_lookup(f.registry, tokens[i], &resolved), CLEARTTY_OK);
                    check_true(resolved == (cleartty_session *)&f.owners[i]);
                }
            }
            index_test_cleanup(&f.registry); check_equal(f.bytes, (size_t)0u); check_equal(f.live, (size_t)0u);
        }
    }
}
