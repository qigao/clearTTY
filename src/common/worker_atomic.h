#ifndef CLEARTTY_WORKER_ATOMIC_H
#define CLEARTTY_WORKER_ATOMIC_H

#include <atomic/atomic.h>
#include <stdlib.h>

/* Keep the ordering of the original interlocked operations. The slot and
 * order are fixed here, so a rejected operation is a programming error. */
SALTS_ATOMIC_TYPE(worker_state, int32_t);
SALTS_ATOMIC_INTEGER_TYPE(worker_count, uint64_t);

static inline void state_init(worker_state *slot, int32_t value) {
    if (worker_state_init(slot, value) != SALTS_OK) abort();
}
static inline int32_t state_load(const worker_state *slot) {
    int32_t value;
    if (worker_state_load(slot, memory_order_seq_cst, &value) != SALTS_OK) abort();
    return value;
}
static inline int32_t state_exchange(worker_state *slot, int32_t value) {
    int32_t previous;
    if (worker_state_exchange(slot, value, memory_order_seq_cst, &previous) != SALTS_OK) abort();
    return previous;
}
/* Return the observed value on both success and failure. */
static inline int32_t state_cas(worker_state *slot, int32_t expected, int32_t desired) {
    bool exchanged;
    if (worker_state_compare_exchange(slot, &expected, desired, memory_order_seq_cst,
            memory_order_seq_cst, &exchanged) != SALTS_OK) abort();
    return expected;
}
static inline void count_init(worker_count *slot) {
    if (worker_count_init(slot, 0) != SALTS_OK) abort();
}
static inline uint64_t count_load(const worker_count *slot) {
    uint64_t value;
    if (worker_count_load(slot, memory_order_seq_cst, &value) != SALTS_OK) abort();
    return value;
}
static inline void count_store(worker_count *slot, uint64_t value) {
    if (worker_count_store(slot, value, memory_order_seq_cst) != SALTS_OK) abort();
}
static inline void count_add(worker_count *slot, uint64_t value) {
    uint64_t previous;
    if (worker_count_fetch_add(slot, value, memory_order_seq_cst, &previous) != SALTS_OK) abort();
}
#endif
