#ifndef CLEARTTY_COUNT_BUDGET_H
#define CLEARTTY_COUNT_BUDGET_H
#include <cleartty/status.h>
#include <stdint.h>
#include <stdbool.h>

/* Exclusive GUI lifecycle owners, never copied or accessed by workers. Units
 * count entities of ONE owner-selected kind, not bytes/physical memory. used
 * includes pending groups and live/closing leases. Zero-init every owner.
 * Budget outlives all groups/leases; initialized fields mutate only through API. */
typedef struct cleartty_count_budget { uint64_t limit, used; } cleartty_count_budget;
typedef struct cleartty_count_reservation { cleartty_count_budget *budget; uint64_t remaining; } cleartty_count_reservation;
typedef struct cleartty_count_lease { cleartty_count_budget *budget; uint64_t units; } cleartty_count_lease;
/* Positive explicit limit; INVALID_ARGUMENT for NULL/zero, INVALID_STATE for an
 * initialized owner. Failure preserves it. No allocation/default. */
cleartty_status cleartty_count_budget_init(cleartty_count_budget *budget, uint64_t limit);
/* NULL/zero owner accepted; live units are a fatal ownership violation. */
void cleartty_count_budget_destroy(cleartty_count_budget *budget);
/* Require initialized live budget, otherwise ownership violation. */
uint64_t cleartty_count_budget_available(const cleartty_count_budget *budget);
/* Positive count, empty output, no alias with budget. Invalid pointers/count
 * return INVALID_ARGUMENT; invalid state/nonempty output INVALID_STATE; full
 * CAPACITY_EXCEEDED. All failures preserve budget/output. No callbacks/IO. */
cleartty_status cleartty_count_budget_reserve(cleartty_count_budget *budget, uint64_t count, cleartty_count_reservation *out);
/* Admission query: false for empty/exhausted/invalid group; no mutation. */
bool cleartty_count_reservation_ready(const cleartty_count_reservation *reservation);
/* Transfer ONE already charged unit to an empty lease. No change to used.
 * NULL => INVALID_ARGUMENT, exhausted/invalid/nonempty => INVALID_STATE.
 * Failure preserves both owners. Neither input nor output may alias. */
cleartty_status cleartty_count_reservation_take(cleartty_count_reservation *reservation, cleartty_count_lease *out);
/* Transfer an explicit positive group atomically to one unique owner. Same
 * output/lifetime rules as take; insufficient nonempty group => CAPACITY_EXCEEDED.
 * No counter change, allocation or callback. Example: take_many(&group,2,&workers),
 * close_and_join_backend(), then lease_release(&workers). */
cleartty_status cleartty_count_reservation_take_many(cleartty_count_reservation *reservation, uint64_t units, cleartty_count_lease *out);
/* Cancel only unused units; release a lease's exact units, AFTER its native
 * resource and readers stop. NULL/empty accepted, impossible counts terminate.
 * Both reset their owner, which can then be reused. Example:
 * reserve(&budget,1,&group); take(&group,&lease); cancel(&group);
 * close_and_join_resource(); release(&lease); destroy(&budget). */
void cleartty_count_reservation_cancel(cleartty_count_reservation *reservation);
void cleartty_count_lease_release(cleartty_count_lease *lease);
#endif
