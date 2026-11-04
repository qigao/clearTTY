#include <stddef.h>
#include <wchar.h>
#include <tre/tre.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <string.h>

static void *tre_probe_allocate(void *context,size_t bytes) {
    stl_allocator allocator=allocation_probe_allocator(context);
    void *storage=NULL;
    return allocator.allocate(allocator.context,bytes,&storage)==STL_OK?storage:NULL;
}
static tre_allocator_t tre_probe_allocator(allocation_probe *probe) {
    return (tre_allocator_t){probe,tre_probe_allocate,allocation_probe_deallocate};
}
typedef struct tre_nested_probe {
    allocation_probe *outer,*inner;
    int result;
} tre_nested_probe;
static void *tre_nested_allocate(void *context,size_t bytes) {
    tre_nested_probe *probe=context;
    if(probe->outer->calls==4u) {
        regex_t nested={0};tre_allocator_t allocator=tre_probe_allocator(probe->inner);
        probe->result=tre_regwncomp_with_allocator(&nested,L"(inner)",7u,REG_EXTENDED,&allocator);
        tre_regfree(&nested);
    }
    return tre_probe_allocate(probe->outer,bytes);
}
static void tre_nested_deallocate(void *context,void *storage,size_t bytes) {
    tre_nested_probe *probe=context;allocation_probe_deallocate(probe->outer,storage,bytes);
}

suite("TRE explicit instance allocation lifecycle") {
    static allocation_probe memory,other;
    static regex_t expression,inner;
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        other=memory; expression=(regex_t){0}; inner=(regex_t){0};
    }
    after_each() {
        tre_regfree(&inner); tre_regfree(&expression);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        check_equal(other.used,(size_t)0u); check_equal(other.live,(size_t)0u);
    }
    it("requires both callbacks and preserves an occupied output") {
        tre_allocator_t allocator=tre_probe_allocator(&memory);
        check_equal(tre_regwncomp_with_allocator(&expression,L"x",1u,REG_EXTENDED,NULL),REG_EINVAL);
        tre_allocator_t partial=allocator; partial.allocate=NULL;
        check_equal(tre_regwncomp_with_allocator(&expression,L"x",1u,REG_EXTENDED,&partial),REG_EINVAL);
        partial=allocator; partial.deallocate=NULL;
        check_equal(tre_regwncomp_with_allocator(&expression,L"x",1u,REG_EXTENDED,&partial),REG_EINVAL);
        check_equal(memory.calls,(size_t)0u);
        check_equal(tre_regwncomp_with_allocator(&expression,L"x",1u,REG_EXTENDED,&allocator),REG_OK);
        regex_t saved=expression; size_t calls=memory.calls;
        check_equal(tre_regwncomp_with_allocator(&expression,L"y",1u,REG_EXTENDED,&allocator),REG_EINVAL);
        check_equal(&expression,&saved,sizeof(saved)); check_equal(memory.calls,calls);
    }
    wchar_t deep[194];
    for(size_t depth=0u;depth<96u;++depth) { deep[depth]='('; deep[97u+depth]=')'; }
    deep[96]='x';deep[193]=0;
    const wchar_t *patterns[]={L"([a-z]+):([0-9]{1,4})",L"(ab)\\1",L"abc{~1}",deep};
    const wchar_t *inputs[]={L"file:123",L"abab",L"abd",L"x"};
    for (size_t kind=0u;kind<4u;++kind) {
    it("copies descriptor through compile match and exact release engine=%zu",kind) {
        tre_allocator_t allocator=tre_probe_allocator(&memory);
        check_equal(tre_regwncomp_with_allocator(&expression,patterns[kind],wcslen(patterns[kind]),REG_EXTENDED,&allocator),REG_OK);
        memset(&allocator,0,sizeof(allocator));
        regmatch_t matches[3];
        check_equal(tre_regwexec(&expression,inputs[kind],3u,matches,0),REG_OK);
        check_equal(matches[0].rm_so,0); check_greater(matches[0].rm_eo,0);
    }
    it("rejects every actual compile allocation without retry or retained storage engine=%zu",kind) {
        tre_allocator_t allocator=tre_probe_allocator(&memory);
        check_equal(tre_regwncomp_with_allocator(&expression,patterns[kind],wcslen(patterns[kind]),REG_EXTENDED,&allocator),REG_OK);
        size_t calls=memory.calls; tre_regfree(&expression);
        for (size_t point=1u;point<=calls;++point) {
            memory.calls=0u; memory.fail_at=point;
            check_equal(tre_regwncomp_with_allocator(&expression,patterns[kind],wcslen(patterns[kind]),REG_EXTENDED,&allocator),REG_ESPACE);
            check_equal(memory.calls,point); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        }
    }
    it("makes match refusal terminal until free for every matcher allocation engine=%zu",kind) {
        tre_allocator_t allocator=tre_probe_allocator(&memory); regmatch_t matches[3];
        check_equal(tre_regwncomp_with_allocator(&expression,patterns[kind],wcslen(patterns[kind]),REG_EXTENDED,&allocator),REG_OK);
        size_t compiled_calls=memory.calls;
        check_equal(tre_regwexec(&expression,inputs[kind],3u,matches,0),REG_OK);
        size_t count=memory.calls-compiled_calls; check_greater(count,(size_t)0u);
        tre_regfree(&expression);
        for (size_t point=1u;point<=count;++point) {
            memory.calls=0u; memory.fail_at=0u;
            check_equal(tre_regwncomp_with_allocator(&expression,patterns[kind],wcslen(patterns[kind]),REG_EXTENDED,&allocator),REG_OK);
            memory.fail_at=memory.calls+point;
            check_equal(tre_regwexec(&expression,inputs[kind],3u,matches,0),REG_ESPACE);
            check_equal(memory.calls,memory.fail_at);
            size_t failed_calls=memory.calls;
            check_equal(tre_regwexec(&expression,inputs[kind],3u,matches,0),REG_ESPACE);
            check_equal(memory.calls,failed_calls); tre_regfree(&expression);
            check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        }
    }
    }
    it("admits measured exact peak and rejects one byte short") {
        tre_allocator_t allocator=tre_probe_allocator(&memory);
        check_equal(tre_regwncomp_with_allocator(&expression,L"([ab]+){2,4}",12u,REG_EXTENDED,&allocator),REG_OK);
        size_t peak=memory.peak; tre_regfree(&expression); memory.limit=peak;
        check_equal(tre_regwncomp_with_allocator(&expression,L"([ab]+){2,4}",12u,REG_EXTENDED,&allocator),REG_OK);
        tre_regfree(&expression); memory.limit=peak-1u;
        check_equal(tre_regwncomp_with_allocator(&expression,L"([ab]+){2,4}",12u,REG_EXTENDED,&allocator),REG_ESPACE);
        check_equal(memory.used,(size_t)0u);
    }
    it("isolates a failing inner instance while the outer graph remains usable") {
        tre_allocator_t outer_allocator=tre_probe_allocator(&memory),inner_allocator=tre_probe_allocator(&other);
        check_equal(tre_regwncomp_with_allocator(&expression,L"(abc)",5u,REG_EXTENDED,&outer_allocator),REG_OK);
        other.fail_at=3u;
        check_equal(tre_regwncomp_with_allocator(&inner,L"(def)",5u,REG_EXTENDED,&inner_allocator),REG_ESPACE);
        check_equal(other.used,(size_t)0u); regmatch_t matches[2];
        check_equal(tre_regwexec(&expression,L"abc",2u,matches,0),REG_OK);
        check_equal(matches[1].rm_eo,3);
    }
    for(unsigned refusal=0u;refusal<2u;++refusal) {
    it("permits an independent construction inside an allocation callback refusal=%u",refusal) {
        other.fail_at=refusal!=0u?3u:0u;
        static tre_nested_probe probe;
        probe=(tre_nested_probe){&memory,&other,REG_NOMATCH};
        tre_allocator_t allocator={&probe,tre_nested_allocate,tre_nested_deallocate};
        check_equal(tre_regwncomp_with_allocator(&expression,L"(outer)",7u,REG_EXTENDED,&allocator),REG_OK);
        check_equal(probe.result,refusal!=0u?REG_ESPACE:REG_OK);
        check_equal(other.used,(size_t)0u);regmatch_t matches[2];
        check_equal(tre_regwexec(&expression,L"outer",2u,matches,0),REG_OK);
        tre_regfree(&expression); /* callback context expires after explicit free */
        check_equal(memory.used,(size_t)0u);
    }
    }
    it("preserves standard vendor construction and narrow matching semantics") {
        check_equal(tre_regcomp(&expression,"(abc)",REG_EXTENDED),REG_OK);
        regmatch_t matches[2];check_equal(tre_regexec(&expression,"abc",2u,matches,0),REG_OK);
        check_equal(matches[1].rm_eo,3);check_equal(memory.calls,(size_t)0u);
    }
    it("keeps caller output unchanged on syntax error and allocation refusal") {
        tre_allocator_t allocator=tre_probe_allocator(&memory);expression.re_nsub=23u;
        check_equal(tre_regwncomp_with_allocator(&expression,L"(",1u,REG_EXTENDED,&allocator),REG_EPAREN);
        check_equal(expression.re_nsub,(size_t)23u);check_equal(memory.used,(size_t)0u);
        memory.fail_at=memory.calls+3u;
        check_equal(tre_regwncomp_with_allocator(&expression,L"x",1u,REG_EXTENDED,&allocator),REG_ESPACE);
        check_equal(expression.re_nsub,(size_t)23u);check_equal(memory.used,(size_t)0u);
    }
}
