#include "allocation_fixture.h"
#include "set_font_fixture.h"
#include <hb.h>
#include <salts/thread.h>
#include <tinytest.h>

static void *so_allocate(void *context,size_t bytes) {stl_allocator allocator=allocation_probe_allocator(context);void *storage=NULL;
    return allocator.allocate(allocator.context,bytes,&storage)==STL_OK?storage:NULL;}
static hb_set_allocator_t so_allocator(allocation_probe *memory) {return (hb_set_allocator_t){memory,so_allocate,allocation_probe_deallocate};}
static const hb_codepoint_t so_extra[]={0x10000u,0x20000u,0x100001u,0x10fffeu,0x10ffffu,0xfffffffeu};
static bool so_left(hb_codepoint_t value) {return value<8192u?(value%13u==0u || (value>=100u && value<1400u)):
    value==0x10000u || value==0x100001u || value==0x10ffffu || value==0xfffffffeu;}
static bool so_right(hb_codepoint_t value) {return value<8192u?(value%17u==0u || (value>=1000u && value<2200u)):
    value==0x10000u || value==0x20000u || value==0x10fffeu || value==0xfffffffeu;}
enum {SO_ADD,SO_RANGE,SO_DELETE_RANGE,SO_UNION,SO_INTERSECT,SO_SUBTRACT,SO_XOR,SO_ASSIGN,SO_INVERT,SO_SORTED,SO_OPERATIONS};
static unsigned so_values(bool right,hb_codepoint_t *out) {unsigned count=0u;
    for(hb_codepoint_t value=0u;value<8192u;++value)if(right?so_right(value):so_left(value))out[count++]=value;
    for(unsigned i=0u;i<sizeof(so_extra)/sizeof(so_extra[0]);++i)if(right?so_right(so_extra[i]):so_left(so_extra[i]))out[count++]=so_extra[i];return count;}
static bool so_fill(hb_set_t *set,bool right) {hb_codepoint_t values[9000];unsigned count=so_values(right,values);
    hb_set_add_sorted_array(set,values,count);return hb_set_allocation_successful(set)!=0;}
static bool so_expected(unsigned operation,hb_codepoint_t value) {bool a=so_left(value),b=so_right(value);
    switch(operation){case SO_RANGE:return a || (value>=5000u && value<=7000u);case SO_DELETE_RANGE:return a && !(value>=128u && value<=0x10010u);
    case SO_UNION:return a||b;case SO_INTERSECT:return a&&b;case SO_SUBTRACT:return a&&!b;case SO_XOR:return a!=b;
    case SO_ASSIGN:return b;case SO_INVERT:return value!=HB_SET_VALUE_INVALID && !a;default:return a;}}
static bool so_valid(hb_set_t *set,unsigned operation) {
    if(!hb_set_allocation_successful(set))return false;unsigned count=0u;hb_codepoint_t iterator=HB_SET_VALUE_INVALID,minimum=HB_SET_VALUE_INVALID,maximum=0u;
    for(hb_codepoint_t value=0u;value<8192u;++value){bool wanted=so_expected(operation,value);
        if((hb_set_has(set,value)!=0)!=wanted)return false;
        if(wanted && operation!=SO_INVERT){if(!hb_set_next(set,&iterator) || iterator!=value)return false;if(minimum==HB_SET_VALUE_INVALID)minimum=value;maximum=value;++count;}}
    for(unsigned i=0u;i<sizeof(so_extra)/sizeof(so_extra[0]);++i){hb_codepoint_t value=so_extra[i];bool wanted=so_expected(operation,value);
        if((hb_set_has(set,value)!=0)!=wanted)return false;
        if(wanted && operation!=SO_INVERT){if(!hb_set_next(set,&iterator) || iterator!=value)return false;if(minimum==HB_SET_VALUE_INVALID)minimum=value;maximum=value;++count;}}
    if(operation==SO_INVERT){hb_codepoint_t values[9000];unsigned excluded=so_values(false,values);
        if(hb_set_get_population(set)!=HB_SET_VALUE_INVALID-excluded)return false;
        minimum=0u;while(!so_expected(operation,minimum))++minimum;maximum=HB_SET_VALUE_INVALID-1u;while(!so_expected(operation,maximum))--maximum;
    } else if(hb_set_next(set,&iterator) || iterator!=HB_SET_VALUE_INVALID || hb_set_get_population(set)!=count)return false;
    return hb_set_get_min(set)==minimum && hb_set_get_max(set)==maximum;
}
static void so_apply(hb_set_t *set,hb_set_t *right,unsigned operation) {hb_codepoint_t values[9000];
    switch(operation){case SO_ADD:{unsigned count=so_values(false,values);for(unsigned i=0u;i<count && hb_set_allocation_successful(set);++i)hb_set_add(set,values[i]);break;}
    case SO_RANGE:hb_set_add_range(set,5000u,7000u);break;case SO_DELETE_RANGE:hb_set_del_range(set,128u,0x10010u);break;
    case SO_UNION:hb_set_union(set,right);break;case SO_INTERSECT:hb_set_intersect(set,right);break;case SO_SUBTRACT:hb_set_subtract(set,right);break;
    case SO_XOR:hb_set_symmetric_difference(set,right);break;case SO_ASSIGN:hb_set_set(set,right);break;case SO_INVERT:hb_set_invert(set);break;
    default:{unsigned count=so_values(false,values);(void)hb_set_add_sorted_array(set,values,count);break;}}
}
static bool so_prepare(hb_set_t **set,hb_set_t **right,allocation_probe *memory,allocation_probe *other,unsigned operation) {
    hb_set_allocator_t allocator=so_allocator(memory);*set=hb_set_create_with_allocator(&allocator);if(*set==NULL)return false;
    allocator=so_allocator(other);*right=hb_set_create_with_allocator(&allocator);if(*right==NULL || !so_fill(*right,true))return false;
    return operation==SO_ADD || operation==SO_SORTED || so_fill(*set,false);
}
static void so_drop(hb_set_t **set,hb_set_t **right) {hb_set_destroy(*right);*right=NULL;hb_set_destroy(*set);*set=NULL;}
typedef struct so_worker {allocation_probe memory;hb_set_t *retained;cmeta_thread_t thread;bool success;} so_worker;
static void so_run(void *context) {so_worker *worker=context;worker->success=true;hb_set_allocator_t allocator=so_allocator(&worker->memory);
    for(unsigned i=0u;i<16u;++i){hb_set_t *set=hb_set_create_with_allocator(&allocator);
        if(set==NULL || !so_fill(set,false) || !so_valid(set,SO_ADD))worker->success=false;hb_set_destroy(set);}}
static void so_release(void *context) {so_worker *worker=context;worker->success=so_valid(worker->retained,SO_ADD);hb_set_destroy(worker->retained);worker->retained=NULL;}
typedef struct so_nested {allocation_probe *outer,*inner;bool entered,success;} so_nested;
static void *so_nested_allocate(void *context,size_t bytes) {so_nested *nested=context;
    if(!nested->entered && nested->outer->calls!=0u){nested->entered=true;hb_set_allocator_t allocator=so_allocator(nested->inner);hb_set_t *set=hb_set_create_with_allocator(&allocator);
        nested->success=set!=NULL && so_fill(set,false) && so_valid(set,SO_ADD);hb_set_destroy(set);}return so_allocate(nested->outer,bytes);}
static void so_nested_deallocate(void *context,void *storage,size_t bytes) {so_nested *nested=context;allocation_probe_deallocate(nested->outer,storage,bytes);}

suite("selected HB set storage") {
    static allocation_probe memory,other;static hb_set_t *set,*right,*copy;static so_worker workers[4];
    before_each(){memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};other=memory;}
    after_each(){for(unsigned i=0u;i<4u;++i){if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
            hb_set_destroy(workers[i].retained);workers[i].retained=NULL;}
        hb_set_destroy(copy);copy=NULL;so_drop(&set,&right);check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);check_equal(other.used,(size_t)0u);check_equal(other.live,(size_t)0u);}
    for(unsigned invalid=0u;invalid<3u;++invalid){
    it("rejects an incomplete descriptor without requesting storage invalid=%u",invalid){hb_set_allocator_t allocator=so_allocator(&memory);
        if(invalid==1u)allocator.allocate=NULL;if(invalid==2u)allocator.deallocate=NULL;set=hb_set_create_with_allocator(invalid==0u?NULL:&allocator);
        check_null(set);check_equal(memory.calls,(size_t)0u);}
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=2u;++point){
    it("unwinds object and stable descriptor refusal capacity=%u point=%zu",capacity,point){memory.fail_at=point;memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        hb_set_allocator_t allocator=so_allocator(&memory);set=hb_set_create_with_allocator(&allocator);check_null(set);check_equal(memory.calls,point);check_equal(memory.used,(size_t)0u);}
    }}
    for(unsigned operation=0u;operation<SO_OPERATIONS;++operation){
    it("preserves independent membership population and iteration through selected algebra operation=%u",operation){
        check_true(so_prepare(&set,&right,&memory,&other,operation));so_apply(set,right,operation);check_true(so_valid(set,operation));check_true(so_valid(right,SO_ASSIGN));}
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops every observed page map growth or compaction request capacity=%u operation=%u",capacity,operation){
        check_true(so_prepare(&set,&right,&memory,&other,operation));size_t before=memory.calls;so_apply(set,right,operation);check_true(so_valid(set,operation));
        size_t requests=memory.calls-before;so_drop(&set,&right);
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};other=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(so_prepare(&set,&right,&memory,&other,operation));memory.fail_at=memory.calls+point;so_apply(set,right,operation);check_false(hb_set_allocation_successful(set));
            check_equal(memory.calls,memory.fail_at);size_t calls=memory.calls,other_calls=other.calls;hb_set_clear(set);hb_set_add(set,99u);so_apply(set,right,operation);
            check_false(hb_set_allocation_successful(set));check_equal(memory.calls,calls);check_equal(other.calls,other_calls);check_true(so_valid(right,SO_ASSIGN));
            copy=hb_set_copy(set);check_null(copy);check_equal(memory.calls,calls);so_drop(&set,&right);check_equal(memory.used,(size_t)0u);}
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges exact old plus candidate and workspace peak operation=%u short=%u",operation,short_limit){
        check_true(so_prepare(&set,&right,&memory,&other,operation));memory.peak=memory.used;so_apply(set,right,operation);check_true(so_valid(set,operation));size_t peak=memory.peak;
        so_drop(&set,&right);memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};other=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_true(so_prepare(&set,&right,&memory,&other,operation));size_t retained=memory.used;memory.peak=retained;
        if(peak>retained){memory.limit=peak-short_limit;so_apply(set,right,operation);check_equal(hb_set_allocation_successful(set)!=0,short_limit==0u);
            if(short_limit==0u)check_true(so_valid(set,operation));check_less_equal(memory.peak,memory.limit);}
        else {size_t calls=memory.calls;so_apply(set,right,operation);check_true(so_valid(set,operation));check_equal(memory.calls,calls);}
    }
    }
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("copies selected storage independently and unwinds each copy refusal capacity=%u",capacity){hb_set_allocator_t allocator=so_allocator(&memory);set=hb_set_create_with_allocator(&allocator);check_not_null(set);check_true(so_fill(set,false));
        size_t before=memory.calls;copy=hb_set_copy(set);check_not_null(copy);check_true(so_valid(copy,SO_ADD));size_t requests=memory.calls-before;check_greater(requests,(size_t)2u);
        hb_set_destroy(copy);copy=NULL;
        for(size_t point=1u;point<=requests;++point){memory.fail_at=memory.calls+point;memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;size_t retained=memory.used;
            copy=hb_set_copy(set);check_null(copy);check_equal(memory.calls,memory.fail_at);check_equal(memory.used,retained);check_true(so_valid(set,SO_ADD));}
    }
    }
    it("keeps destination ownership while assigning a different allocator's values"){
        hb_set_allocator_t allocator=so_allocator(&memory);set=hb_set_create_with_allocator(&allocator);check_not_null(set);allocator=so_allocator(&other);
        right=hb_set_create_with_allocator(&allocator);check_not_null(right);check_true(so_fill(right,true));size_t calls=other.calls,before=memory.calls;
        hb_set_set(set,right);check_true(so_valid(set,SO_ASSIGN));check_equal(other.calls,calls);check_greater(memory.calls,before);
    }
    it("retains copied descriptors and independent copy storage after the original set retires"){
        hb_set_allocator_t allocator=so_allocator(&memory);set=hb_set_create_with_allocator(&allocator);check_not_null(set);check_true(so_fill(set,false));
        copy=hb_set_copy(set);check_not_null(copy);memset(&allocator,0,sizeof(allocator));hb_set_destroy(set);set=NULL;check_true(so_valid(copy,SO_ADD));
        set=hb_set_reference(copy);hb_set_destroy(copy);copy=NULL;check_true(so_valid(set,SO_ADD));
    }
    it("propagates a selected source error without admitting destination storage"){
        hb_set_allocator_t allocator=so_allocator(&memory);set=hb_set_create_with_allocator(&allocator);check_not_null(set);memory.fail_at=memory.calls+1u;hb_set_add(set,7u);check_false(hb_set_allocation_successful(set));
        allocator=so_allocator(&other);right=hb_set_create_with_allocator(&allocator);check_not_null(right);size_t calls=other.calls;hb_set_union(right,set);
        check_false(hb_set_allocation_successful(right));check_equal(other.calls,calls);
    }
    it("supports independent concurrent mutation owners"){
        for(unsigned i=0u;i<4u;++i){workers[i]=(so_worker){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};check_equal(cmeta_thread_create(&workers[i].thread,so_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);check_true(workers[i].success);check_equal(workers[i].memory.used,(size_t)0u);}
    }
    it("releases a retained set on a different thread through the original descriptor"){
        hb_set_allocator_t allocator=so_allocator(&memory);set=hb_set_create_with_allocator(&allocator);check_not_null(set);check_true(so_fill(set,false));
        workers[0]=(so_worker){.retained=hb_set_reference(set)};hb_set_destroy(set);set=NULL;check_equal(cmeta_thread_create(&workers[0].thread,so_release,&workers[0]),SALTS_OK);
        check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);check_equal(memory.used,(size_t)0u);
    }
    for(unsigned refusal=0u;refusal<5u;++refusal){
    it("isolates a nested selected owner and its admission refusal=%u",refusal){static so_nested nested;nested=(so_nested){.outer=&memory,.inner=&other};other.fail_at=refusal;
        const hb_set_allocator_t allocator={&nested,so_nested_allocate,so_nested_deallocate};set=hb_set_create_with_allocator(&allocator);check_not_null(set);
        check_true(so_fill(set,false));check_true(so_valid(set,SO_ADD));check_true(nested.entered);check_equal(nested.success,refusal==0u);check_equal(other.used,(size_t)0u);}
    }
    it("receives actual GSUB lookup output through the selected destination"){
        hb_blob_t *blob=test_set_font();check_not_null(blob);hb_face_t *face=hb_face_create(blob,0u);hb_set_allocator_t allocator=so_allocator(&memory);
        set=hb_set_create_with_allocator(&allocator);check_not_null(set);hb_ot_layout_lookup_collect_glyphs(face,HB_OT_TAG_GSUB,0u,NULL,NULL,NULL,set);
        check_true(hb_set_allocation_successful(set));check_equal(hb_set_get_population(set),1u);check_true(hb_set_has(set,4u));check_greater(memory.calls,(size_t)2u);
        hb_face_destroy(face);hb_blob_destroy(blob);
    }
    it("keeps the independent standard constructor copy and inert empty behavior"){
        set=hb_set_create();check_true(set!=hb_set_get_empty());check_true(so_fill(set,false));copy=hb_set_copy(set);check_true(copy!=hb_set_get_empty());
        check_true(so_valid(copy,SO_ADD));right=hb_set_get_empty();check_true(hb_set_is_empty(right));check_equal(memory.calls,(size_t)0u);}
}
