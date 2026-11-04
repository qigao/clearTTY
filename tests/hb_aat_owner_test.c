/* Covers81 published sets plus four in-flight chain/scratch candidates. */
#define ALLOCATION_TEST_BLOCKS 1024
#include "aat_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <limits.h>
#include <salts/thread.h>
#include <tinytest.h>

static bool ao_nested_query(void *context);
typedef struct ao_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool gate,measure,refuse_gated;size_t gate_bytes,max_request;unsigned entered;void *nested;bool nested_entered,nested_ok;} ao_parent;
static void *ao_allocate(void *context,size_t bytes) {ao_parent *parent=context;cmeta_mutex_lock(&parent->mutex);void *storage=NULL;
    if(parent->gate && bytes==parent->gate_bytes && parent->entered==0u && parent->refuse_gated)parent->memory.fail_at=parent->memory.calls+1u;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    if(parent->measure && bytes>parent->max_request)parent->max_request=bytes;
    if(parent->gate && bytes==parent->gate_bytes){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;
    cmeta_mutex_unlock(&parent->mutex);if(nested!=NULL)parent->nested_ok=ao_nested_query(nested);return status==STL_OK?storage:NULL;}
static void ao_deallocate(void *context,void *storage,size_t bytes) {ao_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t ao_allocator(ao_parent *parent) {return (hb_face_allocator_t){parent,ao_allocate,ao_deallocate};}
typedef struct ao_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_shape_plan_t *plan;hb_buffer_t *buffer;unsigned kind,chains,subtables,mode,feature_count;hb_feature_t features[129];hb_segment_properties_t properties;} ao_graph;
static void ao_destroy(ao_graph *graph) {hb_shape_plan_destroy(graph->plan);hb_buffer_destroy(graph->buffer);hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(ao_graph){0};}
static void ao_features(ao_graph *graph,unsigned mode) {graph->mode=mode;graph->feature_count=0u;
    if(graph->kind==TEST_AAT_KERN){graph->features[0]=(hb_feature_t){HB_TAG('k','e','r','n'),mode==1u?0u:1u,0u,UINT_MAX};graph->feature_count=1u;return;}
    if(mode==1u){graph->features[0]=(hb_feature_t){HB_TAG('l','i','g','a'),0u,0u,UINT_MAX};graph->feature_count=1u;}
    else if(mode==2u){graph->features[0]=(hb_feature_t){HB_TAG('l','i','g','a'),0u,1u,3u};graph->feature_count=1u;}
    else if(mode==3u){graph->features[0]=(hb_feature_t){HB_TAG('l','i','g','a'),0u,0u,1u};graph->features[1]=(hb_feature_t){HB_TAG('l','i','g','a'),0u,3u,4u};graph->feature_count=2u;}
    else if(mode==4u){for(unsigned i=0u;i<129u;++i)graph->features[i]=(hb_feature_t){HB_TAG('l','i','g','a'),1u,0u,UINT_MAX};graph->feature_count=129u;}}
static bool ao_create(ao_graph *graph,unsigned kind,unsigned chains,unsigned subtables,unsigned mode,ao_parent *face,ao_parent *font) {
    graph->kind=kind;graph->chains=chains;graph->subtables=subtables;graph->properties=(hb_segment_properties_t){HB_DIRECTION_LTR,HB_SCRIPT_LATIN,HB_LANGUAGE_INVALID,NULL,NULL};ao_features(graph,mode);
    graph->source=test_aat_owner_font(kind,chains,subtables);if(graph->source==NULL)return false;
    if(face!=NULL){hb_face_allocator_t allocator=ao_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);}else graph->face=hb_face_create(graph->source,0u);
    if(graph->face==NULL || graph->face==hb_face_get_empty())return false;
    if(font!=NULL){hb_face_allocator_t allocator=ao_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);}else {graph->font=hb_font_create(graph->face);hb_ot_font_set_funcs(graph->font);}
    if(graph->font==NULL || graph->font==hb_font_get_empty())return false;
    hb_codepoint_t glyph=0u;if(!hb_font_get_nominal_glyph(graph->font,'A',&glyph) || glyph!=2u || hb_font_get_glyph_h_advance(graph->font,2u)!=512 || hb_font_get_glyph_h_advance(graph->font,3u)!=512)return false;
    bool aat=hb_aat_layout_has_substitution(graph->face)!=0;hb_blob_t *kern_table=hb_face_reference_table(graph->face,HB_TAG('k','e','r','n'));
    bool kern=hb_blob_get_length(kern_table)!=0u;hb_blob_destroy(kern_table);
    if(aat!=(kind!=TEST_AAT_KERN) || kern!=(kind==TEST_AAT_KERN))return false;
    graph->buffer=hb_buffer_create();return graph->buffer!=hb_buffer_get_empty() && hb_font_allocation_successful(graph->font);}
static bool ao_plan(ao_graph *graph,bool cached) {const char *shapers[]={"ot",NULL};hb_shape_plan_destroy(graph->plan);
    graph->plan=cached?hb_shape_plan_create_cached(graph->face,&graph->properties,graph->features,graph->feature_count,shapers):hb_shape_plan_create(graph->face,&graph->properties,graph->features,graph->feature_count,shapers);
    return graph->plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(graph->face);}
static bool ao_mapped(const ao_graph *graph,unsigned index) {if(graph->chains==0u || graph->subtables==0u || graph->mode==1u)return false;
    if(graph->mode==2u && index>=1u && index<3u)return false;if(graph->mode==3u && (index==0u || index==3u))return false;return true;}
static bool ao_shape_buffer(ao_graph *graph,hb_buffer_t *buffer,unsigned length) {hb_buffer_clear_contents(buffer);hb_buffer_set_segment_properties(buffer,&graph->properties);hb_buffer_add_utf8(buffer,"AAAA",4,0,(int)length);
    if(!hb_shape_plan_execute(graph->plan,graph->font,buffer,graph->features,graph->feature_count) || !hb_face_allocation_successful(graph->face))return false;
    unsigned count=0u;hb_glyph_info_t *info=hb_buffer_get_glyph_infos(buffer,&count);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(buffer,NULL);if(count!=length)return false;
    for(unsigned i=0u;i<count;++i){unsigned expected=graph->kind==TEST_AAT_KERN?2u:ao_mapped(graph,i)?3u:2u;
        /* Each -64 pair gives -32 to both advances and to the right glyph's offset. */
        bool kern=graph->kind==TEST_AAT_KERN && graph->mode!=1u;
        int advance=512-(kern && i>0u?32:0)-(kern && i+1u<count?32:0);
        int offset=kern && i>0u?-32:0;
        if(info[i].codepoint!=expected || info[i].cluster!=i || positions[i].x_advance!=advance || positions[i].y_advance!=0 || positions[i].x_offset!=offset || positions[i].y_offset!=0)return false;}return true;}
enum {AO_PLAN,AO_APPLY,AO_PHASES};
static bool ao_query(ao_graph *graph,unsigned phase) {return phase==AO_PLAN?ao_plan(graph,true):ao_shape_buffer(graph,graph->buffer,4u);}
static bool ao_prepare(ao_graph *graph,unsigned kind,unsigned mode,unsigned phase,ao_parent *face,ao_parent *font) {
    return ao_create(graph,kind,3u,4u,mode,face,font) && (phase==AO_PLAN || ao_plan(graph,true));}
typedef struct ao_nested {unsigned kind,refusal;ao_parent *parent;} ao_nested;
static bool ao_nested_query(void *context) {ao_nested *nested=context;ao_graph graph={0};bool ok=ao_create(&graph,nested->kind,1u,1u,2u,nested->parent,nested->parent);
    if(ok && nested->refusal!=0u){nested->parent->memory.fail_at=nested->parent->memory.calls+1u;nested->parent->memory.failure=nested->refusal==1u?STL_OUT_OF_MEMORY:STL_CAPACITY_EXCEEDED;}
    if(ok)ok=ao_plan(&graph,false) && ao_shape_buffer(&graph,graph.buffer,4u);ao_destroy(&graph);return ok;}
typedef struct ao_worker {ao_graph *graph;hb_buffer_t *buffer;cmeta_thread_t thread;bool success,release;} ao_worker;
static void ao_run(void *context) {ao_worker *worker=context;
    if(worker->release){worker->success=strcmp(hb_shape_plan_get_shaper(worker->graph->plan),"ot")==0;ao_destroy(worker->graph);return;}
    worker->success=ao_shape_buffer(worker->graph,worker->buffer,4u);for(unsigned i=0u;i<7u && worker->success;++i)worker->success=ao_shape_buffer(worker->graph,worker->buffer,4u);}

suite("selected AAT maps chains and glyph scratch") {
    static ao_parent parents[2];static ao_graph graph;static ao_worker workers[4];
    const unsigned configs[][2]={{0u,0u},{1u,0u},{1u,1u},{3u,4u},{9u,9u}};
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(ao_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i){if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}hb_buffer_destroy(workers[i].buffer);workers[i].buffer=NULL;}
        ao_destroy(&graph);for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    for(unsigned kind=0u;kind<TEST_AAT_KINDS;++kind){
    for(unsigned config=0u;config<(kind==TEST_AAT_KERN?1u:5u);++config){for(unsigned mode=0u;mode<(kind==TEST_AAT_KERN?2u:5u);++mode){for(unsigned length=1u;length<=4u;length+=3u){
    it("preserves authored substitutions range flags and warm storage kind=%u config=%u mode=%u length=%u",kind,config,mode,length) {
        check_true(ao_create(&graph,kind,configs[config][0],configs[config][1],mode,&parents[0],&parents[1]));check_true(ao_plan(&graph,true));check_true(ao_shape_buffer(&graph,graph.buffer,length));
        size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_true(ao_shape_buffer(&graph,graph.buffer,length));
        if(mode==0u || kind==TEST_AAT_KERN)check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);
    }
    }}}
    for(unsigned phase=0u;phase<AO_PHASES;++phase){for(unsigned mode=0u;mode<=4u;mode+=2u){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops every map chain set or scratch refusal kind=%u phase=%u mode=%u capacity=%u",kind,phase,mode,capacity) {
        check_true(ao_prepare(&graph,kind,mode,phase,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;check_true(ao_query(&graph,phase));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)0u);ao_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(ao_prepare(&graph,kind,mode,phase,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;info("AAT request %zu/%zu at %zu",point,requests,parents[0].memory.fail_at);
            check_false(ao_query(&graph,phase));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_false(ao_query(&graph,phase));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);
            ao_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);check_equal(parents[0].memory.live,(size_t)0u);
        }
    }
    }}
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges exact old candidate and retained peaks kind=%u phase=%u short=%u",kind,phase,short_limit) {
        check_true(ao_prepare(&graph,kind,4u,phase,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(ao_query(&graph,phase));size_t peak=parents[0].memory.peak;ao_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(ao_prepare(&graph,kind,4u,phase,&parents[0],&parents[1]));
        check_greater(peak,parents[0].memory.used);parents[0].memory.peak=parents[0].memory.used;parents[0].memory.limit=peak-short_limit;check_equal(ao_query(&graph,phase),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }
    it("retains nested AAT plan arrays after Face Font and source retirement kind=%u",kind) {
        check_true(ao_create(&graph,kind,9u,9u,2u,&parents[0],&parents[1]));check_true(ao_plan(&graph,true));hb_font_destroy(graph.font);graph.font=NULL;hb_face_destroy(graph.face);graph.face=NULL;hb_blob_destroy(graph.source);graph.source=NULL;
        check_equal(strcmp(hb_shape_plan_get_shaper(graph.plan),"ot"),0);check_greater(parents[0].memory.used,(size_t)0u);hb_shape_plan_destroy(graph.plan);graph.plan=NULL;check_equal(parents[0].memory.used,(size_t)0u);
    }
    for(unsigned refusal=0u;refusal<3u;++refusal){
    it("isolates an actual nested AAT owner and its refusal kind=%u refusal=%u",kind,refusal) {
        check_true(ao_prepare(&graph,kind,2u,AO_APPLY,&parents[0],&parents[1]));static ao_nested nested;nested=(ao_nested){kind,refusal,&parents[1]};parents[0].nested=&nested;size_t retained=parents[1].memory.used;
        check_true(ao_query(&graph,AO_APPLY));check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);check_equal(parents[1].memory.used,retained);
    }
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("frees forced lazy candidates and scratch leases through original owners kind=%u refusal=%u",kind,refusal) {
        check_true(ao_prepare(&graph,kind,0u,AO_APPLY,&parents[0],&parents[1]));parents[0].measure=true;check_true(ao_query(&graph,AO_APPLY));size_t candidate_bytes=parents[0].max_request,retained=parents[0].memory.used;check_greater(candidate_bytes,(size_t)0u);
        if(kind!=TEST_AAT_KERN)check_greater(candidate_bytes,(size_t)1024u);ao_destroy(&graph);parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_true(ao_prepare(&graph,kind,0u,AO_APPLY,&parents[0],&parents[1]));parents[0].measure=false;parents[0].gate_bytes=candidate_bytes;parents[0].gate=true;
        parents[0].refuse_gated=refusal!=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(ao_worker){.graph=&graph,.buffer=hb_buffer_create()};check_true(workers[i].buffer!=hb_buffer_get_empty());check_equal(cmeta_thread_create(&workers[i].thread,ao_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);if(refusal==0u)check_true(workers[i].success);}
        check_equal(parents[0].entered,4u);check_equal(hb_face_allocation_successful(graph.face)!=0,refusal==0u);if(refusal==0u)check_equal(parents[0].memory.used,retained);
        size_t calls=parents[0].memory.calls;check_equal(ao_query(&graph,AO_APPLY),refusal==0u);check_equal(parents[0].memory.calls,calls);
    }
    }
    it("releases final AAT plan owners on another thread after Face retirement kind=%u",kind) {
        check_true(ao_prepare(&graph,kind,2u,AO_APPLY,&parents[0],&parents[1]));hb_font_destroy(graph.font);graph.font=NULL;hb_face_destroy(graph.face);graph.face=NULL;
        workers[0]=(ao_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,ao_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);check_equal(parents[0].memory.used,(size_t)0u);
    }
    it("preserves independent standard AAT allocation and output kind=%u",kind) {
        check_true(ao_create(&graph,kind,3u,4u,2u,NULL,NULL));check_true(ao_plan(&graph,false));check_true(ao_shape_buffer(&graph,graph.buffer,4u));check_equal(parents[0].memory.calls,(size_t)0u);
    }
    }
}
