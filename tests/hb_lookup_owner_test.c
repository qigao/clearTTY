#include "lookup_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <limits.h>
#include <salts/thread.h>
#include <tinytest.h>

static bool lo_nested_query(void *context);
typedef struct lo_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool gate;unsigned entered;void *nested;bool nested_entered,nested_ok;} lo_parent;
static void *lo_allocate(void *context,size_t bytes) {lo_parent *parent=context;cmeta_mutex_lock(&parent->mutex);void *storage=NULL;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    if(parent->gate){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}
        while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;
    cmeta_mutex_unlock(&parent->mutex);if(nested!=NULL)parent->nested_ok=lo_nested_query(nested);return status==STL_OK?storage:NULL;}
static void lo_deallocate(void *context,void *storage,size_t bytes) {lo_parent *parent=context;cmeta_mutex_lock(&parent->mutex);
    allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t lo_allocator(lo_parent *parent) {return (hb_face_allocator_t){parent,lo_allocate,lo_deallocate};}
typedef struct lo_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_buffer_t *buffer;hb_shape_plan_t *plan;unsigned profile;bool borrowed_face;} lo_graph;
static void lo_destroy(lo_graph *graph) {hb_shape_plan_destroy(graph->plan);hb_buffer_destroy(graph->buffer);hb_font_destroy(graph->font);
    if(!graph->borrowed_face)hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(lo_graph){0};}
static bool lo_plan(lo_graph *graph) {const hb_segment_properties_t properties={HB_DIRECTION_LTR,HB_SCRIPT_LATIN,HB_LANGUAGE_INVALID,NULL,NULL};const char *shapers[]={"ot",NULL};
    hb_shape_plan_destroy(graph->plan);graph->plan=hb_shape_plan_create_cached2(graph->face,&properties,NULL,0u,NULL,0u,shapers);
    return graph->plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(graph->face);}
static bool lo_create(lo_graph *graph,unsigned profile,bool expensive,bool duplicate,lo_parent *face,lo_parent *font) {
    graph->profile=profile;graph->source=test_lookup_owner_font(profile,expensive,duplicate);if(graph->source==NULL)return false;
    hb_face_allocator_t allocator=lo_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);if(graph->face==NULL)return false;
    allocator=lo_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);if(graph->font==NULL)return false;
    hb_codepoint_t glyph=0u;if(!hb_font_get_nominal_glyph(graph->font,'A',&glyph) || glyph!=2u || hb_font_get_glyph_h_advance(graph->font,glyph)!=512)return false;
    if(hb_font_get_glyph_h_advance(graph->font,4u)!=512)return false;graph->buffer=hb_buffer_create();return graph->buffer!=hb_buffer_get_empty() && hb_font_allocation_successful(graph->font);}
static bool lo_shape_buffer(lo_graph *graph,hb_buffer_t *buffer) {hb_buffer_clear_contents(buffer);hb_buffer_set_direction(buffer,HB_DIRECTION_LTR);hb_buffer_set_script(buffer,HB_SCRIPT_LATIN);
    hb_buffer_add_utf8(buffer,"AA",2,0,2);const char *shapers[]={"ot",NULL};bool ok=hb_shape_full(graph->font,buffer,NULL,0u,shapers)!=0;
    if(!ok || !hb_face_allocation_successful(graph->face) || !hb_font_allocation_successful(graph->font))return false;
    unsigned count=0u;hb_glyph_info_t *info=hb_buffer_get_glyph_infos(buffer,&count);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(buffer,NULL);
    if(graph->profile==TEST_LOOKUP_LIGATURE)return count==1u && info[0].codepoint==4u && info[0].cluster==0u && positions[0].x_advance==512;
    return count==2u && info[0].codepoint==2u && info[1].codepoint==2u && info[0].cluster==0u && info[1].cluster==1u &&
        positions[0].x_advance==(graph->profile==TEST_LOOKUP_EMPTY?512:448) && positions[1].x_advance==512;
}
enum {LO_PLAN,LO_SHAPE,LO_PHASES};
static bool lo_query(lo_graph *graph,unsigned phase) {return phase==LO_PLAN?lo_plan(graph):lo_shape_buffer(graph,graph->buffer);}
static bool lo_prepare(lo_graph *graph,unsigned profile,unsigned phase,lo_parent *face,lo_parent *font) {
    return lo_create(graph,profile,true,true,face,font) && (phase==LO_PLAN || lo_plan(graph));}
typedef struct lo_nested {unsigned profile;lo_parent *parent;} lo_nested;
static bool lo_nested_query(void *context) {lo_nested *nested=context;lo_graph graph={0};
    bool ok=lo_create(&graph,nested->profile,true,true,nested->parent,nested->parent) && lo_plan(&graph) && lo_query(&graph,LO_SHAPE);lo_destroy(&graph);return ok;}
typedef struct lo_worker {lo_graph *graph;hb_buffer_t *buffer;cmeta_thread_t thread;bool success,release;} lo_worker;
static void lo_run(void *context) {lo_worker *worker=context;worker->success=lo_shape_buffer(worker->graph,worker->buffer);
    if(worker->release){lo_destroy(worker->graph);return;}for(unsigned i=0u;i<15u && worker->success;++i)worker->success=lo_shape_buffer(worker->graph,worker->buffer);}

suite("selected GSUB GPOS lookup owners") {
    static lo_parent parents[2];static lo_graph graph;static lo_worker workers[4];
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(lo_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};
        cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;
            if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i){if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
            hb_buffer_destroy(workers[i].buffer);workers[i].buffer=NULL;}
        lo_destroy(&graph);for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);
            cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    it("keeps absent lookup tables empty without slot storage or inert Face dereferences") {
        check_true(lo_create(&graph,TEST_LOOKUP_EMPTY,false,false,&parents[0],&parents[1]));check_true(lo_plan(&graph));
        check_equal(hb_ot_layout_table_get_lookup_count(graph.face,HB_OT_TAG_GSUB),0u);check_equal(hb_ot_layout_table_get_lookup_count(graph.face,HB_OT_TAG_GPOS),0u);
        const hb_codepoint_t glyphs[]={2u,2u};size_t calls=parents[0].memory.calls;
        check_false(hb_ot_layout_lookup_would_substitute(graph.face,0u,glyphs,2u,true));check_false(hb_ot_layout_lookup_would_substitute(hb_face_get_empty(),UINT_MAX,glyphs,2u,true));
        check_true(lo_query(&graph,LO_SHAPE));check_equal(parents[0].memory.calls,calls);check_true(hb_face_allocation_successful(graph.face));
    }
    for(unsigned profile=0u;profile<TEST_LOOKUP_PROFILES;++profile){
    for(unsigned expensive=0u;expensive<2u;++expensive){for(unsigned duplicate=0u;duplicate<2u;++duplicate){
    it("shapes authored lookup output and reuses warm owner storage profile=%u expensive=%u duplicate=%u",profile,expensive,duplicate) {
        check_true(lo_create(&graph,profile,expensive!=0u,duplicate!=0u,&parents[0],&parents[1]));check_true(lo_plan(&graph));
        size_t before=parents[0].memory.calls;check_true(lo_query(&graph,LO_SHAPE));size_t requests=parents[0].memory.calls-before;
        check_equal(requests,expensive!=0u?(size_t)2u:(size_t)1u);before=parents[0].memory.calls;size_t font_calls=parents[1].memory.calls;
        for(unsigned i=0u;i<16u;++i)check_true(lo_query(&graph,LO_SHAPE));check_equal(parents[0].memory.calls,before);check_equal(parents[1].memory.calls,font_calls);
    }
    }}
    for(unsigned phase=0u;phase<LO_PHASES;++phase){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("propagates every observed slot accelerator or typed cache refusal profile=%u phase=%u capacity=%u",profile,phase,capacity) {
        check_true(lo_prepare(&graph,profile,phase,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;
        check_true(lo_query(&graph,phase));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)0u);lo_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(lo_prepare(&graph,profile,phase,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;
            check_false(lo_query(&graph,phase));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_false(lo_query(&graph,phase));check_false(lo_query(&graph,LO_SHAPE));
            check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);check_true(hb_face_data_successful(graph.face));
            lo_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);check_equal(parents[1].memory.used,(size_t)0u);
        }
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("accounts exact phase peak and rejects one byte less profile=%u phase=%u short=%u",profile,phase,short_limit) {
        check_true(lo_prepare(&graph,profile,phase,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(lo_query(&graph,phase));size_t peak=parents[0].memory.peak;
        lo_destroy(&graph);parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_true(lo_prepare(&graph,profile,phase,&parents[0],&parents[1]));check_greater(peak,parents[0].memory.used);parents[0].memory.peak=parents[0].memory.used;parents[0].memory.limit=peak-short_limit;
        check_equal(lo_query(&graph,phase),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }
    it("keeps lookup owners after original Face source and descriptors retire profile=%u",profile) {
        check_true(lo_prepare(&graph,profile,LO_SHAPE,&parents[0],&parents[1]));hb_face_t *retained=graph.face;graph.face=hb_font_get_face(graph.font);
        hb_face_destroy(retained);graph.borrowed_face=true;hb_blob_destroy(graph.source);graph.source=NULL;check_true(lo_query(&graph,LO_SHAPE));
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("releases racing lazy candidates and fences a published refusal profile=%u refusal=%u",profile,refusal) {
        check_true(lo_prepare(&graph,profile,LO_SHAPE,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;parents[0].gate=true;parents[0].entered=0u;
        if(refusal!=0u)parents[0].memory.fail_at=before+1u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(lo_worker){.graph=&graph,.buffer=hb_buffer_create()};check_true(workers[i].buffer!=hb_buffer_get_empty());
            check_equal(cmeta_thread_create(&workers[i].thread,lo_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);if(refusal==0u)check_true(workers[i].success);}
        check_equal(parents[0].entered,4u);check_equal(hb_face_allocation_successful(graph.face)!=0,refusal==0u);
        size_t calls=parents[0].memory.calls;check_equal(lo_query(&graph,LO_SHAPE),refusal==0u);check_equal(parents[0].memory.calls,calls);
        if(refusal==0u)check_equal(calls-before,(size_t)8u);
    }
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("isolates a nested actual cache owner and its refusal profile=%u refusal=%u",profile,refusal) {
        check_true(lo_prepare(&graph,profile,LO_SHAPE,&parents[0],&parents[1]));static lo_nested nested;nested=(lo_nested){profile,&parents[1]};
        parents[0].nested=&nested;if(refusal!=0u)parents[1].memory.fail_at=parents[1].memory.calls+1u;
        check_true(lo_query(&graph,LO_SHAPE));check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);
        check_true(hb_face_allocation_successful(graph.face));check_true(lo_query(&graph,LO_SHAPE));
    }
    }
    it("runs the final owning Font release on another thread profile=%u",profile) {
        check_true(lo_prepare(&graph,profile,LO_SHAPE,&parents[0],&parents[1]));check_true(lo_query(&graph,LO_SHAPE));
        hb_face_destroy(graph.face);graph.face=hb_font_get_face(graph.font);graph.borrowed_face=true;hb_blob_destroy(graph.source);graph.source=NULL;
        workers[0]=(lo_worker){.graph=&graph,.buffer=hb_buffer_create(),.release=true};check_true(workers[0].buffer!=hb_buffer_get_empty());
        check_equal(cmeta_thread_create(&workers[0].thread,lo_run,&workers[0]),SALTS_OK);
        check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);check_equal(parents[0].memory.used,(size_t)0u);
    }
    }
}
