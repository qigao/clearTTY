#ifndef CLEARTTY_APP_LANGUAGE_CASES_H
#define CLEARTTY_APP_LANGUAGE_CASES_H
#include <hb.h>
#include <threads/threads.h>

typedef struct app_lang_worker {sync_thread_t thread;unsigned index;bool success;} app_lang_worker;
static void app_lang_run(void *context) {
    app_lang_worker *worker=context;worker->success=true;
    for(unsigned i=0u;i<16u;++i){char key[64];int n=fmt(key,sizeof(key),"process-language-{}-{}",worker->index,i);
        if(n<=0 || (size_t)n>=sizeof(key) || hb_language_from_string(key,-1)==HB_LANGUAGE_INVALID){worker->success=false;break;}}
}
static cleartty_status app_lang_prepare(app_process *process,win32_app *app,stl_allocator allocator) {
    *process=(app_process){0};*app=(win32_app){0};process->initial=app;app->process=process;
    cleartty_config_defaults(&app->config);app->config.limits=(cleartty_limits_config){.windows_max=8u,.sessions_max=64u,.tabs_max=8u,.runtime_threads_max=1024u,.panes_per_tab_max=16u,.gpu_storage_bytes_max=UINT64_C(1073741824)};
    cleartty_status status=app_memory_open(process,allocator);if(status!=CLEARTTY_OK)return status;
    stl_allocator language={process,app_language_allocate,app_language_deallocate};
    return cleartty_font_language_open(language,&process->language_owner);
}

suite("language cases: native Process ownership") {
    group("language cases:") {
    static app_process process;static win32_app app;static allocation_probe probe;
    static cleartty_owned_bytes retained;static app_lang_worker workers[4];
    before_each(){probe=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};}
    after_each(){for(unsigned i=0u;i<4u;++i)if(workers[i].thread!=NULL){check_equal(sync_thread_join(&workers[i].thread),SALTS_OK);sync_thread_destroy(&workers[i].thread);}
        if(process.windows!=NULL)app_process_close(&process);cleartty_owned_bytes_destroy(&retained);app_release_storage(&app);
        check_equal(cleartty_font_language_close(&process.language_owner),CLEARTTY_OK);if(process.memory_open)check_equal(app_memory_close(&process),CLEARTTY_OK);check_equal(probe.used,(size_t)0u);check_equal(probe.live,(size_t)0u);}
    it("keeps language storage in the original total before activation and after actual Process finish") {
        check_equal(app_lang_prepare(&process,&app,allocation_probe_allocator(&probe)),CLEARTTY_OK);uint64_t language=app_language_bytes(&process);check_greater(language,UINT64_C(0));check_equal(app_cpu_bytes(&process),language);check_false(process.cpu_active);
        check_equal(app_memory_close(&process),CLEARTTY_INVALID_STATE);check_equal(app_process_prepare(&process),CLEARTTY_OK);check_true(process.cpu_active);check_greater(app_cpu_bytes(&process),language);
        app_process_close(&process);check_false(process.cpu_active);check_equal(process.control.phase,CLEARTTY_PROCESS_CLOSED);check_equal(process.control.failure,CLEARTTY_OK);check_true(app_runtime_drained(&process));check_equal(app_cpu_bytes(&process),language);
        check_equal(app_memory_close(&process),CLEARTTY_INVALID_STATE);app_bootstrap_context context={.app=&app,.process=&process};app_bootstrap_release(&context);
        check_false(process.memory_open);check_false(cleartty_font_language_active(&process.language_owner));check_equal(probe.used,(size_t)0u);check_equal(cleartty_font_language_status(),CLEARTTY_INVALID_STATE);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("rolls back every runtime preparation refusal while retaining process-language bytes capacity=%u",capacity) {
        check_equal(app_lang_prepare(&process,&app,allocation_probe_allocator(&probe)),CLEARTTY_OK);size_t before=probe.calls;check_equal(app_process_prepare(&process),CLEARTTY_OK);size_t requests=probe.calls-before;check_greater(requests,(size_t)0u);app_process_close(&process);
        check_equal(cleartty_font_language_close(&process.language_owner),CLEARTTY_OK);check_equal(app_memory_close(&process),CLEARTTY_OK);check_equal(probe.used,(size_t)0u);
        for(size_t point=1u;point<=requests;++point){probe=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};check_equal(app_lang_prepare(&process,&app,allocation_probe_allocator(&probe)),CLEARTTY_OK);uint64_t language=app_language_bytes(&process);probe.fail_at=probe.calls+point;
            check_equal(app_process_prepare(&process),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_false(process.cpu_active);check_true(app_runtime_drained(&process));check_equal(app_cpu_bytes(&process),language);check_equal(probe.used,(size_t)language);
            check_null(process.windows);check_null(process.session_registry);check_null(process.tab_registry);check_equal(cleartty_font_language_close(&process.language_owner),CLEARTTY_OK);check_equal(app_memory_close(&process),CLEARTTY_OK);check_equal(probe.used,(size_t)0u);
        }
    }}
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=2u;++point){
    it("reports each startup language refusal through the selected ledger without leaving charges capacity=%u point=%zu",capacity,point) {
        probe.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;probe.fail_at=point;check_equal(app_lang_prepare(&process,&app,allocation_probe_allocator(&probe)),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_false(cleartty_font_language_active(&process.language_owner));check_equal(app_language_bytes(&process),UINT64_C(0));check_equal(app_cpu_bytes(&process),UINT64_C(0));check_equal(probe.calls,point);check_equal(probe.used,(size_t)0u);
    }}}
    it("keeps concurrent language admissions separate from GUI-retained ownership") {
        check_equal(app_lang_prepare(&process,&app,cleartty_heap_allocator()),CLEARTTY_OK);
        for(unsigned i=0u;i<4u;++i){workers[i]=(app_lang_worker){.index=i};check_equal(sync_thread_create(&workers[i].thread,app_lang_run,&workers[i]),SALTS_OK);}
        check_equal(cleartty_owned_bytes_copy(app_retained_allocator(&process),vstr_from_cstr("retained-while-interning"),64u,&retained),CLEARTTY_OK);
        for(unsigned i=0u;i<4u;++i){check_equal(sync_thread_join(&workers[i].thread),SALTS_OK);sync_thread_destroy(&workers[i].thread);check_true(workers[i].success);}
        check_equal(process.retained_bytes,(uint64_t)retained.bytes.len+1u);check_true(app_runtime_drained(&process));check_equal(app_cpu_bytes(&process),process.retained_bytes+app_language_bytes(&process));
        check_equal(cleartty_font_language_close(&process.language_owner),CLEARTTY_OK);check_equal(app_language_bytes(&process),UINT64_C(0));check_equal(app_cpu_bytes(&process),process.retained_bytes);check_equal(app_memory_close(&process),CLEARTTY_INVALID_STATE);
    }
    it("keeps language admission overflow before upstream callbacks") {
        check_equal(app_lang_prepare(&process,&app,allocation_probe_allocator(&probe)),CLEARTTY_OK);uint64_t language=app_language_bytes(&process);size_t calls=probe.calls;
        size_t held=(size_t)(UINT64_MAX-language-4u);check_true(app_cpu_charge(&process,held));void *storage=NULL;
        check_equal(app_language_allocate(&process,8u,&storage),STL_CAPACITY_EXCEEDED);check_null(storage);check_equal(probe.calls,calls);check_equal(app_language_bytes(&process),language);app_cpu_release(&process,held);
    }
    }
}
#endif
