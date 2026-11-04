#include <hb.h>
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>
#include <string.h>

static void *hb_probe_allocate(void *context,size_t bytes) {
    stl_allocator allocator=allocation_probe_allocator(context);void *storage=NULL;
    return allocator.allocate(allocator.context,bytes,&storage)==STL_OK?storage:NULL;
}
static hb_buffer_allocator_t hb_probe_allocator(allocation_probe *probe) {
    return (hb_buffer_allocator_t){probe,hb_probe_allocate,allocation_probe_deallocate};
}
typedef struct hb_nested_probe { allocation_probe *outer,*inner; bool entered,success; } hb_nested_probe;
static void *hb_nested_allocate(void *context,size_t bytes) {
    hb_nested_probe *probe=context;
    if (!probe->entered && probe->outer->calls!=0u) {
        probe->entered=true;hb_buffer_allocator_t allocator=hb_probe_allocator(probe->inner);
        hb_buffer_t *inner=hb_buffer_create_with_allocator(&allocator);
        probe->success=inner!=NULL && hb_buffer_pre_allocate(inner,256u);
        hb_buffer_destroy(inner);
    }
    return hb_probe_allocate(probe->outer,bytes);
}
static void hb_nested_deallocate(void *context,void *storage,size_t bytes) {
    hb_nested_probe *probe=context;allocation_probe_deallocate(probe->outer,storage,bytes);
}
typedef struct hb_thread_probe { allocation_probe memory;cmeta_thread_t thread;bool success; } hb_thread_probe;
static void hb_thread_run(void *context) {
    hb_thread_probe *probe=context;probe->success=true;
    for(unsigned i=0u;i<32u && probe->success;++i) {
        hb_buffer_allocator_t allocator=hb_probe_allocator(&probe->memory);
        hb_buffer_t *buffer=hb_buffer_create_with_allocator(&allocator);
        probe->success=buffer!=NULL && hb_buffer_pre_allocate(buffer,512u);
        if (probe->success) {
            hb_buffer_add(buffer,0x4e2du,0u);unsigned length;
            const hb_glyph_info_t *info=hb_buffer_get_glyph_infos(buffer,&length);
            probe->success=length==1u && info[0].codepoint==0x4e2du;
        }
        hb_buffer_destroy(buffer);
    }
}

suite("HarfBuzz explicit buffer storage ownership") {
    static allocation_probe memory,other;
    static hb_buffer_t *buffer,*copy;
    static hb_thread_probe workers[4];
    const uint32_t text[]={'A',0x4e2du,0x1f600u,'z'};
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};other=memory;
    }
    after_each() {
        for(size_t i=0u;i<4u;++i) if(workers[i].thread!=NULL) {
            check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);
        }
        hb_buffer_destroy(copy);copy=NULL;hb_buffer_destroy(buffer);buffer=NULL;
        check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        check_equal(other.used,(size_t)0u);check_equal(other.live,(size_t)0u);
    }
    it("requires a complete descriptor before allocating any object") {
        hb_buffer_allocator_t allocator=hb_probe_allocator(&memory);
        check_null(hb_buffer_create_with_allocator(NULL));
        allocator.allocate=NULL;check_null(hb_buffer_create_with_allocator(&allocator));
        allocator=hb_probe_allocator(&memory);allocator.deallocate=NULL;
        check_null(hb_buffer_create_with_allocator(&allocator));check_equal(memory.calls,(size_t)0u);
    }
    it("copies callbacks and retains object storage through the last reference") {
        hb_buffer_allocator_t allocator=hb_probe_allocator(&memory);
        buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);memset(&allocator,0,sizeof(allocator));
        check_equal(memory.calls,(size_t)2u);copy=hb_buffer_reference(buffer);size_t bytes=memory.used;
        hb_buffer_destroy(buffer);buffer=NULL;check_equal(memory.used,bytes);
        check_true(hb_buffer_pre_allocate(copy,128u));check_equal(memory.calls,(size_t)4u);
    }
    it("preserves Unicode info and clusters through growth and exact release") {
        hb_buffer_allocator_t allocator=hb_probe_allocator(&memory);
        buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        hb_buffer_add_utf32(buffer,text,4,0u,4);check_true(hb_buffer_allocation_successful(buffer));
        check_true(hb_buffer_pre_allocate(buffer,4096u));unsigned length;
        const hb_glyph_info_t *info=hb_buffer_get_glyph_infos(buffer,&length);check_equal(length,4u);
        for(unsigned i=0u;i<4u;++i) {check_equal(info[i].codepoint,text[i]);check_equal(info[i].cluster,i);}
        hb_buffer_clear_contents(buffer);check_true(hb_buffer_allocation_successful(buffer));
        check_equal(hb_buffer_get_length(buffer),0u);check_equal(memory.calls,(size_t)6u);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=6u;++point) {
    it("stops on the first actual object, Unicode carrier or two-array growth refusal capacity=%u point=%zu",capacity,point) {
        memory.fail_at=point;memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;hb_buffer_allocator_t allocator=hb_probe_allocator(&memory);
        buffer=hb_buffer_create_with_allocator(&allocator);
        if(point<=2u)check_null(buffer);
        else {
            check_not_null(buffer);hb_unicode_funcs_t *unicode=hb_buffer_get_unicode_funcs(buffer);hb_buffer_add_utf32(buffer,text,4,0u,4);
            if(point>=5u)check_true(hb_buffer_allocation_successful(buffer));
            check_false(hb_buffer_pre_allocate(buffer,4096u));
            check_false(hb_buffer_allocation_successful(buffer));
            hb_buffer_clear_contents(buffer);check_false(hb_buffer_allocation_successful(buffer));
            hb_buffer_reset(buffer);check_false(hb_buffer_allocation_successful(buffer));
            check_true(hb_buffer_get_unicode_funcs(buffer)==unicode);check_equal(hb_unicode_script(unicode,0x4e2du),HB_SCRIPT_HAN);
            check_false(hb_buffer_pre_allocate(buffer,8192u));
        }
        check_equal(memory.calls,point);
    }}
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits the actual object and overlapping growth peak short=%u",short_limit) {
        hb_buffer_allocator_t allocator=hb_probe_allocator(&memory);
        buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        hb_buffer_add_utf32(buffer,text,4,0u,4);check_true(hb_buffer_pre_allocate(buffer,4096u));
        size_t peak=memory.peak;hb_buffer_destroy(buffer);buffer=NULL;memory.limit=peak-short_limit;
        buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        hb_buffer_add_utf32(buffer,text,4,0u,4);
        check_equal(hb_buffer_pre_allocate(buffer,4096u)!=0,short_limit==0u);
    }
    }
    for(unsigned refusal=0u;refusal<3u;++refusal) {
    it("inherits selected storage for similar buffers and propagates refusal=%u",refusal) {
        hb_buffer_allocator_t allocator=hb_probe_allocator(&memory);
        buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        hb_buffer_set_flags(buffer,HB_BUFFER_FLAG_BOT);size_t before=memory.calls;memory.fail_at=refusal!=0u?before+refusal:0u;
        copy=hb_buffer_create_similar(buffer);
        if(refusal!=0u)check_null(copy);
        else {check_not_null(copy);check_equal(hb_buffer_get_flags(copy),HB_BUFFER_FLAG_BOT);}
        check_true(hb_buffer_allocation_successful(buffer));check_equal(memory.calls,before+(refusal!=0u?refusal:2u));
    }
    }
    for(unsigned refusal=0u;refusal<5u;++refusal) {
    it("isolates nested allocation callbacks across independent owners refusal=%u",refusal) {
        static hb_nested_probe nested;nested=(hb_nested_probe){.outer=&memory,.inner=&other};
        other.fail_at=refusal;
        const hb_buffer_allocator_t allocator={&nested,hb_nested_allocate,hb_nested_deallocate};
        buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        check_true(hb_buffer_pre_allocate(buffer,512u));check_true(nested.entered);
        check_equal(nested.success,refusal==0u);check_equal(other.used,(size_t)0u);
    }
    }
    it("keeps the standard vendor constructor behavior") {
        buffer=hb_buffer_create();check_not_null(buffer);check_true(hb_buffer_pre_allocate(buffer,128u));
        check_equal(memory.calls,(size_t)0u);
    }
    it("supports independent concurrent buffer owners") {
        for(size_t i=0u;i<4u;++i) {
            workers[i]=(hb_thread_probe){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};
            check_equal(cmeta_thread_create(&workers[i].thread,hb_thread_run,&workers[i]),SALTS_OK);
        }
        for(size_t i=0u;i<4u;++i) {
            check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);
            check_true(workers[i].success);check_equal(workers[i].memory.calls,(size_t)128u);
            check_equal(workers[i].memory.used,(size_t)0u);check_equal(workers[i].memory.live,(size_t)0u);
        }
    }
}
