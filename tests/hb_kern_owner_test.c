#define ALLOCATION_TEST_BLOCKS 1024
#include "kern_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <limits.h>
#include <salts/thread.h>
#include <tinytest.h>

static bool ko_nested_query(void *context);
typedef struct ko_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool gate,measure,refuse_gated;size_t gate_bytes,max_request;unsigned entered;void *nested;bool nested_entered,nested_ok;} ko_parent;
static void *ko_allocate(void *context,size_t bytes) {ko_parent *parent=context;cmeta_mutex_lock(&parent->mutex);void *storage=NULL;
    if(parent->gate && bytes==parent->gate_bytes && parent->entered==0u && parent->refuse_gated)parent->memory.fail_at=parent->memory.calls+1u;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    if(parent->measure && bytes>parent->max_request)parent->max_request=bytes;
    if(parent->gate && bytes==parent->gate_bytes){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;
    cmeta_mutex_unlock(&parent->mutex);if(nested!=NULL)parent->nested_ok=ko_nested_query(nested);return status==STL_OK?storage:NULL;}
static void ko_deallocate(void *context,void *storage,size_t bytes) {ko_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t ko_allocator(ko_parent *parent) {return (hb_face_allocator_t){parent,ko_allocate,ko_deallocate};}
typedef struct ko_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_shape_plan_t *plan;hb_buffer_t *buffer;unsigned profile,records,mode;hb_feature_t feature;hb_segment_properties_t properties;} ko_graph;
static void ko_destroy(ko_graph *graph) {hb_shape_plan_destroy(graph->plan);hb_buffer_destroy(graph->buffer);hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(ko_graph){0};}
static bool ko_create(ko_graph *graph,unsigned profile,unsigned records,bool large,unsigned mode,bool rtl,ko_parent *face,ko_parent *font) {
    graph->profile=profile;graph->records=records;graph->mode=mode;graph->properties=(hb_segment_properties_t){rtl?HB_DIRECTION_RTL:HB_DIRECTION_LTR,HB_SCRIPT_LATIN,HB_LANGUAGE_INVALID,NULL,NULL};
    graph->feature=(hb_feature_t){HB_TAG('k','e','r','n'),mode==0u?1u:0u,0u,UINT_MAX};graph->source=test_kern_owner_font(profile,records,large);if(graph->source==NULL)return false;
    if(face!=NULL){hb_face_allocator_t allocator=ko_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);}else graph->face=hb_face_create(graph->source,0u);
    if(graph->face==NULL || graph->face==hb_face_get_empty())return false;
    if(font!=NULL){hb_face_allocator_t allocator=ko_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);}else {graph->font=hb_font_create(graph->face);hb_ot_font_set_funcs(graph->font);}
    if(graph->font==NULL || graph->font==hb_font_get_empty())return false;
    hb_codepoint_t glyph=0u;if(!hb_font_get_nominal_glyph(graph->font,'A',&glyph) || glyph!=2u || hb_font_get_glyph_h_advance(graph->font,2u)!=512)return false;
    graph->buffer=hb_buffer_create();return graph->buffer!=hb_buffer_get_empty() && hb_font_allocation_successful(graph->font);}
static hb_shape_plan_t *ko_new_plan(ko_graph *graph,bool cached) {const char *shapers[]={"ot",NULL};return cached?hb_shape_plan_create_cached(graph->face,&graph->properties,&graph->feature,1u,shapers):hb_shape_plan_create(graph->face,&graph->properties,&graph->feature,1u,shapers);}
static bool ko_plan(ko_graph *graph,bool cached) {hb_shape_plan_destroy(graph->plan);graph->plan=ko_new_plan(graph,cached);return graph->plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(graph->face);}
static bool ko_shape(ko_graph *graph,hb_shape_plan_t *plan,hb_buffer_t *buffer,unsigned length) {hb_buffer_clear_contents(buffer);hb_buffer_set_segment_properties(buffer,&graph->properties);hb_buffer_add_utf8(buffer,"AAAA",4,0,(int)length);
    if(!hb_shape_plan_execute(plan,graph->font,buffer,&graph->feature,1u) || !hb_font_allocation_successful(graph->font))return false;
    unsigned count=0u;hb_glyph_info_t *info=hb_buffer_get_glyph_infos(buffer,&count);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(buffer,NULL);if(count!=length)return false;
    int records=graph->mode==0u?(int)graph->records:0;
    for(unsigned i=0u;i<count;++i){unsigned cluster=graph->properties.direction==HB_DIRECTION_RTL?count-1u-i:i;
        int advance=512-(test_kern_state(graph->profile)?64*records:32*records*((i>0u?1:0)+(i+1u<count?1:0)));
        int offset=test_kern_state(graph->profile)?-64*records:i>0u?-32*records:0;
        if(info[i].codepoint!=2u || info[i].cluster!=cluster || positions[i].x_advance!=advance || positions[i].y_advance!=0 || positions[i].x_offset!=offset || positions[i].y_offset!=0){info("kern profile=%u records=%u mode=%u index=%u glyph=%u cluster=%u advance=%d offset=%d expected=%u/%d/%d",graph->profile,graph->records,graph->mode,i,info[i].codepoint,info[i].cluster,positions[i].x_advance,positions[i].x_offset,cluster,advance,offset);return false;}}
    return true;}
enum {KO_PLAN,KO_APPLY,KO_PHASES};
static bool ko_query(ko_graph *graph,unsigned phase) {return phase==KO_PLAN?ko_plan(graph,true):ko_shape(graph,graph->plan,graph->buffer,4u);}
static bool ko_prepare(ko_graph *graph,unsigned profile,unsigned phase,ko_parent *face,ko_parent *font) {return ko_create(graph,profile,9u,true,0u,false,face,font) && (phase==KO_PLAN || ko_plan(graph,true));}
typedef struct ko_nested {unsigned profile,refusal;ko_parent *parent;} ko_nested;
static bool ko_nested_query(void *context) {ko_nested *nested=context;ko_graph graph={0};bool ok=ko_create(&graph,nested->profile,3u,true,0u,false,nested->parent,nested->parent);
    if(ok && nested->refusal!=0u){nested->parent->memory.fail_at=nested->parent->memory.calls+1u;nested->parent->memory.failure=nested->refusal==1u?STL_OUT_OF_MEMORY:STL_CAPACITY_EXCEEDED;}
    if(ok)ok=ko_plan(&graph,false) && ko_shape(&graph,graph.plan,graph.buffer,4u);ko_destroy(&graph);return ok;}
typedef struct ko_worker {ko_graph *graph;hb_buffer_t *buffer;cmeta_thread_t thread;bool success,release;} ko_worker;
static void ko_run(void *context) {ko_worker *worker=context;if(worker->release){worker->success=strcmp(hb_shape_plan_get_shaper(worker->graph->plan),"ot")==0;ko_destroy(worker->graph);return;}
    hb_shape_plan_t *plan=ko_new_plan(worker->graph,true);worker->success=plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(worker->graph->face);
    for(unsigned i=0u;i<8u && worker->success;++i)worker->success=ko_shape(worker->graph,plan,worker->buffer,4u);hb_shape_plan_destroy(plan);}

suite("selected kern kerx subtable and glyph-set owners") {
    static ko_parent parents[2];static ko_graph graph;static ko_worker workers[4];const unsigned counts[]={0u,1u,9u,65u};
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(ko_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i){if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}hb_buffer_destroy(workers[i].buffer);workers[i].buffer=NULL;}
        ko_destroy(&graph);for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    for(unsigned profile=0u;profile<TEST_KERN_PROFILES;++profile){
    for(unsigned ci=0u;ci<4u;++ci){for(unsigned large=0u;large<2u;++large){for(unsigned mode=0u;mode<2u;++mode){for(unsigned rtl=0u;rtl<2u;++rtl){for(unsigned length=1u;length<=4u;length+=3u){
    it("preserves exact pair state and format3 positioning profile=%u count=%u large=%u mode=%u rtl=%u length=%u",profile,counts[ci],large,mode,rtl,length) {
        check_true(ko_create(&graph,profile,counts[ci],large!=0u,mode,rtl!=0u,&parents[0],&parents[1]));check_true(ko_plan(&graph,ci%2u==0u));check_true(ko_shape(&graph,graph.plan,graph.buffer,length));
        size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_true(ko_shape(&graph,graph.plan,graph.buffer,length));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);
    }
    }}}}}
    for(unsigned phase=0u;phase<KO_PHASES;++phase){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops every record capsule page map and scratch refusal profile=%u phase=%u capacity=%u",profile,phase,capacity) {
        check_true(ko_prepare(&graph,profile,phase,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;check_true(ko_query(&graph,phase));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)0u);ko_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(ko_prepare(&graph,profile,phase,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;info("kern request %zu/%zu at %zu",point,requests,parents[0].memory.fail_at);
            check_false(ko_query(&graph,phase));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_false(ko_query(&graph,phase));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);
            ko_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);check_equal(parents[0].memory.live,(size_t)0u);
        }
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges exact complete-array set and scratch peaks profile=%u phase=%u short=%u",profile,phase,short_limit) {
        check_true(ko_prepare(&graph,profile,phase,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(ko_query(&graph,phase));size_t peak=parents[0].memory.peak;ko_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(ko_prepare(&graph,profile,phase,&parents[0],&parents[1]));
        check_greater(peak,parents[0].memory.used);parents[0].memory.peak=parents[0].memory.used;parents[0].memory.limit=peak-short_limit;check_equal(ko_query(&graph,phase),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }
    for(unsigned refusal=0u;refusal<3u;++refusal){
    it("isolates an actual nested kern owner and its error profile=%u refusal=%u",profile,refusal) {
        check_true(ko_prepare(&graph,profile,KO_PLAN,&parents[0],&parents[1]));static ko_nested nested;nested=(ko_nested){profile,refusal,&parents[1]};parents[0].nested=&nested;size_t retained=parents[1].memory.used;
        check_true(ko_query(&graph,KO_PLAN));check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);check_equal(parents[1].memory.used,retained);
    }
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("releases four forced accelerator candidates and partial errors profile=%u refusal=%u",profile,refusal) {
        check_true(ko_prepare(&graph,profile,KO_PLAN,&parents[0],&parents[1]));parents[0].measure=true;check_true(ko_query(&graph,KO_PLAN));size_t candidate=parents[0].max_request;check_true(ko_shape(&graph,graph.plan,graph.buffer,4u));size_t retained=parents[0].memory.used;check_greater(candidate,(size_t)1024u);ko_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(ko_prepare(&graph,profile,KO_PLAN,&parents[0],&parents[1]));
        parents[0].measure=false;parents[0].gate_bytes=candidate;parents[0].gate=true;parents[0].refuse_gated=refusal!=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(ko_worker){.graph=&graph,.buffer=hb_buffer_create()};check_true(workers[i].buffer!=hb_buffer_get_empty());check_equal(cmeta_thread_create(&workers[i].thread,ko_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);if(refusal==0u)check_true(workers[i].success);}
        check_equal(parents[0].entered,4u);check_equal(hb_face_allocation_successful(graph.face)!=0,refusal==0u);if(refusal==0u)check_equal(parents[0].memory.used,retained);
        size_t calls=parents[0].memory.calls;check_equal(ko_query(&graph,KO_PLAN),refusal==0u);check_equal(parents[0].memory.calls,calls);
    }
    }
    for(unsigned release_thread=0u;release_thread<2u;++release_thread){
    it("releases plan owners after constructed Face records retire profile=%u thread=%u",profile,release_thread) {
        check_true(ko_prepare(&graph,profile,KO_APPLY,&parents[0],&parents[1]));check_true(ko_query(&graph,KO_APPLY));hb_font_destroy(graph.font);graph.font=NULL;hb_face_destroy(graph.face);graph.face=NULL;hb_blob_destroy(graph.source);graph.source=NULL;
        check_greater(parents[0].memory.used,(size_t)0u);
        if(release_thread!=0u){workers[0]=(ko_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,ko_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);}
        else ko_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);
    }
    }
    it("keeps standard independent kern and kerx ownership and output profile=%u",profile) {check_true(ko_create(&graph,profile,3u,true,0u,false,NULL,NULL));check_true(ko_plan(&graph,false));check_true(ko_shape(&graph,graph.plan,graph.buffer,4u));check_equal(parents[0].memory.calls,(size_t)0u);}
    }
}
