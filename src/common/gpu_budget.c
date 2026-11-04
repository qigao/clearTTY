#include <cleartty/gpu_budget.h>
#include <stdlib.h>

gty_status gty_gpu_budget_init(gty_gpu_budget *budget, uint64_t limit) {
    if (budget == NULL || limit == 0u) return GTY_INVALID_ARGUMENT;
    if (budget->limit != 0u) return GTY_INVALID_STATE;
    if (gty_gpu_counter_init(&budget->used, 0u) != SALTS_OK) abort();
    budget->limit = limit;
    return GTY_OK;
}
gty_status gty_gpu_budget_usage(const gty_gpu_budget *budget, uint64_t *bytes) {
    if (budget == NULL || bytes == NULL) return GTY_INVALID_ARGUMENT;
    if (budget->limit == 0u) return GTY_INVALID_STATE;
    if (gty_gpu_counter_load(&budget->used, memory_order_relaxed, bytes) != SALTS_OK) abort();
    return GTY_OK;
}
static gty_status gty_gpu_budget_change(gty_gpu_budget *budget, uint64_t bytes, bool acquire) {
    uint64_t current;
    gty_status status = gty_gpu_budget_usage(budget, &current);
    if (status != GTY_OK) return status;
    for (;;) {
        bool exchanged;
        if (acquire ? bytes > budget->limit-current : bytes > current)
            return acquire ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_STATE;
        if (gty_gpu_counter_compare_exchange(&budget->used, &current,
            acquire ? current+bytes : current-bytes,
            memory_order_relaxed, memory_order_relaxed, &exchanged) != SALTS_OK) abort();
        if (exchanged) return GTY_OK;
    }
}
gty_status gty_gpu_budget_acquire(gty_gpu_budget *budget, uint64_t bytes) {
    if (bytes == 0u) return GTY_INVALID_ARGUMENT;
    return gty_gpu_budget_change(budget, bytes, true);
}
gty_status gty_gpu_budget_release(gty_gpu_budget *budget, uint64_t bytes) {
    return gty_gpu_budget_change(budget, bytes, false);
}
gty_status gty_gpu_budget_destroy(gty_gpu_budget *budget) {
    uint64_t used;
    gty_status status = gty_gpu_budget_usage(budget, &used);
    if (status != GTY_OK) return status;
    if (used != 0u) return GTY_INVALID_STATE;
    budget->limit = 0u;
    return GTY_OK;
}
