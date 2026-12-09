#include <cleartty/count_budget.h>
#include <stdlib.h>

static bool count_budget_valid(const cleartty_count_budget *budget) {
    return budget != NULL && budget->limit != 0u && budget->used <= budget->limit;
}
cleartty_status cleartty_count_budget_init(cleartty_count_budget *budget, uint64_t limit) {
    if (budget == NULL || limit == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (budget->limit != 0u || budget->used != 0u) return CLEARTTY_INVALID_STATE;
    budget->limit = limit; return CLEARTTY_OK;
}
void cleartty_count_budget_destroy(cleartty_count_budget *budget) {
    if (budget == NULL) return;
    if (budget->used != 0u) abort();
    *budget = (cleartty_count_budget){0};
}
uint64_t cleartty_count_budget_available(const cleartty_count_budget *budget) {
    if (!count_budget_valid(budget)) abort();
    return budget->limit - budget->used;
}
cleartty_status cleartty_count_budget_reserve(cleartty_count_budget *budget, uint64_t count, cleartty_count_reservation *out) {
    if (budget == NULL || out == NULL || count == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (!count_budget_valid(budget) || out->budget != NULL || out->remaining != 0u) return CLEARTTY_INVALID_STATE;
    if (count > budget->limit - budget->used) return CLEARTTY_CAPACITY_EXCEEDED;
    budget->used += count; *out = (cleartty_count_reservation){budget, count}; return CLEARTTY_OK;
}
bool cleartty_count_reservation_ready(const cleartty_count_reservation *reservation) {
    return reservation != NULL && count_budget_valid(reservation->budget) && reservation->remaining != 0u &&
        reservation->remaining <= reservation->budget->used;
}
cleartty_status cleartty_count_reservation_take(cleartty_count_reservation *reservation, cleartty_count_lease *out) {
    return cleartty_count_reservation_take_many(reservation, 1u, out);
}
cleartty_status cleartty_count_reservation_take_many(cleartty_count_reservation *reservation, uint64_t units, cleartty_count_lease *out) {
    if (reservation == NULL || out == NULL || units == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (!cleartty_count_reservation_ready(reservation) || out->budget != NULL || out->units != 0u) return CLEARTTY_INVALID_STATE;
    if (units > reservation->remaining) return CLEARTTY_CAPACITY_EXCEEDED;
    reservation->remaining -= units; *out = (cleartty_count_lease){reservation->budget, units}; return CLEARTTY_OK;
}
void cleartty_count_reservation_cancel(cleartty_count_reservation *reservation) {
    if (reservation == NULL) return;
    if (reservation->budget == NULL) {
        if (reservation->remaining != 0u) abort();
        return;
    }
    cleartty_count_budget *budget = reservation->budget;
    if (!count_budget_valid(budget) || reservation->remaining > budget->used) abort();
    budget->used -= reservation->remaining; *reservation = (cleartty_count_reservation){0};
}
void cleartty_count_lease_release(cleartty_count_lease *lease) {
    if (lease == NULL) return;
    if (lease->budget == NULL) { if (lease->units != 0u) abort(); return; }
    if (!count_budget_valid(lease->budget) || lease->units == 0u || lease->units > lease->budget->used) abort();
    lease->budget->used -= lease->units; *lease = (cleartty_count_lease){0};
}
