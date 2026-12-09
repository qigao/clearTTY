#include <cleartty/count_budget.h>
#include <tinytest.h>
#include <stddef.h>

suite("exclusive count reservations and owner leases") {
    static cleartty_count_budget tabs, sessions;
    static cleartty_count_reservation pending, other;
    static cleartty_count_lease leases[3];
    before_each() {
        check_equal(cleartty_count_budget_init(&tabs, 2u), CLEARTTY_OK);
        check_equal(cleartty_count_budget_init(&sessions, 3u), CLEARTTY_OK);
    }
    after_each() {
        for (size_t i = 0u; i < 3u; ++i) cleartty_count_lease_release(&leases[i]);
        cleartty_count_reservation_cancel(&pending); cleartty_count_reservation_cancel(&other);
        check_equal(tabs.used, UINT64_C(0)); check_equal(sessions.used, UINT64_C(0));
        cleartty_count_budget_destroy(&tabs); cleartty_count_budget_destroy(&sessions);
    }
    it("transfers multiple already reserved units atomically and releases the exact group") {
        check_equal(cleartty_count_budget_reserve(&sessions, 3u, &pending), CLEARTTY_OK);
        check_equal(cleartty_count_reservation_take_many(&pending, 4u, &leases[0]), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(pending.remaining, UINT64_C(3)); check_null(leases[0].budget); check_equal(leases[0].units, UINT64_C(0));
        check_equal(cleartty_count_reservation_take_many(&pending, 0u, &leases[0]), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_count_reservation_take_many(&pending, 2u, &leases[0]), CLEARTTY_OK);
        check_equal(leases[0].units, UINT64_C(2)); check_equal(pending.remaining, UINT64_C(1));
        check_equal(cleartty_count_reservation_take(&pending, &leases[0]), CLEARTTY_INVALID_STATE);
        cleartty_count_reservation_cancel(&pending); check_equal(sessions.used, UINT64_C(2));
        cleartty_count_lease_release(&leases[0]); check_equal(sessions.used, UINT64_C(0)); check_equal(leases[0].units, UINT64_C(0));
    }
    it("transfers and releases a UINT64_MAX lease without wrapping its counter") {
        cleartty_count_budget_destroy(&tabs); check_equal(cleartty_count_budget_init(&tabs, UINT64_MAX), CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&tabs, UINT64_MAX, &pending), CLEARTTY_OK);
        check_equal(cleartty_count_reservation_take_many(&pending, UINT64_MAX, &leases[0]), CLEARTTY_OK);
        check_equal(pending.remaining, UINT64_C(0)); check_equal(leases[0].units, UINT64_MAX);
        cleartty_count_reservation_cancel(&pending); check_equal(tabs.used, UINT64_MAX);
        cleartty_count_lease_release(&leases[0]); check_equal(tabs.used, UINT64_C(0));
    }
    it("keeps independent kinds charged until each final owner releases its lease") {
        check_equal(cleartty_count_budget_reserve(&tabs, 2u, &pending), CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&sessions, 1u, &other), CLEARTTY_OK);
        check_equal(cleartty_count_reservation_take(&pending, &leases[0]), CLEARTTY_OK);
        check_equal(cleartty_count_reservation_take(&other, &leases[1]), CLEARTTY_OK);
        cleartty_count_reservation_cancel(&pending); cleartty_count_reservation_cancel(&other);
        check_equal(tabs.used, UINT64_C(1)); check_equal(sessions.used, UINT64_C(1));
        cleartty_count_lease_release(&leases[0]); check_equal(tabs.used, UINT64_C(0));
        check_equal(sessions.used, UINT64_C(1));
        check_equal(cleartty_count_budget_reserve(&tabs, 2u, &pending), CLEARTTY_OK);
    }
    it("rejects exhausted groups nonempty outputs and full budgets without partial mutation") {
        check_equal(cleartty_count_budget_reserve(&tabs, 2u, &pending), CLEARTTY_OK);
        check_equal(cleartty_count_reservation_take(&pending, &leases[0]), CLEARTTY_OK);
        check_equal(cleartty_count_reservation_take(&pending, &leases[0]), CLEARTTY_INVALID_STATE);
        check_equal(pending.remaining, UINT64_C(1)); check_equal(tabs.used, UINT64_C(2));
        check_equal(cleartty_count_budget_reserve(&tabs, 1u, &other), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(other.budget); check_equal(other.remaining, UINT64_C(0));
        check_equal(cleartty_count_reservation_take(&pending, &leases[1]), CLEARTTY_OK);
        check_false(cleartty_count_reservation_ready(&pending));
        check_equal(cleartty_count_reservation_take(&pending, &leases[2]), CLEARTTY_INVALID_STATE);
        check_null(leases[2].budget); check_equal(tabs.used, UINT64_C(2));
        cleartty_count_reservation_cancel(&pending); check_equal(tabs.used, UINT64_C(2));
    }
    it("admits UINT64_MAX without overflow when pending units transfer and cancel") {
        cleartty_count_budget_destroy(&tabs); check_equal(cleartty_count_budget_init(&tabs, UINT64_MAX), CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&tabs, UINT64_MAX, &pending), CLEARTTY_OK);
        check_equal(cleartty_count_reservation_take(&pending, &leases[0]), CLEARTTY_OK);
        check_equal(tabs.used, UINT64_MAX); check_equal(pending.remaining, UINT64_MAX-1u);
        cleartty_count_reservation_cancel(&pending); check_equal(tabs.used, UINT64_C(1));
        check_equal(cleartty_count_budget_available(&tabs), UINT64_MAX-1u);
        check_equal(cleartty_count_budget_reserve(&tabs, UINT64_MAX, &other), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(tabs.used, UINT64_C(1));
    }
    it("rejects invalid admission without publishing an owner or replacing a live budget") {
        check_equal(cleartty_count_budget_reserve(&tabs, 0u, &pending), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_count_budget_init(&tabs, 0u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_count_budget_init(&tabs, 7u), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_count_reservation_take(NULL, &leases[0]), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_count_reservation_take(&pending, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_count_reservation_take(&pending, &leases[0]), CLEARTTY_INVALID_STATE);
        check_equal(tabs.limit, UINT64_C(2)); check_equal(tabs.used, UINT64_C(0)); check_null(leases[0].budget);
    }
}
