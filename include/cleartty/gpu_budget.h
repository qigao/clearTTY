#ifndef CLEARTTY_GPU_BUDGET_H
#define CLEARTTY_GPU_BUDGET_H
#include <cleartty/status.h>
#include <stdint.h>
#include <atomic/atomic.h>

SALTS_ATOMIC_TYPE(gty_gpu_counter, uint64_t);
/* Address-stable process owner. Zero-initialize; never copy while active.
 * init/destroy are exclusive and require all borrowers quiescent. Concurrent
 * acquire/release/usage support multiple render workers, with immutable limit.
 * Counts logical texture/buffer bytes, not physical VRAM or driver metadata. */
typedef struct gty_gpu_budget {
    gty_gpu_counter used;
    uint64_t limit;
} gty_gpu_budget;

/* Positive limit required; already active returns INVALID_STATE. */
gty_status gty_gpu_budget_init(gty_gpu_budget *budget, uint64_t limit);
/* Nonzero acquire; full/overflow returns CAPACITY_EXCEEDED without mutation.
 * Release accepts zero; underflow returns INVALID_STATE without mutation.
 * Each successful acquire must have exactly one matching release. */
gty_status gty_gpu_budget_acquire(gty_gpu_budget *budget, uint64_t bytes);
gty_status gty_gpu_budget_release(gty_gpu_budget *budget, uint64_t bytes);
/* Snapshot only, not a reservation. Output is unchanged on invalid input. */
gty_status gty_gpu_budget_usage(const gty_gpu_budget *budget, uint64_t *bytes);
/* Live bytes forbid destruction. Successful destroy permits explicit re-init. */
gty_status gty_gpu_budget_destroy(gty_gpu_budget *budget);
#endif
