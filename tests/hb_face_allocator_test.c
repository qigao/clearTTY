#include "colr_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

static void *face_probe_allocate(void *context,size_t bytes) {
    stl_allocator allocator=allocation_probe_allocator(context);void *storage=NULL;
    return allocator.allocate(allocator.context,bytes,&storage)==STL_OK?storage:NULL;
}
static hb_face_allocator_t face_probe_allocator(allocation_probe *probe) {
    return (hb_face_allocator_t){probe,face_probe_allocate,allocation_probe_deallocate};
}
typedef struct face_provider_probe {unsigned calls,destroyed;} face_provider_probe;
static hb_blob_t *face_empty_provider(hb_face_t *face,hb_tag_t tag,void *context) {
    (void)face;(void)tag;face_provider_probe *probe=context;++probe->calls;return hb_blob_get_empty();
}
static void face_provider_destroy(void *context) {++((face_provider_probe *)context)->destroyed;}
static bool face_warm(hb_face_t *face,bool cached) {
    if(!hb_face_allocation_successful(face))return false;
    hb_font_t *font=hb_font_create(face);hb_ot_font_set_funcs(font);hb_codepoint_t glyph=0u;
    bool present=hb_face_allocation_successful(face) && hb_font_get_nominal_glyph(font,'M',&glyph) && glyph!=0u;
    if(present)(void)hb_font_get_glyph_h_advance(font,glyph);
    hb_segment_properties_t properties=HB_SEGMENT_PROPERTIES_DEFAULT;
    properties.direction=HB_DIRECTION_LTR;properties.script=HB_SCRIPT_LATIN;
    const char *shapers[]={"ot",NULL};hb_shape_plan_t *plan=NULL;
    if(present && hb_face_allocation_successful(face))
        plan=cached?hb_shape_plan_create_cached(face,&properties,NULL,0u,shapers):
            hb_shape_plan_create(face,&properties,NULL,0u,shapers);
    bool success=present && plan!=NULL && plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(face);
    hb_shape_plan_destroy(plan);hb_font_destroy(font);return success;
}
static hb_shape_plan_t *face_cached_plan(hb_face_t *face) {
    hb_segment_properties_t properties=HB_SEGMENT_PROPERTIES_DEFAULT;
    properties.direction=HB_DIRECTION_LTR;properties.script=HB_SCRIPT_LATIN;
    const char *shapers[]={"ot",NULL};return hb_shape_plan_create_cached(face,&properties,NULL,0u,shapers);
}
typedef struct face_nested_probe {allocation_probe *outer,*inner;bool entered,success;face_provider_probe provider;} face_nested_probe;
static void *face_nested_allocate(void *context,size_t bytes) {
    face_nested_probe *probe=context;
    if(!probe->entered && probe->outer->calls!=0u) {
        probe->entered=true;hb_face_allocator_t allocator=face_probe_allocator(probe->inner);
        hb_face_t *inner=hb_face_create_for_tables_with_allocator(face_empty_provider,&probe->provider,face_provider_destroy,&allocator);
        probe->success=inner!=NULL;hb_face_destroy(inner);
    }
    return face_probe_allocate(probe->outer,bytes);
}
static void face_nested_deallocate(void *context,void *storage,size_t bytes) {
    face_nested_probe *probe=context;allocation_probe_deallocate(probe->outer,storage,bytes);
}
typedef struct face_race_probe {
    allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;unsigned entered;bool gate;
} face_race_probe;
static void *face_race_allocate(void *context,size_t bytes) {
    face_race_probe *probe=context;cmeta_mutex_lock(&probe->mutex);void *storage=NULL;
    stl_status status=allocation_probe_allocate(&probe->memory,bytes,&storage);
    if(probe->gate) {
        ++probe->entered;
        if(probe->entered==4u){probe->gate=false;cmeta_cond_broadcast(&probe->condition);}
        while(probe->gate)cmeta_cond_wait(&probe->condition,&probe->mutex);
    }
    cmeta_mutex_unlock(&probe->mutex);return status==STL_OK?storage:NULL;
}
static void face_race_deallocate(void *context,void *storage,size_t bytes) {
    face_race_probe *probe=context;cmeta_mutex_lock(&probe->mutex);
    allocation_probe_deallocate(&probe->memory,storage,bytes);cmeta_mutex_unlock(&probe->mutex);
}
typedef struct face_thread_probe {hb_face_t *face;cmeta_thread_t thread;bool success;} face_thread_probe;
static void face_thread_run(void *context) {
    face_thread_probe *probe=context;probe->success=face_warm(probe->face,true);
}

suite("HarfBuzz selected face metadata") {
    static allocation_probe memory,other;
    static hb_blob_t *source;
    static hb_face_t *face,*reference;
    static hb_shape_plan_t *plan,*second;
    static face_provider_probe provider;
    static face_race_probe race;
    static face_thread_probe workers[4];
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};other=memory;
        provider=(face_provider_probe){0};source=test_colr_font(TEST_COLR_SOLID);check_not_null(source);
    }
    after_each() {
        if(race.mutex!=NULL) {
            cmeta_mutex_lock(&race.mutex);race.gate=false;
            if(race.condition!=NULL)cmeta_cond_broadcast(&race.condition);
            cmeta_mutex_unlock(&race.mutex);
        }
        for(size_t i=0u;i<4u;++i)if(workers[i].thread!=NULL) {
            check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);
        }
        hb_shape_plan_destroy(second);second=NULL;hb_shape_plan_destroy(plan);plan=NULL;
        hb_face_destroy(reference);reference=NULL;hb_face_destroy(face);face=NULL;hb_blob_destroy(source);source=NULL;
        cmeta_cond_destroy(&race.condition);cmeta_mutex_destroy(&race.mutex);
        check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        check_equal(other.used,(size_t)0u);check_equal(other.live,(size_t)0u);
        check_equal(race.memory.used,(size_t)0u);check_equal(race.memory.live,(size_t)0u);
    }
    for(unsigned invalid=0u;invalid<4u;++invalid) {
    it("requires a complete allocator and provider before consuming table data kind=%u",invalid) {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);
        if(invalid==0u)allocator.allocate=NULL;if(invalid==1u)allocator.deallocate=NULL;
        face=hb_face_create_for_tables_with_allocator(invalid==2u?NULL:face_empty_provider,&provider,face_provider_destroy,
            invalid==3u?NULL:&allocator);
        check_null(face);check_equal(provider.destroyed,1u);check_equal(memory.calls,(size_t)0u);
    }
    }
    for(unsigned invalid=0u;invalid<5u;++invalid) {
    it("rejects unusable input exact indices and descriptors without metadata allocation kind=%u",invalid) {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);
        if(invalid==4u)allocator.deallocate=NULL;
        face=hb_face_create_with_allocator(invalid==0u?NULL:invalid==1u?hb_blob_get_empty():source,
            invalid==2u?1u:invalid==3u?65536u:0u,&allocator);
        check_null(face);check_equal(memory.calls,(size_t)0u);check_false(hb_face_allocation_successful(face));
    }
    }
    it("copies descriptors for a real empty-table provider and consumes it at final reference release") {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);
        face=hb_face_create_for_tables_with_allocator(face_empty_provider,&provider,face_provider_destroy,&allocator);
        check_not_null(face);memset(&allocator,0,sizeof(allocator));check_equal(memory.calls,(size_t)1u);
        hb_face_set_glyph_count(face,6u);hb_face_set_upem(face,1024u);hb_face_make_immutable(face);
        check_equal(hb_face_get_glyph_count(face),6u);check_equal(hb_face_get_upem(face),1024u);
        hb_blob_t *table=hb_face_reference_table(face,HB_TAG('G','S','U','B'));hb_blob_destroy(table);
        check_equal(provider.calls,1u);check_true(hb_face_allocation_successful(face));
        reference=hb_face_reference(face);hb_face_destroy(face);face=NULL;check_equal(provider.destroyed,0u);
        hb_face_destroy(reference);reference=NULL;check_equal(provider.destroyed,1u);
    }
    it("keeps blob closure metadata and table accelerators until final face reference release") {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);
        face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);memset(&allocator,0,sizeof(allocator));
        check_equal(memory.calls,(size_t)2u);hb_blob_destroy(source);source=NULL;
        check_true(face_warm(face,true));size_t bytes=memory.used;reference=hb_face_reference(face);
        hb_face_destroy(face);face=NULL;check_equal(memory.used,bytes);check_true(face_warm(reference,true));
        hb_face_destroy(reference);reference=NULL;check_equal(memory.used,(size_t)0u);
    }
    for(size_t point=1u;point<=2u;++point) {
    it("rolls back each exact file-closure or face-object refusal point=%zu",point) {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);memory.fail_at=point;
        face=hb_face_create_with_allocator(source,0u,&allocator);check_null(face);check_equal(memory.calls,point);
        check_equal(memory.used,(size_t)0u);check_equal(hb_face_count(source),1u);
    }
    }
    it("consumes provider data when selected object allocation refuses") {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);memory.fail_at=1u;
        face=hb_face_create_for_tables_with_allocator(face_empty_provider,&provider,face_provider_destroy,&allocator);
        check_null(face);check_equal(provider.destroyed,1u);check_equal(memory.calls,(size_t)1u);
    }
    it("stops at every actual lazy accelerator or cache allocation refusal without retry") {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);
        face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);size_t start=memory.calls;
        check_true(face_warm(face,true));size_t count=memory.calls-start;check_greater(count,(size_t)1u);
        hb_face_destroy(face);face=NULL;
        for(size_t point=1u;point<=count;++point) {
            memory.calls=0u;memory.fail_at=0u;face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);
            memory.fail_at=memory.calls+point;check_false(face_warm(face,true));check_false(hb_face_allocation_successful(face));
            check_equal(memory.calls,memory.fail_at);check_false(face_warm(face,true));check_equal(memory.calls,memory.fail_at);
            hb_face_destroy(face);face=NULL;check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    it("rejects cache-node refusal instead of returning successful uncached execution") {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);
        face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);check_true(face_warm(face,false));
        hb_segment_properties_t properties=HB_SEGMENT_PROPERTIES_DEFAULT;properties.direction=HB_DIRECTION_LTR;properties.script=HB_SCRIPT_LATIN;
        const char *shapers[]={"ot",NULL};size_t uncached_start=memory.calls;
        plan=hb_shape_plan_create(face,&properties,NULL,0u,shapers);check_true(plan!=hb_shape_plan_get_empty());
        size_t uncached_requests=memory.calls-uncached_start;hb_shape_plan_destroy(plan);plan=NULL;
        size_t start=memory.calls;plan=face_cached_plan(face);check_true(plan!=hb_shape_plan_get_empty());
        size_t cached_requests=memory.calls-start;check_equal(cached_requests,uncached_requests+1u);
        hb_shape_plan_destroy(plan);plan=NULL;hb_face_destroy(face);face=NULL;
        face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);check_true(face_warm(face,false));
        memory.fail_at=memory.calls+cached_requests;plan=face_cached_plan(face);check_true(plan==hb_shape_plan_get_empty());
        check_false(hb_face_allocation_successful(face));check_equal(memory.calls,memory.fail_at);
        second=face_cached_plan(face);check_true(second==hb_shape_plan_get_empty());check_equal(memory.calls,memory.fail_at);
    }
    it("retains identical cached plans without another metadata allocation") {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);
        face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);check_true(face_warm(face,false));
        plan=face_cached_plan(face);check_true(plan!=hb_shape_plan_get_empty());size_t calls=memory.calls;
        second=face_cached_plan(face);check_true(plan==second);check_equal(memory.calls,calls);
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits the actual retained metadata peak and rejects one byte less short=%u",short_limit) {
        hb_face_allocator_t allocator=face_probe_allocator(&memory);
        face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);check_true(face_warm(face,true));
        size_t peak=memory.peak;hb_face_destroy(face);face=NULL;memory.limit=peak-short_limit;
        face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);
        check_equal(face_warm(face,true),short_limit==0u);
    }
    }
    for(unsigned refusal=0u;refusal<2u;++refusal) {
    it("isolates nested face construction inside an allocation callback refusal=%u",refusal) {
        static face_nested_probe nested;nested=(face_nested_probe){.outer=&memory,.inner=&other};
        other.fail_at=refusal!=0u?1u:0u;
        const hb_face_allocator_t allocator={&nested,face_nested_allocate,face_nested_deallocate};
        face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);check_true(nested.entered);
        check_equal(nested.success,refusal==0u);check_equal(nested.provider.destroyed,1u);check_equal(other.used,(size_t)0u);
    }
    }
    it("keeps standard vendor face construction and shaping semantics") {
        face=hb_face_create(source,0u);check_true(face_warm(face,true));check_equal(memory.calls,(size_t)0u);
    }
    it("frees forced lazy-publication losers and cache contenders in the original concurrent domain") {
        cmeta_mutex_init(&race.mutex);check_not_null(race.mutex);cmeta_cond_init(&race.condition);check_not_null(race.condition);
        race.memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        const hb_face_allocator_t allocator={&race,face_race_allocate,face_race_deallocate};
        face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);check_true(face_warm(face,true));
        size_t retained=race.memory.used,calls=race.memory.calls;hb_face_destroy(face);face=NULL;check_equal(race.memory.used,(size_t)0u);
        race.memory.calls=0u;face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);hb_face_make_immutable(face);
        race.entered=0u;race.gate=true;
        for(size_t i=0u;i<4u;++i) {
            workers[i]=(face_thread_probe){.face=face};
            check_equal(cmeta_thread_create(&workers[i].thread,face_thread_run,&workers[i]),SALTS_OK);
        }
        for(size_t i=0u;i<4u;++i) {
            check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);check_true(workers[i].success);
        }
        check_equal(race.entered,4u);check_greater_equal(race.memory.calls,calls+3u);check_equal(race.memory.used,retained);
    }
}
