#include "script_plan_font_fixture.h"
#include "allocation_fixture.h"
#include <limits.h>
#include <salts/thread.h>
#include <tinytest.h>

static bool sp_nested_query(void *context);
typedef struct sp_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool gate;unsigned entered;void *nested;bool nested_entered,nested_ok;} sp_parent;
static void *sp_allocate(void *context,size_t bytes) {sp_parent *parent=context;cmeta_mutex_lock(&parent->mutex);void *storage=NULL;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    if(parent->gate){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;
    cmeta_mutex_unlock(&parent->mutex);if(nested!=NULL)parent->nested_ok=sp_nested_query(nested);return status==STL_OK?storage:NULL;}
static void sp_deallocate(void *context,void *storage,size_t bytes) {sp_parent *parent=context;cmeta_mutex_lock(&parent->mutex);
    allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t sp_allocator(sp_parent *parent) {return (hb_face_allocator_t){parent,sp_allocate,sp_deallocate};}
typedef struct sp_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_shape_plan_t *plan;hb_buffer_t *buffer;unsigned profile;hb_segment_properties_t properties;} sp_graph;
static void sp_destroy(sp_graph *graph) {hb_shape_plan_destroy(graph->plan);hb_buffer_destroy(graph->buffer);hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(sp_graph){0};}
static bool sp_create(sp_graph *graph,unsigned profile,sp_parent *face,sp_parent *font) {
    graph->profile=profile;graph->properties=(hb_segment_properties_t){HB_DIRECTION_LTR,test_script_profiles[profile].script,HB_LANGUAGE_INVALID,NULL,NULL};
    graph->source=test_script_plan_font(profile);if(graph->source==NULL)return false;
    if(face!=NULL){hb_face_allocator_t allocator=sp_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);}
    else graph->face=hb_face_create(graph->source,0u);if(graph->face==NULL || graph->face==hb_face_get_empty())return false;
    if(font!=NULL){hb_face_allocator_t allocator=sp_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);}
    else {graph->font=hb_font_create(graph->face);hb_ot_font_set_funcs(graph->font);}if(graph->font==NULL || graph->font==hb_font_get_empty())return false;
    hb_codepoint_t glyph=0u;if(!hb_font_get_nominal_glyph(graph->font,test_script_profiles[profile].text[0],&glyph) || glyph!=2u || hb_font_get_glyph_h_advance(graph->font,4u)!=512)return false;
    hb_ot_layout_table_get_lookup_count(graph->face,HB_OT_TAG_GSUB);hb_ot_layout_table_get_lookup_count(graph->face,HB_OT_TAG_GPOS);
    graph->buffer=hb_buffer_create();return graph->buffer!=hb_buffer_get_empty() && hb_font_allocation_successful(graph->font);}
static bool sp_plan(sp_graph *graph,bool cached) {const char *shapers[]={"ot",NULL};hb_shape_plan_destroy(graph->plan);
    graph->plan=cached?hb_shape_plan_create_cached(graph->face,&graph->properties,NULL,0u,shapers):hb_shape_plan_create(graph->face,&graph->properties,NULL,0u,shapers);
    return graph->plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(graph->face);}
static bool sp_validate(sp_graph *graph) {hb_tag_t tags[64];unsigned count=64u;const char *shaper=hb_shape_plan_get_shaper(graph->plan);
    return shaper!=NULL && strcmp(shaper,"ot")==0 && hb_ot_shape_plan_get_feature_tags(graph->plan,0u,&count,tags)>0u && count<=64u;}
static bool sp_shape(sp_graph *graph) {hb_buffer_clear_contents(graph->buffer);hb_buffer_set_segment_properties(graph->buffer,&graph->properties);
    const char *text=test_script_profiles[graph->profile].utf8;hb_buffer_add_utf8(graph->buffer,text,(int)strlen(text),0,(int)strlen(text));
    if(!hb_shape_plan_execute(graph->plan,graph->font,graph->buffer,NULL,0u))return false;
    unsigned count=0u;hb_glyph_info_t *info=hb_buffer_get_glyph_infos(graph->buffer,&count);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(graph->buffer,NULL);
    return hb_face_allocation_successful(graph->face) && count==1u && info[0].codepoint==4u && info[0].cluster==0u && positions[0].x_advance==512 && positions[0].y_advance==0;}
typedef struct sp_nested {unsigned profile,refusal;sp_parent *parent;} sp_nested;
static bool sp_nested_query(void *context) {sp_nested *nested=context;sp_graph graph={0};bool ok=sp_create(&graph,nested->profile,nested->parent,nested->parent);
    if(ok && nested->refusal!=0u){nested->parent->memory.fail_at=nested->parent->memory.calls+1u;nested->parent->memory.failure=nested->refusal==1u?STL_OUT_OF_MEMORY:STL_CAPACITY_EXCEEDED;}
    if(ok)ok=sp_plan(&graph,false);sp_destroy(&graph);return ok;}
typedef struct sp_worker {sp_graph *graph;hb_shape_plan_t *plan;cmeta_thread_t thread;bool success,release;} sp_worker;
static void sp_run(void *context) {sp_worker *worker=context;sp_graph *graph=worker->graph;
    if(worker->release){worker->success=sp_validate(graph);sp_destroy(graph);return;}const char *shapers[]={"ot",NULL};
    worker->plan=hb_shape_plan_create_cached(graph->face,&graph->properties,NULL,0u,shapers);worker->success=worker->plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(graph->face);}

suite("selected script-specific plan data owners") {
    static sp_parent parents[2];static sp_graph graph;static sp_worker workers[4];
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(sp_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};
        cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i){if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}hb_shape_plan_destroy(workers[i].plan);workers[i].plan=NULL;}
        sp_destroy(&graph);for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    for(unsigned profile=0u;profile<TEST_SCRIPT_PROFILES;++profile){
    for(unsigned cached=0u;cached<2u;++cached){
    it("shapes actual script codepoints and reuses warm owned data profile=%u cached=%u",profile,cached) {
        check_true(sp_create(&graph,profile,&parents[0],&parents[1]));check_true(sp_plan(&graph,cached!=0u));check_true(sp_validate(&graph));check_true(sp_shape(&graph));
        size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;for(unsigned i=0u;i<16u;++i)check_true(sp_shape(&graph));
        check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);
        if(cached!=0u){workers[0].plan=hb_shape_plan_reference(graph.plan);check_true(sp_plan(&graph,true));check_equal((void *)graph.plan,(void *)workers[0].plan);check_equal(parents[0].memory.calls,calls);}
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops each script or nested child construction refusal profile=%u cached=%u capacity=%u",profile,cached,capacity) {
        check_true(sp_create(&graph,profile,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;check_true(sp_plan(&graph,cached!=0u));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)8u);sp_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(sp_create(&graph,profile,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;info("script request %zu of %zu at %zu",point,requests,parents[0].memory.fail_at);
            check_false(sp_plan(&graph,cached!=0u));check_equal((void *)graph.plan,(void *)hb_shape_plan_get_empty());check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            size_t calls=parents[0].memory.calls;check_false(sp_plan(&graph,true));check_equal(parents[0].memory.calls,calls);sp_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);
        }
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("accounts exact script construction peak and rejects one byte less profile=%u cached=%u short=%u",profile,cached,short_limit) {
        check_true(sp_create(&graph,profile,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(sp_plan(&graph,cached!=0u));size_t peak=parents[0].memory.peak;sp_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(sp_create(&graph,profile,&parents[0],&parents[1]));
        parents[0].memory.peak=parents[0].memory.used;parents[0].memory.limit=peak-short_limit;check_equal(sp_plan(&graph,cached!=0u),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }
    it("retains script payloads after original Face Font and source retire profile=%u",profile) {
        check_true(sp_create(&graph,profile,&parents[0],&parents[1]));check_true(sp_plan(&graph,true));hb_font_destroy(graph.font);graph.font=NULL;hb_face_destroy(graph.face);graph.face=NULL;hb_blob_destroy(graph.source);graph.source=NULL;
        check_true(sp_validate(&graph));check_greater(parents[0].memory.used,(size_t)0u);hb_shape_plan_destroy(graph.plan);graph.plan=NULL;check_equal(parents[0].memory.used,(size_t)0u);
    }
    for(unsigned scenario=0u;scenario<4u;++scenario){
    it("shapes script text with terminal feature toggles and trailing grid spaces profile=%u scenario=%u",profile,scenario) {
        check_true(sp_create(&graph,profile,&parents[0],&parents[1]));hb_buffer_clear_contents(graph.buffer);hb_buffer_set_direction(graph.buffer,HB_DIRECTION_LTR);
        const char *text=test_script_profiles[profile].utf8;hb_buffer_add_utf8(graph.buffer,text,(int)strlen(text),0,(int)strlen(text));if((scenario&2u)!=0u)for(unsigned i=0u;i<6u;++i)hb_buffer_add(graph.buffer,32u,(unsigned)strlen(text)+i);
        hb_buffer_guess_segment_properties(graph.buffer);check_equal(hb_buffer_get_script(graph.buffer),test_script_profiles[profile].script);
        const hb_feature_t features[]={{HB_TAG('l','i','g','a'),1u,0u,UINT_MAX},{HB_TAG('c','a','l','t'),1u,0u,UINT_MAX},{HB_TAG('k','e','r','n'),0u,0u,UINT_MAX}};
        const char *shapers[]={"ot",NULL};check_true(hb_shape_full(graph.font,graph.buffer,(scenario&1u)!=0u?features:NULL,(scenario&1u)!=0u?3u:0u,shapers));unsigned count=0u;hb_glyph_info_t *info=hb_buffer_get_glyph_infos(graph.buffer,&count);unsigned ink=0u;
        for(unsigned i=0u;i<count;++i)if(info[i].codepoint!=1u){info("script row glyph %u cluster %u",info[i].codepoint,info[i].cluster);check_equal(info[i].codepoint,4u);++ink;}
        check_equal(ink,1u);
    }
    }
    for(unsigned refusal=0u;refusal<3u;++refusal){
    it("isolates an actual nested script owner and its error profile=%u refusal=%u",profile,refusal) {
        check_true(sp_create(&graph,profile,&parents[0],&parents[1]));static sp_nested nested;nested=(sp_nested){profile,refusal,&parents[1]};parents[0].nested=&nested;size_t retained=parents[1].memory.used;
        check_true(sp_plan(&graph,false));check_true(sp_validate(&graph));check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);check_equal(parents[1].memory.used,retained);
    }
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("releases racing script candidates and fences published failure profile=%u refusal=%u",profile,refusal) {
        check_true(sp_create(&graph,profile,&parents[0],&parents[1]));parents[0].gate=true;if(refusal!=0u)parents[0].memory.fail_at=parents[0].memory.calls+1u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(sp_worker){.graph=&graph};check_equal(cmeta_thread_create(&workers[i].thread,sp_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);if(refusal==0u)check_true(workers[i].success);}
        check_equal(parents[0].entered,4u);check_equal(hb_face_allocation_successful(graph.face)!=0,refusal==0u);if(refusal==0u)for(unsigned i=1u;i<4u;++i)check_equal((void *)workers[i].plan,(void *)workers[0].plan);
        size_t calls=parents[0].memory.calls;check_equal(sp_plan(&graph,true),refusal==0u);check_equal(parents[0].memory.calls,calls);
    }
    }
    it("releases final script data on another thread after Face retirement profile=%u",profile) {
        check_true(sp_create(&graph,profile,&parents[0],&parents[1]));check_true(sp_plan(&graph,false));hb_font_destroy(graph.font);graph.font=NULL;hb_face_destroy(graph.face);graph.face=NULL;
        workers[0]=(sp_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,sp_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);
        check_true(workers[0].success);check_equal(parents[0].memory.used,(size_t)0u);
    }
    it("keeps independent standard script construction and release profile=%u",profile) {
        check_true(sp_create(&graph,profile,NULL,NULL));check_true(sp_plan(&graph,false));check_true(sp_shape(&graph));check_equal(parents[0].memory.calls,(size_t)0u);
    }
    }
}
