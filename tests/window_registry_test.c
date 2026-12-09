/* Private state access is limited to ID exhaustion tests; no production hook. */
#include "../src/control/window_registry.c"
#include <tinytest.h>

enum { REGISTRY_TEST_SLOTS = 20, REGISTRY_TEST_BLOCKS = 16 };
typedef struct registry_allocation { void *pointer; size_t bytes; } registry_allocation;
typedef struct registry_fixture {
    registry_allocation blocks[REGISTRY_TEST_BLOCKS];
    size_t calls, successes, frees, bytes, live, fail_at;
    int owners[REGISTRY_TEST_SLOTS];
    cleartty_window_token tokens[REGISTRY_TEST_SLOTS];
    cleartty_window_registry *registry, *other;
    stl_allocator allocator;
} registry_fixture;
static stl_status registry_allocate(void *self, size_t bytes, void **out) {
    registry_fixture *f = self; *out = NULL; ++f->calls;
    check_greater(bytes, (size_t)0u);
    if (f->fail_at == f->calls) return STL_OUT_OF_MEMORY;
    size_t slot = 0u; while (slot < REGISTRY_TEST_BLOCKS && f->blocks[slot].pointer != NULL) ++slot;
    check_less(slot, (size_t)REGISTRY_TEST_BLOCKS);
    void *pointer = malloc(bytes); if (pointer == NULL) return STL_OUT_OF_MEMORY;
    f->blocks[slot] = (registry_allocation){pointer, bytes};
    f->bytes += bytes; ++f->live; ++f->successes; *out = pointer; return STL_OK;
}
static void registry_deallocate(void *self, void *pointer, size_t bytes) {
    registry_fixture *f = self; size_t slot = 0u;
    while (slot < REGISTRY_TEST_BLOCKS && f->blocks[slot].pointer != pointer) ++slot;
    check_less(slot, (size_t)REGISTRY_TEST_BLOCKS); check_equal(f->blocks[slot].bytes, bytes);
    check_greater_equal(f->bytes, bytes); check_greater(f->live, (size_t)0u);
    f->blocks[slot] = (registry_allocation){0}; f->bytes -= bytes; --f->live; ++f->frees; free(pointer);
}
static void registry_cleanup(cleartty_window_registry **owner) {
    if (*owner == NULL) return;
    for (size_t i = 0u; i < cleartty_window_registry_capacity(*owner); ++i) {
        cleartty_window_binding binding;
        check_equal(cleartty_window_registry_inspect(*owner, i, &binding), CLEARTTY_OK);
        if (binding.token.id != 0u)
            check_equal(cleartty_window_registry_retire(*owner, binding.token, binding.owner), CLEARTTY_OK);
    }
    cleartty_window_registry_destroy(*owner); *owner = NULL;
}

suite("CSTL-backed process window reservations") {
    static registry_fixture f;
    before_each() {
        f = (registry_fixture){0}; f.allocator = (stl_allocator){&f, registry_allocate, registry_deallocate};
    }
    after_each() {
        registry_cleanup(&f.registry); registry_cleanup(&f.other);
        check_equal(f.bytes, (size_t)0u); check_equal(f.live, (size_t)0u); check_equal(f.successes, f.frees);
    }
    it("requires an explicit positive quota, complete allocator and empty output") {
        stl_allocator incomplete = {0};
        check_equal(cleartty_window_registry_create(0u, &f.allocator, &f.registry), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_registry_create(9u, NULL, &f.registry), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_registry_create(9u, &incomplete, &f.registry), CLEARTTY_INVALID_ARGUMENT);
        incomplete.allocate = registry_allocate;
        check_equal(cleartty_window_registry_create(9u, &incomplete, &f.registry), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_registry_create(9u, &f.allocator, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(f.calls, (size_t)0u);
        check_equal(cleartty_window_registry_create(9u, &f.allocator, &f.registry), CLEARTTY_OK);
        size_t calls = f.calls;
        check_equal(cleartty_window_registry_create(9u, &f.allocator, &f.registry), CLEARTTY_INVALID_STATE);
        check_equal(f.calls, calls);
    }
    it("rejects impossible allocation arithmetic before requesting storage") {
        check_equal(cleartty_window_registry_create(UINT64_MAX, &f.allocator, &f.registry), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(f.registry); check_equal(f.calls, (size_t)0u);
    }
    it("balances every allocator failure point without an alternate allocation path") {
        check_equal(cleartty_window_registry_create(12u, &f.allocator, &f.registry), CLEARTTY_OK);
        size_t allocation_count = f.calls;
        registry_cleanup(&f.registry); check_equal(f.bytes, (size_t)0u);
        for (size_t failure = 1u; failure <= allocation_count; ++failure) {
            f.calls = 0u; f.fail_at = failure;
            check_equal(cleartty_window_registry_create(12u, &f.allocator, &f.registry), CLEARTTY_OUT_OF_MEMORY);
            check_null(f.registry); check_equal(f.calls, failure);
            check_equal(f.bytes, (size_t)0u); check_equal(f.live, (size_t)0u);
        }
    }
    it("uses the configured capacity beyond eight and charges reserved windows before publish") {
        check_equal(cleartty_window_registry_create(12u, &f.allocator, &f.registry), CLEARTTY_OK);
        size_t calls = f.calls, bytes = f.bytes;
        check_equal(cleartty_window_registry_capacity(f.registry), (size_t)12u);
        check_equal(cleartty_window_registry_reserve(f.registry, 12u, f.tokens), CLEARTTY_OK);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)12u);
        for (size_t i = 0u; i < 12u; ++i) {
            check_equal(f.tokens[i].slot, i); check_equal(f.tokens[i].id, (uint64_t)i + 1u);
            check_equal(cleartty_window_registry_publish(f.registry, f.tokens[i], &f.owners[i]), CLEARTTY_OK);
        }
        cleartty_window_token rejected = {.id = UINT64_C(999)};
        check_equal(cleartty_window_registry_reserve(f.registry, 1u, &rejected), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(rejected.id, UINT64_C(999)); check_equal(f.calls, calls); check_equal(f.bytes, bytes);
    }
    it("reserves a whole restore atomically and leaves outputs unchanged when full") {
        check_equal(cleartty_window_registry_create(3u, &f.allocator, &f.registry), CLEARTTY_OK);
        check_equal(cleartty_window_registry_reserve(f.registry, 1u, f.tokens), CLEARTTY_OK);
        f.tokens[1].id = f.tokens[2].id = f.tokens[3].id = UINT64_C(999);
        check_equal(cleartty_window_registry_reserve(f.registry, 3u, &f.tokens[1]), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)1u);
        check_equal(f.tokens[1].id, UINT64_C(999)); check_equal(f.tokens[2].id, UINT64_C(999));
        check_equal(cleartty_window_registry_reserve(f.registry, 2u, &f.tokens[1]), CLEARTTY_OK);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)3u);
    }
    it("rejects invalid reservation arguments before changing IDs or occupancy") {
        check_equal(cleartty_window_registry_create(2u, &f.allocator, &f.registry), CLEARTTY_OK);
        check_equal(cleartty_window_registry_reserve(NULL, 1u, f.tokens), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_registry_reserve(f.registry, 0u, f.tokens), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_registry_reserve(f.registry, 1u, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)0u);
        check_equal(f.registry->next_id, UINT64_C(1));
    }
    it("reuses a retired slot with a new ID and rejects stale owners or tokens") {
        check_equal(cleartty_window_registry_create(1u, &f.allocator, &f.registry), CLEARTTY_OK);
        check_equal(cleartty_window_registry_reserve(f.registry, 1u, f.tokens), CLEARTTY_OK);
        check_equal(cleartty_window_registry_publish(f.registry, f.tokens[0], &f.owners[0]), CLEARTTY_OK);
        check_equal(cleartty_window_registry_retire(f.registry, f.tokens[0], &f.owners[1]), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)1u);
        check_equal(cleartty_window_registry_retire(f.registry, f.tokens[0], &f.owners[0]), CLEARTTY_OK);
        check_equal(cleartty_window_registry_reserve(f.registry, 1u, &f.tokens[1]), CLEARTTY_OK);
        check_equal(f.tokens[1].slot, f.tokens[0].slot); check_greater(f.tokens[1].id, f.tokens[0].id);
        check_equal(cleartty_window_registry_publish(f.registry, f.tokens[1], &f.owners[1]), CLEARTTY_OK);
        cleartty_window_binding binding = {.owner = &f.owners[3]};
        check_equal(cleartty_window_registry_lookup(f.registry, f.tokens[0], &binding), CLEARTTY_INVALID_STATE);
        check_equal((void *)binding.owner, (void *)&f.owners[3]);
        check_equal(cleartty_window_registry_retire(f.registry, f.tokens[0], &f.owners[0]), CLEARTTY_INVALID_STATE);
    }
    it("keeps token identity scoped to its original live registry") {
        check_equal(cleartty_window_registry_create(2u, &f.allocator, &f.registry), CLEARTTY_OK);
        check_equal(cleartty_window_registry_create(2u, &f.allocator, &f.other), CLEARTTY_OK);
        check_equal(cleartty_window_registry_reserve(f.registry, 1u, f.tokens), CLEARTTY_OK);
        check_equal(cleartty_window_registry_reserve(f.other, 1u, &f.tokens[1]), CLEARTTY_OK);
        check_equal(f.tokens[0].id, f.tokens[1].id);
        check_equal(cleartty_window_registry_publish(f.other, f.tokens[0], &f.owners[0]), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_window_registry_retire(f.registry, f.tokens[1], NULL), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)1u);
        check_equal(cleartty_window_registry_used(f.other), (size_t)1u);
    }
    it("prevents duplicate publication and duplicate owner bindings") {
        check_equal(cleartty_window_registry_create(3u, &f.allocator, &f.registry), CLEARTTY_OK);
        check_equal(cleartty_window_registry_reserve(f.registry, 2u, f.tokens), CLEARTTY_OK);
        check_equal(cleartty_window_registry_publish(f.registry, f.tokens[0], NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_registry_publish(f.registry, f.tokens[0], &f.owners[0]), CLEARTTY_OK);
        check_equal(cleartty_window_registry_publish(f.registry, f.tokens[0], &f.owners[1]), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_window_registry_publish(f.registry, f.tokens[1], &f.owners[0]), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_window_registry_retire(f.registry, f.tokens[0], NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)2u);
    }
    it("cancels pending reservations only after every bound owner is retired") {
        check_equal(cleartty_window_registry_create(4u, &f.allocator, &f.registry), CLEARTTY_OK);
        check_equal(cleartty_window_registry_reserve(f.registry, 4u, f.tokens), CLEARTTY_OK);
        check_equal(cleartty_window_registry_publish(f.registry, f.tokens[1], &f.owners[0]), CLEARTTY_OK);
        check_equal(cleartty_window_registry_cancel_pending(f.registry), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)4u);
        check_equal(cleartty_window_registry_retire(f.registry, f.tokens[1], &f.owners[0]), CLEARTTY_OK);
        check_equal(cleartty_window_registry_cancel_pending(f.registry), CLEARTTY_OK);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)0u);
        check_equal(cleartty_window_registry_retire(f.registry, f.tokens[0], NULL), CLEARTTY_INVALID_STATE);
    }
    it("fails ID exhaustion before mutation and never wraps or reuses an ID") {
        check_equal(cleartty_window_registry_create(3u, &f.allocator, &f.registry), CLEARTTY_OK);
        f.registry->next_id = UINT64_MAX - 1u;
        check_equal(cleartty_window_registry_reserve(f.registry, 2u, f.tokens), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)0u);
        check_equal(cleartty_window_registry_reserve(f.registry, 1u, f.tokens), CLEARTTY_OK);
        check_equal(f.tokens[0].id, UINT64_MAX - 1u);
        check_equal(cleartty_window_registry_retire(f.registry, f.tokens[0], NULL), CLEARTTY_OK);
        check_equal(cleartty_window_registry_reserve(f.registry, 1u, &f.tokens[1]), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_window_registry_used(f.registry), (size_t)0u);
    }
    it("copies binding facts without relocating CSTL storage or retaining owner views") {
        check_equal(cleartty_window_registry_create(3u, &f.allocator, &f.registry), CLEARTTY_OK);
        const void *storage = vec_alloc_view(f.registry->slots)->data;
        cleartty_window_binding binding;
        check_equal(cleartty_window_registry_inspect(f.registry, 0u, &binding), CLEARTTY_OK);
        check_equal(binding.token.id, UINT64_C(0)); check_null(binding.owner);
        check_equal(cleartty_window_registry_reserve(f.registry, 1u, f.tokens), CLEARTTY_OK);
        check_equal(cleartty_window_registry_lookup(f.registry, f.tokens[0], &binding), CLEARTTY_OK); check_null(binding.owner);
        check_equal(cleartty_window_registry_publish(f.registry, f.tokens[0], &f.owners[0]), CLEARTTY_OK);
        check_equal(cleartty_window_registry_lookup(f.registry, f.tokens[0], &binding), CLEARTTY_OK);
        check_equal((void *)binding.owner, (void *)&f.owners[0]);
        check_equal(cleartty_window_registry_inspect(f.registry, 3u, &binding), CLEARTTY_INVALID_ARGUMENT);
        check_equal((void *)binding.owner, (void *)&f.owners[0]);
        check_equal((const void *)vec_alloc_view(f.registry->slots)->data, storage);
    }
}
