#include "../src/font/hb_shared_memory.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>
#include <string.h>

static void *blob_probe_allocate(void *context,size_t bytes) {
    stl_allocator allocator=allocation_probe_allocator(context);void *storage=NULL;
    return allocator.allocate(allocator.context,bytes,&storage)==STL_OK?storage:NULL;
}
static hb_blob_allocator_t blob_probe_allocator(allocation_probe *probe) {
    return (hb_blob_allocator_t){probe,blob_probe_allocate,allocation_probe_deallocate};
}
static void blob_destroy_count(void *context) {++*(unsigned *)context;}
typedef struct blob_nested_probe {allocation_probe *outer,*inner;bool entered,success;} blob_nested_probe;
static void *blob_nested_allocate(void *context,size_t bytes) {
    blob_nested_probe *probe=context;
    if(!probe->entered && probe->outer->calls!=0u) {
        probe->entered=true;hb_blob_allocator_t allocator=blob_probe_allocator(probe->inner);
        hb_blob_t *inner=hb_blob_create_with_allocator("inner",5u,HB_MEMORY_MODE_DUPLICATE,NULL,NULL,&allocator);
        probe->success=inner!=NULL;hb_blob_destroy(inner);
    }
    return blob_probe_allocate(probe->outer,bytes);
}
static void blob_nested_deallocate(void *context,void *storage,size_t bytes) {
    blob_nested_probe *probe=context;allocation_probe_deallocate(probe->outer,storage,bytes);
}
typedef struct blob_locked_probe {allocation_probe memory;cmeta_mutex_t mutex;} blob_locked_probe;
static stl_status blob_locked_allocate(void *context,size_t bytes,void **out) {
    blob_locked_probe *probe=context;cmeta_mutex_lock(&probe->mutex);
    stl_status status=allocation_probe_allocate(&probe->memory,bytes,out);
    cmeta_mutex_unlock(&probe->mutex);return status;
}
static void blob_locked_deallocate(void *context,void *storage,size_t bytes) {
    blob_locked_probe *probe=context;cmeta_mutex_lock(&probe->mutex);
    allocation_probe_deallocate(&probe->memory,storage,bytes);cmeta_mutex_unlock(&probe->mutex);
}
typedef struct blob_thread_probe {
    hb_blob_t *root;gty_hb_shared_memory *memory;cmeta_thread_t thread;bool success;
} blob_thread_probe;
static void blob_thread_run(void *context) {
    blob_thread_probe *probe=context;probe->success=true;
    for(unsigned i=0u;i<32u;++i) {
        hb_blob_t *child=hb_blob_create_sub_blob(probe->root,1u,3u);
        if(hb_blob_get_length(child)!=3u) {
            probe->success=gty_hb_shared_status(probe->memory)==GTY_CAPACITY_EXCEEDED;
            hb_blob_destroy(child);return;
        }
        hb_blob_t *copy=hb_blob_copy_writable_or_fail(child);
        if(copy==NULL) {
            probe->success=gty_hb_shared_status(probe->memory)==GTY_CAPACITY_EXCEEDED;
            hb_blob_destroy(child);return;
        }
        unsigned length;char *data=hb_blob_get_data_writable(copy,&length);
        probe->success=data!=NULL && length==3u && memcmp(data,"bcd",3u)==0;
        if(probe->success)data[0]='X';
        hb_blob_destroy(copy);hb_blob_destroy(child);
        if(!probe->success)return;
    }
}

suite("HarfBuzz retained blob allocation ownership") {
    static allocation_probe memory,other;
    static hb_blob_t *blob,*child,*copy;
    static unsigned destroyed;
    static char input[5];
    static blob_locked_probe locked;
    static gty_hb_shared_memory shared;
    static bool shared_ready;
    static blob_thread_probe workers[4];
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};other=memory;
        destroyed=0u;memcpy(input,"abcd",5u);
    }
    after_each() {
        for(size_t i=0u;i<4u;++i)if(workers[i].thread!=NULL) {
            check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);
        }
        hb_blob_destroy(copy);copy=NULL;hb_blob_destroy(child);child=NULL;hb_blob_destroy(blob);blob=NULL;
        if(shared_ready){check_equal(gty_hb_shared_used(&shared),UINT64_C(0));shared_ready=false;}
        cmeta_mutex_destroy(&locked.mutex);
        check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        check_equal(other.used,(size_t)0u);check_equal(other.live,(size_t)0u);
        check_equal(locked.memory.used,(size_t)0u);check_equal(locked.memory.live,(size_t)0u);
    }
    for(unsigned invalid=0u;invalid<6u;++invalid) {
    it("rejects invalid descriptors spans and modes before allocation kind=%u",invalid) {
        hb_blob_allocator_t allocator=blob_probe_allocator(&memory);
        if(invalid==0u)allocator.allocate=NULL;
        if(invalid==1u)allocator.deallocate=NULL;
        blob=hb_blob_create_with_allocator(invalid==2u?NULL:input,invalid==3u?(1u<<31):4u,
            invalid==4u?HB_MEMORY_MODE_READONLY_MAY_MAKE_WRITABLE:HB_MEMORY_MODE_READONLY,
            &destroyed,blob_destroy_count,invalid==5u?NULL:&allocator);
        check_null(blob);check_equal(destroyed,1u);check_equal(memory.calls,(size_t)0u);
    }
    }
    const hb_memory_mode_t modes[]={HB_MEMORY_MODE_READONLY,HB_MEMORY_MODE_WRITABLE,HB_MEMORY_MODE_DUPLICATE};
    for(size_t mode=0u;mode<3u;++mode) {
    it("copies descriptor and consumes the original data obligation once mode=%zu",mode) {
        hb_blob_allocator_t allocator=blob_probe_allocator(&memory);
        blob=hb_blob_create_with_allocator(input,4u,modes[mode],&destroyed,blob_destroy_count,&allocator);
        check_not_null(blob);memset(&allocator,0,sizeof(allocator));unsigned length;
        const char *bytes=hb_blob_get_data(blob,&length);check_equal(length,4u);check_equal(bytes,input,4u);
        check_equal(destroyed,mode==2u?1u:0u);
        char *writable=hb_blob_get_data_writable(blob,&length);check_not_null(writable);check_equal(length,4u);
        writable[0]='X';check_equal(input[0],mode==1u?'X':'a');
        hb_blob_destroy(blob);blob=NULL;check_equal(destroyed,1u);check_equal(memory.used,(size_t)0u);
    }
    }
    it("retains explicit empty storage and its cleanup obligation") {
        hb_blob_allocator_t allocator=blob_probe_allocator(&memory);
        blob=hb_blob_create_with_allocator(NULL,0u,HB_MEMORY_MODE_DUPLICATE,&destroyed,blob_destroy_count,&allocator);
        check_not_null(blob);check_true(blob!=hb_blob_get_empty());check_equal(memory.calls,(size_t)1u);
        check_equal(hb_blob_get_length(blob),0u);check_equal(destroyed,0u);
        hb_blob_destroy(blob);blob=NULL;check_equal(destroyed,1u);
    }
    it("keeps storage until the final reference is released") {
        hb_blob_allocator_t allocator=blob_probe_allocator(&memory);
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_READONLY,&destroyed,blob_destroy_count,&allocator);
        check_not_null(blob);copy=hb_blob_reference(blob);size_t bytes=memory.used;
        hb_blob_destroy(blob);blob=NULL;check_equal(memory.used,bytes);check_equal(destroyed,0u);
        hb_blob_destroy(copy);copy=NULL;check_equal(destroyed,1u);check_equal(memory.used,(size_t)0u);
    }
    it("bounds subranges and retains parent storage after source reference release") {
        hb_blob_allocator_t allocator=blob_probe_allocator(&memory);
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_READONLY,&destroyed,blob_destroy_count,&allocator);
        check_not_null(blob);child=hb_blob_create_sub_blob(blob,1u,99u);
        check_equal(hb_blob_get_length(child),3u);check_equal(memory.live,(size_t)2u);
        check_true(hb_blob_create_sub_blob(blob,4u,1u)==hb_blob_get_empty());
        check_true(hb_blob_create_sub_blob(blob,0u,0u)==hb_blob_get_empty());
        unsigned length;check_null(hb_blob_get_data_writable(blob,&length));check_equal(length,0u);
        hb_blob_destroy(blob);blob=NULL;check_equal(destroyed,0u);
        check_equal(hb_blob_get_data(child,&length),"bcd",3u);check_equal(length,3u);
        hb_blob_destroy(child);child=NULL;check_equal(destroyed,1u);
    }
    it("owns writable copies independently after parent and subrange release") {
        hb_blob_allocator_t allocator=blob_probe_allocator(&memory);
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_READONLY,&destroyed,blob_destroy_count,&allocator);
        check_not_null(blob);child=hb_blob_create_sub_blob(blob,1u,2u);copy=hb_blob_copy_writable_or_fail(child);
        check_not_null(copy);unsigned length;char *bytes=hb_blob_get_data_writable(copy,&length);
        check_not_null(bytes);check_equal(length,2u);bytes[0]='X';check_equal(input,"abcd");
        hb_blob_destroy(child);child=NULL;hb_blob_destroy(blob);blob=NULL;
        check_equal(destroyed,1u);check_equal(memory.live,(size_t)2u);check_equal(bytes,"Xc",2u);
    }
    for(size_t point=1u;point<=2u;++point) {
    it("rolls back each duplicate constructor allocation without retry point=%zu",point) {
        memory.fail_at=point;hb_blob_allocator_t allocator=blob_probe_allocator(&memory);
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_DUPLICATE,&destroyed,blob_destroy_count,&allocator);
        check_null(blob);check_equal(memory.calls,point);check_equal(memory.used,(size_t)0u);check_equal(destroyed,1u);
    }
    }
    for(unsigned operation=0u;operation<4u;++operation) {
    it("retains original bytes and stops repeated derived allocation after refusal operation=%u",operation) {
        hb_blob_allocator_t allocator=blob_probe_allocator(&memory);
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_READONLY,&destroyed,blob_destroy_count,&allocator);
        check_not_null(blob);memory.fail_at=operation==3u?3u:2u;unsigned length;
        if(operation==0u) {
            child=hb_blob_create_sub_blob(blob,1u,2u);check_true(child==hb_blob_get_empty());
            check_true(hb_blob_create_sub_blob(blob,1u,2u)==hb_blob_get_empty());
        } else if(operation==1u) {
            check_null(hb_blob_get_data_writable(blob,&length));check_equal(length,0u);
            check_null(hb_blob_get_data_writable(blob,&length));
        } else {
            copy=hb_blob_copy_writable_or_fail(blob);check_null(copy);check_null(hb_blob_copy_writable_or_fail(blob));
        }
        check_equal(memory.calls,memory.fail_at);check_equal(hb_blob_get_data(blob,&length),input,4u);
        check_equal(length,4u);check_equal(destroyed,0u);
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits the actual duplicate object and data peak short=%u",short_limit) {
        hb_blob_allocator_t allocator=blob_probe_allocator(&memory);
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_DUPLICATE,NULL,NULL,&allocator);
        check_not_null(blob);size_t peak=memory.peak;hb_blob_destroy(blob);blob=NULL;
        memory.limit=peak-short_limit;
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_DUPLICATE,NULL,NULL,&allocator);
        if(short_limit!=0u)check_null(blob);else check_not_null(blob);
    }
    }
    for(unsigned refusal=0u;refusal<2u;++refusal) {
    it("isolates a nested independent constructor inside an allocation callback refusal=%u",refusal) {
        static blob_nested_probe nested;nested=(blob_nested_probe){.outer=&memory,.inner=&other};
        other.fail_at=refusal!=0u?2u:0u;
        const hb_blob_allocator_t allocator={&nested,blob_nested_allocate,blob_nested_deallocate};
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_DUPLICATE,NULL,NULL,&allocator);
        check_not_null(blob);check_true(nested.entered);check_equal(nested.success,refusal==0u);
        check_equal(other.used,(size_t)0u);check_equal(memory.calls,(size_t)2u);
    }
    it("preserves precise selected-domain refusal and rolls back admission refusal=%u",refusal) {
        memory.fail_at=2u;memory.failure=refusal!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        gty_hb_shared_init(&shared,allocation_probe_allocator(&memory),NULL);shared_ready=true;
        const hb_blob_allocator_t allocator={&shared,gty_hb_shared_allocate,gty_hb_shared_deallocate};
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_DUPLICATE,NULL,NULL,&allocator);
        check_null(blob);check_equal(memory.calls,(size_t)2u);
        check_equal(gty_hb_shared_status(&shared),refusal!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_equal(gty_hb_shared_used(&shared),UINT64_C(0));
    }
    }
    it("preserves the standard vendor constructor") {
        blob=hb_blob_create(input,4u,HB_MEMORY_MODE_READONLY,&destroyed,blob_destroy_count);
        check_not_null(blob);copy=hb_blob_copy_writable_or_fail(blob);check_not_null(copy);
        check_equal(memory.calls,(size_t)0u);
    }
    for(unsigned refusal=0u;refusal<2u;++refusal) {
    it("accounts shared subranges and copies concurrently with exact cleanup refusal=%u",refusal) {
        locked.memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};
        cmeta_mutex_init(&locked.mutex);check_not_null(locked.mutex);
        const stl_allocator parent={&locked,blob_locked_allocate,blob_locked_deallocate};
        gty_hb_shared_init(&shared,parent,NULL);shared_ready=true;
        const hb_blob_allocator_t allocator={&shared,gty_hb_shared_allocate,gty_hb_shared_deallocate};
        blob=hb_blob_create_with_allocator(input,4u,HB_MEMORY_MODE_READONLY,NULL,NULL,&allocator);
        check_not_null(blob);hb_blob_make_immutable(blob);locked.memory.fail_at=refusal!=0u?10u:0u;
        for(size_t i=0u;i<4u;++i) {
            workers[i]=(blob_thread_probe){.root=blob,.memory=&shared};
            check_equal(cmeta_thread_create(&workers[i].thread,blob_thread_run,&workers[i]),SALTS_OK);
        }
        for(size_t i=0u;i<4u;++i) {
            check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);
            check_true(workers[i].success);
        }
        check_equal(gty_hb_shared_status(&shared),refusal!=0u?GTY_CAPACITY_EXCEEDED:GTY_OK);
        check_equal(gty_hb_shared_used(&shared),(uint64_t)locked.memory.used);
        if(refusal==0u)check_equal(locked.memory.calls,(size_t)385u);
        else {
            /* The parent may return before its caller publishes the first
             * error; other threads can finish admitted work in that interval.
             * Assert the post-publication fence, not a scheduling-dependent +3. */
            check_greater_equal(locked.memory.calls,(size_t)10u);check_less_equal(locked.memory.calls,(size_t)385u);
            size_t calls=locked.memory.calls;child=hb_blob_create_sub_blob(blob,1u,3u);
            check_true(child==hb_blob_get_empty());check_equal(locked.memory.calls,calls);
        }
        check_equal(hb_blob_get_data(blob,NULL),input,4u);
    }
    }
}
