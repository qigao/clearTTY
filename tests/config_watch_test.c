#include <cleartty/config_watch.h>
#include <tinytest.h>

suite("bounded configuration notification policy") {
    it("waits from the first change without extending its deadline for repeated edits") {
        cleartty_config_watch_state state = {0}; bool reload = true;
        check_equal(cleartty_config_watch_tick(&state,10u,200u,true,true,&reload),CLEARTTY_OK);
        check_false(reload); check_true(state.pending); check_equal(state.due_ms,UINT64_C(210));
        check_equal(cleartty_config_watch_tick(&state,209u,200u,true,true,&reload),CLEARTTY_OK);
        check_false(reload); check_equal(state.due_ms,UINT64_C(210));
        check_equal(cleartty_config_watch_tick(&state,210u,200u,true,true,&reload),CLEARTTY_OK);
        check_true(reload); check_false(state.pending);
        check_equal(cleartty_config_watch_tick(&state,211u,200u,false,true,&reload),CLEARTTY_OK);
        check_false(reload);
    }
    it("retains one due request while UI eligibility is blocked and delivers exactly once") {
        cleartty_config_watch_state state = {0}; bool reload;
        check_equal(cleartty_config_watch_tick(&state,0u,0u,true,false,&reload),CLEARTTY_OK);
        check_false(reload); check_true(state.pending);
        check_equal(cleartty_config_watch_tick(&state,10000u,0u,true,false,&reload),CLEARTTY_OK);
        check_false(reload); check_equal(state.due_ms,UINT64_C(0));
        check_equal(cleartty_config_watch_tick(&state,10001u,0u,false,true,&reload),CLEARTTY_OK);
        check_true(reload);
        check_equal(cleartty_config_watch_tick(&state,10001u,0u,false,true,&reload),CLEARTTY_OK);
        check_false(reload);
    }
    it("rejects clock and deadline failures without consuming pending state or output") {
        cleartty_config_watch_state state = {.clock_ms = 50u,.due_ms = 60u,.pending = true}; bool reload = true;
        check_equal(cleartty_config_watch_tick(&state,49u,0u,true,true,&reload),CLEARTTY_INVALID_ARGUMENT);
        check_true(reload); check_true(state.pending); check_equal(state.due_ms,UINT64_C(60));
        check_equal(cleartty_config_watch_tick(&state,50u,5001u,false,true,&reload),CLEARTTY_INVALID_ARGUMENT);
        check_equal(state.clock_ms,UINT64_C(50));
        state = (cleartty_config_watch_state){0};
        check_equal(cleartty_config_watch_tick(&state,UINT64_MAX,1u,true,true,&reload),CLEARTTY_CAPACITY_EXCEEDED);
        check_true(reload); check_false(state.pending); check_equal(state.clock_ms,UINT64_C(0));
        check_equal(cleartty_config_watch_tick(&state,UINT64_MAX,0u,true,true,&reload),CLEARTTY_OK);
        check_true(reload); check_false(state.pending);
        check_equal(cleartty_config_watch_tick(NULL,0u,0u,false,true,&reload),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_watch_tick(&state,UINT64_MAX,0u,false,true,NULL),CLEARTTY_INVALID_ARGUMENT);
    }
    it("uses the admitted maximum debounce without early delivery") {
        cleartty_config_watch_state state = {0}; bool reload;
        check_equal(cleartty_config_watch_tick(&state,100u,5000u,true,true,&reload),CLEARTTY_OK);
        check_false(reload);
        check_equal(cleartty_config_watch_tick(&state,5099u,0u,false,true,&reload),CLEARTTY_OK);
        check_false(reload);
        check_equal(cleartty_config_watch_tick(&state,5100u,0u,false,true,&reload),CLEARTTY_OK);
        check_true(reload);
    }
}
