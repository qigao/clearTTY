#include "ot_cache_font_fixture.h"
#include "glyf_storage_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

typedef struct oc_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool gate;unsigned entered;} oc_parent;
static void *oc_allocate(void *context,size_t bytes) {
    oc_parent *parent=context;cmeta_mutex_lock(&parent->mutex);
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);void *storage=NULL;
    stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    if(parent->gate){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}
        while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    cmeta_mutex_unlock(&parent->mutex);return status==STL_OK?storage:NULL;
}
static void oc_deallocate(void *context,void *storage,size_t bytes) {
    oc_parent *parent=context;cmeta_mutex_lock(&parent->mutex);
    allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);
}
static hb_face_allocator_t oc_allocator(oc_parent *parent) {return (hb_face_allocator_t){parent,oc_allocate,oc_deallocate};}
typedef struct oc_trace {unsigned calls;float xmax,ymax;} oc_trace;
static void oc_point(hb_draw_funcs_t *funcs,void *data,hb_draw_state_t *state,float x,float y,void *context) {
    (void)funcs;(void)state;(void)context;oc_trace *trace=data;++trace->calls;
    if(x>trace->xmax)trace->xmax=x;if(y>trace->ymax)trace->ymax=y;
}
typedef struct oc_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_draw_funcs_t *draw;hb_codepoint_t glyph;} oc_graph;
static void oc_destroy(oc_graph *graph) {
    hb_font_destroy(graph->font);hb_draw_funcs_destroy(graph->draw);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);
    *graph=(oc_graph){0};
}
static bool oc_font(oc_graph *graph,oc_parent *parent) {
    hb_face_allocator_t allocator=oc_allocator(parent);graph->font=hb_font_create_with_allocator(graph->face,&allocator);
    if(graph->font==NULL)return false;
    const float coordinate=650.0f;hb_font_set_var_coords_design(graph->font,&coordinate,1u);
    return hb_font_allocation_successful(graph->font) && hb_font_get_nominal_glyph(graph->font,'M',&graph->glyph) && graph->glyph==3u;
}
static bool oc_create_source(oc_graph *graph,hb_blob_t *source,oc_parent *face_parent,oc_parent *font_parent) {
    graph->source=source;if(graph->source==NULL)return false;
    hb_face_allocator_t allocator=oc_allocator(face_parent);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);
    if(graph->face==NULL || !oc_font(graph,font_parent))return false;
    graph->draw=hb_draw_funcs_create();if(graph->draw==hb_draw_funcs_get_empty())return false;
    hb_draw_funcs_set_move_to_func(graph->draw,oc_point,NULL,NULL);hb_draw_funcs_set_line_to_func(graph->draw,oc_point,NULL,NULL);
    hb_draw_funcs_make_immutable(graph->draw);return true;
}
static bool oc_create(oc_graph *graph,unsigned profile,oc_parent *face_parent,oc_parent *font_parent) {
    return oc_create_source(graph,test_ot_cache_font(profile),face_parent,font_parent);
}
enum { OC_HORIZONTAL,OC_VERTICAL,OC_ORIGIN,OC_DRAW,OC_OPERATIONS };
typedef struct oc_result {bool success,reported;hb_position_t x,y;oc_trace trace;} oc_result;
static oc_result oc_query(oc_graph *graph,unsigned operation) {
    oc_result result={0};
    if(operation==OC_HORIZONTAL)result.x=hb_font_get_glyph_h_advance(graph->font,graph->glyph);
    else if(operation==OC_VERTICAL)result.y=hb_font_get_glyph_v_advance(graph->font,graph->glyph);
    else if(operation==OC_ORIGIN)result.reported=hb_font_get_glyph_v_origin(graph->font,graph->glyph,&result.x,&result.y)!=0;
    else result.reported=hb_font_draw_glyph_or_fail(graph->font,graph->glyph,graph->draw,&result.trace)!=0;
    bool state=hb_font_allocation_successful(graph->font)!=0 && hb_face_data_successful(graph->face)!=0;
    result.success=(operation<OC_ORIGIN || result.reported) && state;return result;
}
static bool oc_value(unsigned profile,unsigned operation,oc_result value) {
    if(!value.success)return false;
    bool store=profile!=TEST_OT_GVAR_ONE && profile!=TEST_OT_GVAR_ZERO;
    bool delta=store && profile!=TEST_OT_STORE_ZERO;
    if(operation==OC_HORIZONTAL)return value.x==(delta?576:512);
    if(operation==OC_VERTICAL)return value.y==(delta?-1152:-1024);
    if(operation==OC_ORIGIN)return value.x==(delta?288:256) && value.y==(store?(delta?1028:900):896);
    return value.trace.calls>0u && value.trace.xmax==512.0f && value.trace.ymax==768.0f;
}
static bool oc_storage_value(unsigned kind,unsigned operation,oc_result result) {
    if(!result.success)return false;bool compound=kind==TEST_GLYF_COMPOUND;
    if(operation==OC_HORIZONTAL)return result.x==(compound?2048:576);
    if(operation==OC_VERTICAL)return result.y==-1024;
    if(operation==OC_ORIGIN)return result.x==(compound?1024:288) && result.y==896;
    return result.trace.calls>0u && result.trace.xmax==(compound?1600.0f:576.0f) && result.trace.ymax==768.0f;
}
typedef struct oc_worker {oc_graph *graph;unsigned operation,profile;bool success,sparse;cmeta_thread_t thread;} oc_worker;
static void oc_run(void *context) {
    oc_worker *worker=context;worker->success=true;
    for(unsigned i=0u;i<16u;++i){oc_result result=oc_query(worker->graph,worker->operation);
        bool valid=worker->sparse?oc_storage_value(worker->profile,worker->operation,result):oc_value(worker->profile,worker->operation,result);
        if(!valid)worker->success=false;}
}

suite("HarfBuzz selected native OT cache leases") {
    static oc_parent parents[3];static oc_graph graph;static oc_worker workers[4];
    before_each() {
        for(unsigned i=0u;i<3u;++i){parents[i]=(oc_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};
            cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);
            cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}
    }
    after_each() {
        for(unsigned i=0u;i<3u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;
            if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i)if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
        oc_destroy(&graph);
        for(unsigned i=0u;i<3u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);
            cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}
    }
    for(unsigned profile=0u;profile<TEST_OT_CACHE_PROFILES;++profile){for(unsigned operation=0u;operation<OC_OPERATIONS;++operation){
    it("uses authored variable metrics and stable idle cache ownership profile=%u operation=%u",profile,operation) {
        check_true(oc_create(&graph,profile,&parents[0],&parents[1]));oc_result result=oc_query(&graph,operation);
        check_true(oc_value(profile,operation,result));size_t face_calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;
        check_true(oc_value(profile,operation,oc_query(&graph,operation)));check_equal(parents[0].memory.calls,face_calls);check_equal(parents[1].memory.calls,font_calls);
    }
    for(unsigned domain=0u;domain<2u;++domain){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops every observed cache metadata refusal without retry profile=%u operation=%u domain=%u capacity=%u",profile,operation,domain,capacity) {
        check_true(oc_create(&graph,profile,&parents[0],&parents[1]));size_t before=parents[domain].memory.calls;
        check_true(oc_value(profile,operation,oc_query(&graph,operation)));size_t requests=parents[domain].memory.calls-before;oc_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){
            for(unsigned i=0u;i<2u;++i)parents[i].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_true(oc_create(&graph,profile,&parents[0],&parents[1]));parents[domain].memory.fail_at=parents[domain].memory.calls+point;
            oc_result result=oc_query(&graph,operation);check_false(result.success);check_false(hb_font_allocation_successful(graph.font));
            if(operation>=OC_ORIGIN)check_false(result.reported);
            check_equal(parents[domain].memory.calls,parents[domain].memory.fail_at);
            if(operation==OC_HORIZONTAL)check_equal(result.x,0);if(operation==OC_VERTICAL)check_equal(result.y,0);
            if(operation==OC_DRAW)check_equal(result.trace.calls,0u);
            size_t face_calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;
            check_false(oc_query(&graph,operation).success);check_equal(parents[0].memory.calls,face_calls);check_equal(parents[1].memory.calls,font_calls);
            oc_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);check_equal(parents[1].memory.used,(size_t)0u);
        }
    }
    }}
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("admits exact cumulative cache peak and rejects one byte less profile=%u operation=%u short=%u",profile,operation,short_limit) {
        check_true(oc_create(&graph,profile,&parents[0],&parents[0]));parents[0].memory.peak=parents[0].memory.used;size_t retained=parents[0].memory.used;
        check_true(oc_value(profile,operation,oc_query(&graph,operation)));size_t peak=parents[0].memory.peak;check_greater(peak,retained);oc_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(oc_create(&graph,profile,&parents[0],&parents[0]));
        parents[0].memory.limit=peak-short_limit;oc_result result=oc_query(&graph,operation);
        check_equal(result.success,short_limit==0u);if(short_limit==0u)check_true(oc_value(profile,operation,result));
        else check_false(hb_font_allocation_successful(graph.font));check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }}
    for(unsigned profile=0u;profile<TEST_OT_CACHE_PROFILES;++profile){
    it("invalidates scaled origin while keeping coordinate-independent storage profile=%u",profile) {
        check_true(oc_create(&graph,profile,&parents[0],&parents[1]));oc_result original=oc_query(&graph,OC_ORIGIN);check_true(oc_value(profile,OC_ORIGIN,original));
        hb_font_set_scale(graph.font,2048,2048);oc_result scaled=oc_query(&graph,OC_ORIGIN);check_true(scaled.success);
        check_equal(scaled.x,original.x*2);check_equal(scaled.y,original.y*2);
    }
    }
    it("charges all seventeen scalar slots instead of the inline static length") {
        check_true(oc_create(&graph,TEST_OT_STORE_ONE,&parents[0],&parents[1]));check_true(oc_query(&graph,OC_HORIZONTAL).success);
        size_t used=parents[1].memory.used;oc_destroy(&graph);check_true(oc_create(&graph,TEST_OT_STORE_WIDE,&parents[0],&parents[1]));
        check_true(oc_query(&graph,OC_HORIZONTAL).success);check_equal(parents[1].memory.used,used+16u*sizeof(int));
    }
    it("keeps zero-tuple scalar caches logical without a Font allocation") {
        check_true(oc_create(&graph,TEST_OT_GVAR_ZERO,&parents[0],&parents[1]));size_t calls=parents[1].memory.calls;
        check_true(oc_value(TEST_OT_GVAR_ZERO,OC_DRAW,oc_query(&graph,OC_DRAW)));check_equal(parents[1].memory.calls,calls);
    }
    it("retains Face scratch in its own domain after the first querying Font retires") {
        check_true(oc_create(&graph,TEST_OT_GVAR_ONE,&parents[0],&parents[1]));check_true(oc_query(&graph,OC_DRAW).success);
        hb_font_destroy(graph.font);graph.font=NULL;check_equal(parents[1].memory.used,(size_t)0u);size_t first_calls=parents[1].memory.calls;
        check_true(oc_font(&graph,&parents[2]));check_true(oc_value(TEST_OT_GVAR_ONE,OC_DRAW,oc_query(&graph,OC_DRAW)));
        oc_destroy(&graph);check_equal(parents[1].memory.calls,first_calls);check_equal(parents[0].memory.used,(size_t)0u);check_equal(parents[2].memory.used,(size_t)0u);
    }
    for(unsigned profile=0u;profile<2u;++profile){
    it("invalidates variation caches without retaining obsolete coordinates profile=%u",profile) {
        check_true(oc_create(&graph,profile,&parents[0],&parents[1]));check_true(oc_value(profile,OC_HORIZONTAL,oc_query(&graph,OC_HORIZONTAL)));
        const float coordinate=900.0f;hb_font_set_var_coords_design(graph.font,&coordinate,1u);oc_result result=oc_query(&graph,OC_HORIZONTAL);
        check_true(result.success);check_equal(result.x,profile==TEST_OT_STORE_ONE?640:512);
    }
    }
    for(unsigned kind=0u;kind<3u;++kind){
    it("releases forced concurrent cache publication losers kind=%u",kind) {
        unsigned profile=kind==2u?TEST_OT_GVAR_ONE:TEST_OT_STORE_ONE;
        unsigned operation=kind==0u?OC_HORIZONTAL:kind==1u?OC_ORIGIN:OC_DRAW;
        check_true(oc_create(&graph,profile,&parents[0],&parents[1]));check_true(oc_value(profile,operation,oc_query(&graph,operation)));
        size_t retained=parents[1].memory.used;hb_font_destroy(graph.font);graph.font=NULL;check_equal(parents[1].memory.used,(size_t)0u);
        check_true(oc_font(&graph,&parents[1]));hb_font_make_immutable(graph.font);parents[1].gate=true;parents[1].entered=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(oc_worker){.graph=&graph,.profile=profile,.operation=operation};
            check_equal(cmeta_thread_create(&workers[i].thread,oc_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);check_true(workers[i].success);}
        check_equal(parents[1].entered,4u);check_equal(parents[1].memory.used,retained);
    }
    }
    it("rejects concurrent temporary cache pressure within its exact parent capacity") {
        check_true(oc_create(&graph,TEST_OT_STORE_ONE,&parents[0],&parents[1]));check_true(oc_query(&graph,OC_HORIZONTAL).success);
        size_t capacity=parents[1].memory.used;hb_font_destroy(graph.font);graph.font=NULL;check_equal(parents[1].memory.used,(size_t)0u);
        check_true(oc_font(&graph,&parents[1]));hb_font_make_immutable(graph.font);
        parents[1].memory.limit=capacity;parents[1].memory.peak=parents[1].memory.used;parents[1].memory.failure=STL_CAPACITY_EXCEEDED;
        parents[1].gate=true;parents[1].entered=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(oc_worker){.graph=&graph,.profile=TEST_OT_STORE_ONE,.operation=OC_HORIZONTAL};
            check_equal(cmeta_thread_create(&workers[i].thread,oc_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
        check_equal(parents[1].entered,4u);check_false(hb_font_allocation_successful(graph.font));check_less_equal(parents[1].memory.peak,capacity);
        size_t calls=parents[1].memory.calls;check_false(oc_query(&graph,OC_HORIZONTAL).success);check_equal(parents[1].memory.calls,calls);
    }
    for(unsigned kind=TEST_GLYF_PRIVATE;kind<=TEST_GLYF_COMPOUND;++kind){for(unsigned operation=0u;operation<OC_OPERATIONS;++operation){
    it("applies real sparse tuple deltas and IUP through owned arrays kind=%u operation=%u",kind,operation) {
        check_true(oc_create_source(&graph,test_glyf_storage_font(kind),&parents[0],&parents[1]));if(kind==TEST_GLYF_COMPOUND)graph.glyph=4u;
        check_true(oc_storage_value(kind,operation,oc_query(&graph,operation)));size_t calls=parents[0].memory.calls;
        check_true(oc_storage_value(kind,operation,oc_query(&graph,operation)));check_equal(parents[0].memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("rejects every observed owned point/delta/index array request kind=%u operation=%u capacity=%u",kind,operation,capacity) {
        check_true(oc_create_source(&graph,test_glyf_storage_font(kind),&parents[0],&parents[1]));if(kind==TEST_GLYF_COMPOUND)graph.glyph=4u;
        size_t before=parents[0].memory.calls;check_true(oc_storage_value(kind,operation,oc_query(&graph,operation)));
        size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)0u);oc_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){for(unsigned i=0u;i<2u;++i)
                parents[i].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_true(oc_create_source(&graph,test_glyf_storage_font(kind),&parents[0],&parents[1]));if(kind==TEST_GLYF_COMPOUND)graph.glyph=4u;
            parents[0].memory.fail_at=parents[0].memory.calls+point;oc_result result=oc_query(&graph,operation);
            check_false(result.success);check_false(hb_font_allocation_successful(graph.font));check_true(hb_face_data_successful(graph.face));
            if(operation==OC_HORIZONTAL)check_equal(result.x,0);if(operation==OC_VERTICAL)check_equal(result.y,0);
            if(operation>=OC_ORIGIN)check_false(result.reported);if(operation==OC_DRAW)check_equal(result.trace.calls,0u);
            check_equal(parents[0].memory.calls,parents[0].memory.fail_at);size_t face_calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;
            check_false(oc_query(&graph,operation).success);check_equal(parents[0].memory.calls,face_calls);check_equal(parents[1].memory.calls,font_calls);
            oc_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);check_equal(parents[1].memory.used,(size_t)0u);
        }
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges old and candidate working storage at the actual cumulative peak kind=%u operation=%u short=%u",kind,operation,short_limit) {
        check_true(oc_create_source(&graph,test_glyf_storage_font(kind),&parents[0],&parents[0]));if(kind==TEST_GLYF_COMPOUND)graph.glyph=4u;
        parents[0].memory.peak=parents[0].memory.used;check_true(oc_storage_value(kind,operation,oc_query(&graph,operation)));size_t peak=parents[0].memory.peak;
        oc_destroy(&graph);parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_true(oc_create_source(&graph,test_glyf_storage_font(kind),&parents[0],&parents[0]));if(kind==TEST_GLYF_COMPOUND)graph.glyph=4u;
        check_greater(peak,parents[0].memory.used);parents[0].memory.limit=peak-short_limit;
        oc_result result=oc_query(&graph,operation);check_equal(result.success,short_limit==0u);
        if(short_limit==0u)check_true(oc_storage_value(kind,operation,result));else check_false(hb_font_allocation_successful(graph.font));
        check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }}
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("grows retained arrays transactionally from a simple to a compound outline short=%u",short_limit) {
        check_true(oc_create_source(&graph,test_glyf_storage_font(TEST_GLYF_PRIVATE),&parents[0],&parents[1]));
        check_true(oc_storage_value(TEST_GLYF_PRIVATE,OC_DRAW,oc_query(&graph,OC_DRAW)));size_t retained=parents[0].memory.used;
        parents[0].memory.peak=retained;graph.glyph=4u;check_true(oc_storage_value(TEST_GLYF_COMPOUND,OC_DRAW,oc_query(&graph,OC_DRAW)));
        size_t peak=parents[0].memory.peak;check_greater(peak,retained);oc_destroy(&graph);
        for(unsigned i=0u;i<2u;++i)parents[i].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_true(oc_create_source(&graph,test_glyf_storage_font(TEST_GLYF_PRIVATE),&parents[0],&parents[1]));
        check_true(oc_query(&graph,OC_DRAW).success);parents[0].memory.limit=peak-short_limit;graph.glyph=4u;
        oc_result result=oc_query(&graph,OC_DRAW);check_equal(result.success,short_limit==0u);
        if(short_limit!=0u){check_false(result.reported);check_equal(result.trace.calls,0u);}
    }
    }
    for(unsigned kind=TEST_GLYF_BAD_SIZE;kind<=TEST_GLYF_BAD_SHARED;++kind){for(unsigned operation=0u;operation<OC_OPERATIONS;++operation){
    it("records invalid tuple data separately from allocation refusal kind=%u operation=%u",kind,operation) {
        check_true(oc_create_source(&graph,test_glyf_storage_font(kind),&parents[0],&parents[1]));
        oc_result result=oc_query(&graph,operation);check_false(result.success);check_true(hb_font_allocation_successful(graph.font));
        check_false(hb_face_data_successful(graph.face));if(operation<OC_ORIGIN)check_equal(operation==OC_HORIZONTAL?result.x:result.y,0);
        else check_false(result.reported);if(operation==OC_DRAW)check_equal(result.trace.calls,0u);
        size_t calls=parents[2].memory.calls;hb_face_allocator_t allocator=oc_allocator(&parents[2]);
        hb_font_t *rejected=hb_font_create_with_allocator(graph.face,&allocator);check_null(rejected);hb_font_destroy(rejected);check_equal(parents[2].memory.calls,calls);
        size_t face_calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_false(oc_query(&graph,operation).success);
        check_equal(parents[0].memory.calls,face_calls);check_equal(parents[1].memory.calls,font_calls);
    }
    }}
    for(unsigned kind=TEST_GLYF_BAD_SIZE;kind<=TEST_GLYF_BAD_SHARED;++kind){for(unsigned vertical=0u;vertical<2u;++vertical){
    it("invalidates the whole strided advance batch when a later glyph has bad tuple data kind=%u vertical=%u",kind,vertical) {
        check_true(oc_create_source(&graph,test_glyf_storage_font(kind),&parents[0],&parents[1]));
        const struct {hb_codepoint_t glyph;unsigned guard;} glyphs[]={{2u,0x1234u},{3u,0x5678u}};
        struct {hb_position_t advance;unsigned guard;} output[]={{123,0x1357u},{456,0x2468u}};
        if(vertical!=0u)hb_font_get_glyph_v_advances(graph.font,2u,&glyphs[0].glyph,sizeof(glyphs[0]),&output[0].advance,sizeof(output[0]));
        else hb_font_get_glyph_h_advances(graph.font,2u,&glyphs[0].glyph,sizeof(glyphs[0]),&output[0].advance,sizeof(output[0]));
        check_equal(output[0].advance,0);check_equal(output[1].advance,0);
        check_equal(output[0].guard,0x1357u);check_equal(output[1].guard,0x2468u);
        check_true(hb_font_allocation_successful(graph.font));check_false(hb_face_data_successful(graph.face));
    }
    }}
    it("does not confuse an invalid requested glyph index with failed Face data") {
        check_false(hb_face_data_successful(NULL));check_true(hb_face_data_successful(hb_face_get_empty()));
        check_true(oc_create_source(&graph,test_glyf_storage_font(TEST_GLYF_PRIVATE),&parents[0],&parents[1]));graph.glyph=1000u;
        oc_result result=oc_query(&graph,OC_DRAW);check_false(result.reported);check_equal(result.trace.calls,0u);check_true(hb_face_data_successful(graph.face));
    }
    for(unsigned kind=TEST_GLYF_PRIVATE;kind<=TEST_GLYF_COMPOUND;++kind){
    it("retains bound working-array descriptors through concurrent scratch candidates kind=%u",kind) {
        check_true(oc_create_source(&graph,test_glyf_storage_font(kind),&parents[0],&parents[1]));if(kind==TEST_GLYF_COMPOUND)graph.glyph=4u;
        check_true(oc_storage_value(kind,OC_DRAW,oc_query(&graph,OC_DRAW)));size_t retained=parents[0].memory.used;
        hb_font_destroy(graph.font);graph.font=NULL;check_true(oc_font(&graph,&parents[1]));if(kind==TEST_GLYF_COMPOUND)graph.glyph=4u;
        hb_font_make_immutable(graph.font);parents[1].gate=true;parents[1].entered=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(oc_worker){.graph=&graph,.operation=OC_DRAW,.profile=kind,.sparse=true};
            check_equal(cmeta_thread_create(&workers[i].thread,oc_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);check_true(workers[i].success);}
        check_equal(parents[1].entered,4u);check_equal(parents[0].memory.used,retained);
    }
    }
}
