#include <cleartty/count_budget.h>
#include <stdlib.h>

static bool count_budget_valid(const gty_count_budget *budget) {
    return budget != NULL && budget->limit != 0u && budget->used <= budget->limit;
}
gty_status gty_count_budget_init(gty_count_budget *budget, uint64_t limit) {
    if (budget == NULL || limit == 0u) return GTY_INVALID_ARGUMENT;
    if (budget->limit != 0u || budget->used != 0u) return GTY_INVALID_STATE;
    budget->limit = limit; return GTY_OK;
}
void gty_count_budget_destroy(gty_count_budget *budget) {
    if (budget == NULL) return;
    if (budget->used != 0u) abort();
    *budget = (gty_count_budget){0};
}
uint64_t gty_count_budget_available(const gty_count_budget *budget) {
    if (!count_budget_valid(budget)) abort();
    return budget->limit - budget->used;
}
gty_status gty_count_budget_reserve(gty_count_budget *budget, uint64_t count, gty_count_reservation *out) {
    if (budget == NULL || out == NULL || count == 0u) return GTY_INVALID_ARGUMENT;
    if (!count_budget_valid(budget) || out->budget != NULL || out->remaining != 0u) return GTY_INVALID_STATE;
    if (count > budget->limit - budget->used) return GTY_CAPACITY_EXCEEDED;
    budget->used += count; *out = (gty_count_reservation){budget, count}; return GTY_OK;
}
bool gty_count_reservation_ready(const gty_count_reservation *reservation) {
    return reservation != NULL && count_budget_valid(reservation->budget) && reservation->remaining != 0u &&
        reservation->remaining <= reservation->budget->used;
}
gty_status gty_count_reservation_take(gty_count_reservation *reservation, gty_count_lease *out) {
    return gty_count_reservation_take_many(reservation, 1u, out);
}
gty_status gty_count_reservation_take_many(gty_count_reservation *reservation, uint64_t units, gty_count_lease *out) {
    if (reservation == NULL || out == NULL || units == 0u) return GTY_INVALID_ARGUMENT;
    if (!gty_count_reservation_ready(reservation) || out->budget != NULL || out->units != 0u) return GTY_INVALID_STATE;
    if (units > reservation->remaining) return GTY_CAPACITY_EXCEEDED;
    reservation->remaining -= units; *out = (gty_count_lease){reservation->budget, units}; return GTY_OK;
}
void gty_count_reservation_cancel(gty_count_reservation *reservation) {
    if (reservation == NULL) return;
    if (reservation->budget == NULL) {
        if (reservation->remaining != 0u) abort();
        return;
    }
    gty_count_budget *budget = reservation->budget;
    if (!count_budget_valid(budget) || reservation->remaining > budget->used) abort();
    budget->used -= reservation->remaining; *reservation = (gty_count_reservation){0};
}
void gty_count_lease_release(gty_count_lease *lease) {
    if (lease == NULL) return;
    if (lease->budget == NULL) { if (lease->units != 0u) abort(); return; }
    if (!count_budget_valid(lease->budget) || lease->units == 0u || lease->units > lease->budget->used) abort();
    lease->budget->used -= lease->units; *lease = (gty_count_lease){0};
}
