#include <cleartty/hints.h>
#include <tinytest.h>
#include <string.h>
#include <core/tstr.h>
#include "allocation_fixture.h"

static cleartty_hint_config hint_config(void) {
    return (cleartty_hint_config){.id=vstr_from_cstr("files"),.source=vstr_from_cstr("regex"),
        .pattern=vstr_from_cstr("([^:]+):([0-9]+):([0-9]+)"),.action=vstr_from_cstr("command"),
        .target=vstr_from_cstr("1"),.alphabet=vstr_from_cstr("asdf"),.matches=vstr_from_cstr("64"),
        .work=vstr_from_cstr("65536"),.text_bytes=vstr_from_cstr("65536"),.storage_bytes=vstr_from_cstr("1048576"),
        .executable=vstr_from_cstr("C:/Tools/editor.exe"),.arg1=vstr_from_cstr("--goto"),.arg2=vstr_from_cstr("{1}:{2}:{3}"),
        .arg3=vstr_from_cstr("{cwd}"),.arg4=vstr_from_cstr("{{literal}}")};
}
typedef struct hint_port_probe { unsigned copies,opens,commands;cleartty_status status;const cleartty_hint_plan *plan; } hint_port_probe;
static cleartty_status probe_copy(void *self,vstr text) { hint_port_probe *p=self;++p->copies;return text.len==0u ? CLEARTTY_INVALID_DATA:p->status; }
static cleartty_status probe_open(void *self,vstr text) { hint_port_probe *p=self;++p->opens;return text.len==0u ? CLEARTTY_INVALID_DATA:p->status; }
static cleartty_status probe_command(void *self,const cleartty_hint_plan *plan) { hint_port_probe *p=self;++p->commands;p->plan=plan;return p->status; }
CMETA_IMPLEMENTS(cleartty_hint_port,hint_probe,0u,.copy=probe_copy,.open=probe_open,.command=probe_command);

suite("explicit hint rules labels and independent plans") {
    static cleartty_hint_config config;
    static cleartty_hint_rule rule;
    static cleartty_hint_plan plan;
    static allocation_probe memory;
    static vstr field,groups[CLEARTTY_REGEX_MAX_CAPTURES+1];
    static tstr large;
    const vstr empty={0};
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        config=hint_config();rule=(cleartty_hint_rule){.target=23u};field=vstr_from_cstr("unchanged");
        memset(groups,0,sizeof(groups));groups[0]=vstr_from_cstr("a.c:12:3");groups[1]=vstr_from_cstr("a.c");
        groups[2]=vstr_from_cstr("12");groups[3]=vstr_from_cstr("3");
    }
    after_each() { cleartty_hint_plan_reset(&plan);tstr_free(large);large=NULL; check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u); }
    for(unsigned capacity=0u;capacity<2u;++capacity) {
    it("uses the selected rule compiler allocator and rolls back every refusal capacity=%u",capacity) {
        check_equal(cleartty_hint_rule_compile(allocation_probe_allocator(&memory),&config,&rule,&field),CLEARTTY_OK);
        size_t calls=memory.calls;check_greater(calls,(size_t)1u);
        for(size_t point=1u;point<=calls;++point) {
            memory.calls=0u;memory.fail_at=point;memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
            rule=(cleartty_hint_rule){.target=23u};field=vstr_from_cstr("unchanged");
            check_equal(cleartty_hint_rule_compile(allocation_probe_allocator(&memory),&config,&rule,&field),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_equal(rule.target,(size_t)23u);check_equal(memory.calls,point);check_equal(memory.used,(size_t)0u);
        }
    }
    }
    it("compiles bounded file line column policy and independently expands arguments and cwd") {
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK);
        check_equal(rule.captures,(size_t)3u);check_equal(rule.argument_count,(size_t)4u);check_equal(rule.limits.matches,(size_t)64u);
        check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/work \xe4\xb8\xad"),&plan),CLEARTTY_OK);
        check_equal(plan.arguments[0].bytes.data,"--goto");check_equal(plan.arguments[1].bytes.data,"a.c:12:3");
        check_equal(plan.arguments[2].bytes.data,"C:/work \xe4\xb8\xad");check_equal(plan.arguments[3].bytes.data,"{literal}");
        groups[1]=vstr_from_cstr("changed");check_equal(plan.target.bytes.data,"a.c");check_equal(plan.arguments[1].bytes.data,"a.c:12:3");
        check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/x"),&plan),CLEARTTY_INVALID_STATE);check_equal(plan.target.bytes.data,"a.c");
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=9u;++point) {
    it("cleans every independently selected plan field refusal capacity=%u point=%zu",capacity,point) {
        config.arg5=vstr_from_cstr("{0}"); config.arg6=vstr_from_cstr("{3}");
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK); check_equal(rule.argument_count,(size_t)6u);
        memory.fail_at=point; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/work"),&plan),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls,point); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        check_null(plan.target.bytes.data); check_null(plan.executable.bytes.data); check_null(plan.directory.bytes.data);
        check_equal(plan.argument_count,(size_t)0u);
        for (size_t i=0u;i<CLEARTTY_HINT_MAX_ARGUMENTS;++i) { check_null(plan.arguments[i].bytes.data); check_null(plan.arguments[i].allocator.allocate); }
        check_equal(groups[1].data,"a.c");
    }
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits the exact complete immutable plan footprint short=%u",short_limit) {
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK);
        check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/work"),&plan),CLEARTTY_OK);
        size_t extent=plan.target.bytes.len+plan.executable.bytes.len+plan.directory.bytes.len+3u;
        for (size_t i=0u;i<plan.argument_count;++i) extent+=plan.arguments[i].bytes.len+1u;
        check_equal(memory.used,extent); check_equal(memory.peak,extent); check_equal(memory.live,3u+plan.argument_count);
        cleartty_hint_plan_reset(&plan); memory.limit=extent-short_limit; memory.peak=memory.calls=0u;
        check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/work"),&plan),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        if (short_limit==0u) { check_equal(memory.used,extent); check_equal(memory.peak,extent); }
        else { check_null(plan.target.bytes.data); check_equal(memory.used,(size_t)0u); }
    }
    }
    it("copies target executable directory and expansions independently of borrowed sources") {
        char target[]="a.c",directory[]="C:/work",executable[]="C:/Tools/editor.exe";
        config.executable=vstr_from_cstr(executable); groups[1]=vstr_from_cstr(target);
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK);
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(cleartty_hint_plan_create(allocator,&rule,groups,vstr_from_cstr(directory),&plan),CLEARTTY_OK); allocator=(stl_allocator){0};
        check_null(allocator.allocate); target[0]='X'; directory[0]='D'; executable[0]='D';
        check_equal(plan.target.bytes.data,"a.c"); check_equal(plan.arguments[1].bytes.data,"a.c:12:3");
        check_equal(plan.directory.bytes.data,"C:/work"); check_equal(plan.executable.bytes.data,"C:/Tools/editor.exe");
        check_true(plan.target.allocator.context==&memory); check_true(plan.arguments[3].allocator.context==&memory);
    }
    it("rejects missing allocator and an occupied final argument slot before copying") {
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK); stl_allocator absent={0};
        check_equal(cleartty_hint_plan_create(absent,&rule,groups,vstr_from_cstr("C:/x"),&plan),CLEARTTY_INVALID_ARGUMENT);
        check_equal(memory.calls,(size_t)0u);
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&memory),vstr_from_cstr("kept"),4u,&plan.arguments[5]),CLEARTTY_OK);
        const char *identity=plan.arguments[5].bytes.data;
        check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/x"),&plan),CLEARTTY_INVALID_STATE);
        check_true(plan.arguments[5].bytes.data==identity); check_equal(memory.calls,(size_t)1u);
    }
    it("rejects missing captures malformed templates and holes without publishing a rule") {
        config.arg2=vstr_from_cstr("{4}");
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);check_equal(rule.target,(size_t)23u);
        config.arg2=vstr_from_cstr("{1");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config.arg2=(vstr){0};check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config=hint_config();config.arg1=vstr_from_cstr("{unknown}");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
    }
    it("rejects unsupported ERE dialects and oversized pattern expansion") {
        config.pattern=vstr_from_cstr("(a)\\1");
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);check_true(vstr_eq(field,vstr_from_cstr("pattern")));
        config.pattern=vstr_from_cstr("(.{64}){64}");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_CAPACITY_EXCEEDED);
    }
    it("rejects invalid quotas alphabet source action and target domains") {
        config.alphabet=vstr_from_cstr("aba");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config=hint_config();config.work=vstr_from_cstr("0");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config=hint_config();config.matches=vstr_from_cstr("257");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config=hint_config();config.storage_bytes=vstr_from_cstr("67108865");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config=hint_config();config.target=vstr_from_cstr("4");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config=hint_config();config.source=vstr_from_cstr("auto");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config=hint_config();config.action=vstr_from_cstr("shell");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config=hint_config();config.executable=vstr_from_cstr("editor.exe");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
    }
    it("admits hyperlink policy only within its existing intrinsic limits and group zero") {
        config=(cleartty_hint_config){.source=vstr_from_cstr("hyperlink"),.action=vstr_from_cstr("copy"),
            .target=vstr_from_cstr("0"),.alphabet=vstr_from_cstr("ab"),.matches=vstr_from_cstr("64")};
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK);check_equal(rule.captures,(size_t)0u);
        config.work=vstr_from_cstr("1");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
        config.work=(vstr){0};config.matches=vstr_from_cstr("65");check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_INVALID_DATA);
    }
    it("refuses missing runtime groups and cwd instead of substituting empty values") {
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK);
        groups[2]=(vstr){0};check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/x"),&plan),CLEARTTY_INVALID_DATA);check_null(plan.target.bytes.data);
        groups[2]=vstr_from_cstr("12");check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,empty,&plan),CLEARTTY_INVALID_DATA);check_null(plan.target.bytes.data);
        groups[2]=vstr_from_cstr("\n");check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/x"),&plan),CLEARTTY_INVALID_DATA);check_null(plan.target.bytes.data);
    }
    it("bounds aggregate argument expansion and rolls back every partial plan") {
        config.arg1=config.arg2=config.arg3=vstr_from_cstr("{2}");config.arg4=(vstr){0};
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK);
        large=tstr_new_len(NULL,32768u);check_not_null(large);memset(large,'x',32768u);groups[2]=tstr_to_v(large);
        check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/x"),&plan),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(plan.target.bytes.data);check_null(plan.arguments[0].bytes.data);check_equal(plan.argument_count,(size_t)0u);
    }
    it("keeps native-opening HTTP policy separate from generic regex copy and commands") {
        config=hint_config();config.action=vstr_from_cstr("open");config.executable=config.arg1=config.arg2=config.arg3=config.arg4=(vstr){0};
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK);
        groups[1]=vstr_from_cstr("file:///C:/secret");check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,empty,&plan),CLEARTTY_INVALID_DATA);
        groups[1]=vstr_from_cstr("https://example.test/a");check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,empty,&plan),CLEARTTY_OK);
        check_equal(plan.target.bytes.data,"https://example.test/a");
    }
    it("dispatches exactly one explicit admitted port and propagates its original failure") {
        check_equal(cleartty_hint_rule_compile(cleartty_heap_allocator(),&config,&rule,&field),CLEARTTY_OK);
        check_equal(cleartty_hint_plan_create(allocation_probe_allocator(&memory),&rule,groups,vstr_from_cstr("C:/x"),&plan),CLEARTTY_OK);
        hint_port_probe probe={.status=CLEARTTY_TIMEOUT};cleartty_hint_port port=hint_probe_as_cleartty_hint_port(&probe);
        check_equal(cleartty_hint_plan_execute(&plan,port),CLEARTTY_TIMEOUT);check_equal(probe.commands,1u);
        check_true(probe.plan==&plan);check_equal(probe.copies,0u);check_equal(probe.opens,0u);
        cleartty_hint_port absent={0};check_equal(cleartty_hint_plan_execute(&plan,absent),CLEARTTY_INVALID_ARGUMENT);check_equal(probe.commands,1u);
    }
    const char *alphabets[]={"ab","asdf","abcdefghijklmnopqrstuvwxyz"};
    for(size_t alphabet=0u;alphabet<3u;++alphabet) {
    it("assigns prefix-free reversible labels for every capacity in alphabet%zu",alphabet) {
        for(size_t count=1u;count<=CLEARTTY_REGEX_MAX_MATCHES;++count) {
            size_t width=0u;
            for(size_t index=0u;index<count;++index) {
                char label[CLEARTTY_HINT_MAX_LABEL+1];cleartty_hint_label_state state;
                check_equal(cleartty_hint_label(vstr_from_cstr(alphabets[alphabet]),count,index,label),CLEARTTY_OK);
                if(index==0u) width=strlen(label);check_equal(strlen(label),width);
                check_equal(cleartty_hint_label_resolve(vstr_from_cstr(alphabets[alphabet]),count,vstr_from_cstr(label),&state),CLEARTTY_OK);
                check_true(state.possible);check_true(state.complete);check_equal(state.index,index);
                if(width>1u) {
                    check_equal(cleartty_hint_label_resolve(vstr_from_cstr(alphabets[alphabet]),count,vstr_from_buf(label,width-1u),&state),CLEARTTY_OK);
                    check_true(state.possible);check_false(state.complete);
                }
            }
        }
    }
    }
    it("distinguishes a valid unassigned prefix from malformed input and preserves failed outputs") {
        cleartty_hint_label_state state={true,true,23u};
        check_equal(cleartty_hint_label_resolve(vstr_from_cstr("ab"),3u,vstr_from_cstr("bb"),&state),CLEARTTY_OK);check_false(state.possible);check_false(state.complete);
        state.index=23u;
        check_equal(cleartty_hint_label_resolve(vstr_from_cstr("ab"),3u,vstr_from_cstr("x"),&state),CLEARTTY_INVALID_DATA);check_equal(state.index,(size_t)23u);
        check_equal(cleartty_hint_label_resolve(vstr_from_cstr("aa"),3u,empty,&state),CLEARTTY_INVALID_DATA);
    }
}
