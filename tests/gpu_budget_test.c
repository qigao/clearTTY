#include <cleartty/gpu_budget.h>
#include <salts/thread.h>
#include <tinytest.h>

typedef struct gpu_worker {
    gty_gpu_budget *budget;
    gty_status status;
    uint64_t accepted, rejected;
} gpu_worker;
static void gpu_contend(void *context) {
    gpu_worker *worker = context;
    for (unsigned i = 0u; i < 20000u; ++i) {
        gty_status status = gty_gpu_budget_acquire(worker->budget,7u);
        if (status == GTY_CAPACITY_EXCEEDED) { ++worker->rejected; continue; }
        if (status != GTY_OK) { worker->status = status; return; }
        ++worker->accepted;
        status = gty_gpu_budget_release(worker->budget,7u);
        if (status != GTY_OK) { worker->status = status; return; }
    }
}
suite("process GPU byte budget") {
    static gty_gpu_budget budget;
    static cmeta_thread_t threads[4];
    static gpu_worker workers[4];
    before_each() { check_equal(gty_gpu_budget_init(&budget,100u),GTY_OK); }
    after_each() {
        for (size_t i = 0u; i < 4u; ++i) if (threads[i] != NULL)
            check_equal(cmeta_thread_join(&threads[i]),SALTS_OK);
        uint64_t used = 1u;
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK); check_equal(used,UINT64_C(0));
        check_equal(gty_gpu_budget_destroy(&budget),GTY_OK);
    }
    it("rejects invalid lifecycle and leaves output unchanged") {
        uint64_t used = 99u; gty_gpu_budget inactive = {0};
        check_equal(gty_gpu_budget_init(NULL,100u),GTY_INVALID_ARGUMENT);
        check_equal(gty_gpu_budget_init(&inactive,0u),GTY_INVALID_ARGUMENT);
        check_equal(gty_gpu_budget_init(&budget,100u),GTY_INVALID_STATE);
        check_equal(gty_gpu_budget_acquire(&inactive,1u),GTY_INVALID_STATE);
        check_equal(gty_gpu_budget_usage(&inactive,&used),GTY_INVALID_STATE); check_equal(used,UINT64_C(99));
        check_equal(gty_gpu_budget_usage(&budget,NULL),GTY_INVALID_ARGUMENT);
        check_equal(gty_gpu_budget_acquire(&budget,0u),GTY_INVALID_ARGUMENT);
        check_equal(gty_gpu_budget_destroy(&inactive),GTY_INVALID_STATE);
    }
    it("admits the exact cap and rejects excess and underflow without mutation") {
        uint64_t used;
        check_equal(gty_gpu_budget_acquire(&budget,60u),GTY_OK);
        check_equal(gty_gpu_budget_acquire(&budget,40u),GTY_OK);
        check_equal(gty_gpu_budget_acquire(&budget,1u),GTY_CAPACITY_EXCEEDED);
        check_equal(gty_gpu_budget_release(&budget,101u),GTY_INVALID_STATE);
        check_equal(gty_gpu_budget_destroy(&budget),GTY_INVALID_STATE);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK); check_equal(used,UINT64_C(100));
        check_equal(gty_gpu_budget_release(&budget,60u),GTY_OK);
        check_equal(gty_gpu_budget_acquire(&budget,61u),GTY_CAPACITY_EXCEEDED);
        check_equal(gty_gpu_budget_release(&budget,40u),GTY_OK);
        check_equal(gty_gpu_budget_release(&budget,1u),GTY_INVALID_STATE);
        check_equal(gty_gpu_budget_release(&budget,0u),GTY_OK);
    }
    it("checks uint64 overflow without saturation") {
        uint64_t used;
        check_equal(gty_gpu_budget_destroy(&budget),GTY_OK);
        check_equal(gty_gpu_budget_init(&budget,UINT64_MAX),GTY_OK);
        check_equal(gty_gpu_budget_acquire(&budget,UINT64_MAX-1u),GTY_OK);
        check_equal(gty_gpu_budget_acquire(&budget,2u),GTY_CAPACITY_EXCEEDED);
        check_equal(gty_gpu_budget_acquire(&budget,1u),GTY_OK);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK); check_equal(used,UINT64_MAX);
        check_equal(gty_gpu_budget_acquire(&budget,UINT64_MAX),GTY_CAPACITY_EXCEEDED);
        check_equal(gty_gpu_budget_release(&budget,UINT64_MAX),GTY_OK);
    }
    it("shares a hard limit among four concurrent render owners") {
        check_equal(gty_gpu_budget_destroy(&budget),GTY_OK);
        check_equal(gty_gpu_budget_init(&budget,14u),GTY_OK);
        for (size_t i = 0u; i < 4u; ++i) {
            workers[i] = (gpu_worker){.budget=&budget};
            check_equal(cmeta_thread_create(&threads[i],gpu_contend,&workers[i]),SALTS_OK);
        }
        uint64_t attempts = 0u, accepted = 0u;
        for (size_t i = 0u; i < 4u; ++i) {
            check_equal(cmeta_thread_join(&threads[i]),SALTS_OK);
            check_equal(workers[i].status,GTY_OK);
            attempts += workers[i].accepted+workers[i].rejected; accepted += workers[i].accepted;
        }
        check_equal(attempts,UINT64_C(80000)); check_true(accepted > 0u);
    }
}
