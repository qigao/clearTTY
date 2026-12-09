#include <cleartty/gpu_budget.h>
#include <stdlib.h>

cleartty_status cleartty_gpu_budget_init(cleartty_gpu_budget *budget, uint64_t limit) {
    if (budget == NULL || limit == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (budget->limit != 0u) return CLEARTTY_INVALID_STATE;
    if (cleartty_gpu_counter_init(&budget->used, 0u) != SALTS_OK) abort();
    budget->limit = limit;
    return CLEARTTY_OK;
}
cleartty_status cleartty_gpu_budget_usage(const cleartty_gpu_budget *budget, uint64_t *bytes) {
    if (budget == NULL || bytes == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (budget->limit == 0u) return CLEARTTY_INVALID_STATE;
    if (cleartty_gpu_counter_load(&budget->used, memory_order_relaxed, bytes) != SALTS_OK) abort();
    return CLEARTTY_OK;
}
static cleartty_status gpu_budget_change(cleartty_gpu_budget *budget, uint64_t bytes, bool acquire) {
    uint64_t current;
    cleartty_status status = cleartty_gpu_budget_usage(budget, &current);
    if (status != CLEARTTY_OK) return status;
    for (;;) {
        bool exchanged;
        if (acquire ? bytes > budget->limit-current : bytes > current)
            return acquire ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_STATE;
        if (cleartty_gpu_counter_compare_exchange(&budget->used, &current,
            acquire ? current+bytes : current-bytes,
            memory_order_relaxed, memory_order_relaxed, &exchanged) != SALTS_OK) abort();
        if (exchanged) return CLEARTTY_OK;
    }
}
cleartty_status cleartty_gpu_budget_acquire(cleartty_gpu_budget *budget, uint64_t bytes) {
    if (bytes == 0u) return CLEARTTY_INVALID_ARGUMENT;
    return gpu_budget_change(budget, bytes, true);
}
cleartty_status cleartty_gpu_budget_release(cleartty_gpu_budget *budget, uint64_t bytes) {
    return gpu_budget_change(budget, bytes, false);
}
cleartty_status cleartty_gpu_budget_destroy(cleartty_gpu_budget *budget) {
    uint64_t used;
    cleartty_status status = cleartty_gpu_budget_usage(budget, &used);
    if (status != CLEARTTY_OK) return status;
    if (used != 0u) return CLEARTTY_INVALID_STATE;
    budget->limit = 0u;
    return CLEARTTY_OK;
}
