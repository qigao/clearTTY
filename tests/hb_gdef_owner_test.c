#define ALLOCATION_TEST_BLOCKS 1024
#include "gdef_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

typedef struct gd_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_shape_plan_t *plan;hb_buffer_t *buffer;unsigned profile,sets;bool rtl;} gd_graph;
typedef struct gd_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool measure,gate,refuse;size_t max_request,gate_bytes;unsigned entered;void *nested;bool nested_entered,nested_ok;} gd_parent;
static bool gd_nested_query(void *context);
static void *gd_allocate(void *context,size_t bytes) {gd_parent *parent=context;void *storage=NULL;cmeta_mutex_lock(&parent->mutex);
    if(parent->gate && bytes==parent->gate_bytes && parent->entered==0u && parent->refuse)parent->memory.fail_at=parent->memory.calls+1u;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);if(parent->measure && bytes>parent->max_request)parent->max_request=bytes;
    if(parent->gate && bytes==parent->gate_bytes){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;cmeta_mutex_unlock(&parent->mutex);if(nested!=NULL)parent->nested_ok=gd_nested_query(nested);return status==STL_OK?storage:NULL;}
static void gd_deallocate(void *context,void *storage,size_t bytes) {gd_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t gd_allocator(gd_parent *parent) {return (hb_face_allocator_t){parent,gd_allocate,gd_deallocate};}
static void gd_destroy(gd_graph *graph) {hb_buffer_destroy(graph->buffer);hb_shape_plan_destroy(graph->plan);hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(gd_graph){0};}
static hb_shape_plan_t *gd_new_plan(gd_graph *graph,bool cached) {hb_segment_properties_t properties={graph->rtl?HB_DIRECTION_RTL:HB_DIRECTION_LTR,HB_SCRIPT_LATIN,HB_LANGUAGE_INVALID,NULL,NULL};const char *shapers[]={"ot",NULL};return cached?hb_shape_plan_create_cached(graph->face,&properties,NULL,0u,shapers):hb_shape_plan_create(graph->face,&properties,NULL,0u,shapers);}
static bool gd_plan(gd_graph *graph,bool cached) {hb_shape_plan_destroy(graph->plan);graph->plan=gd_new_plan(graph,cached);return graph->plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(graph->face);}
static bool gd_create(gd_graph *graph,unsigned profile,unsigned sets,bool rtl,gd_parent *face,gd_parent *font) {
    graph->profile=profile;graph->sets=sets;graph->rtl=rtl;graph->source=test_gdef_owner_font(profile,sets);if(graph->source==NULL)return false;
    if(face!=NULL){hb_face_allocator_t allocator=gd_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);}else graph->face=hb_face_create(graph->source,0u);if(graph->face==NULL || graph->face==hb_face_get_empty())return false;
    if(font!=NULL){hb_face_allocator_t allocator=gd_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);}else {graph->font=hb_font_create(graph->face);hb_ot_font_set_funcs(graph->font);}if(graph->font==NULL || graph->font==hb_font_get_empty())return false;
    hb_codepoint_t glyph=0u;if(!hb_font_get_nominal_glyph(graph->font,'A',&glyph) || glyph!=2u || hb_font_get_glyph_h_advance(graph->font,2u)!=512)return false;graph->buffer=hb_buffer_create();return graph->buffer!=hb_buffer_get_empty() && hb_font_allocation_successful(graph->font);
}
static bool gd_metadata(gd_graph *graph) {return hb_ot_layout_get_glyph_class(graph->face,2u)==HB_OT_LAYOUT_GLYPH_CLASS_BASE_GLYPH && hb_ot_layout_get_glyph_class(graph->face,4u)==HB_OT_LAYOUT_GLYPH_CLASS_LIGATURE && hb_ot_layout_get_glyph_class(graph->face,5u)==HB_OT_LAYOUT_GLYPH_CLASS_MARK && hb_face_allocation_successful(graph->face);}
static bool gd_shape(gd_graph *graph,hb_shape_plan_t *plan,hb_buffer_t *buffer) {
    hb_segment_properties_t properties={graph->rtl?HB_DIRECTION_RTL:HB_DIRECTION_LTR,HB_SCRIPT_LATIN,HB_LANGUAGE_INVALID,NULL,NULL};hb_buffer_clear_contents(buffer);hb_buffer_set_segment_properties(buffer,&properties);
    /* Latin's native-direction pass reverses grapheme groups for an RTL input.
     * Supply the reversed groups there to preserve the authored mark barrier. */
    hb_buffer_add_utf8(buffer,graph->rtl?"AA\xcc\x81":"A\xcc\x81" "A",4,0,4);
    if(!hb_shape_plan_execute(plan,graph->font,buffer,NULL,0u) || !hb_font_allocation_successful(graph->font))return false;
    unsigned count=0u;hb_glyph_info_t *glyphs=hb_buffer_get_glyph_infos(buffer,&count);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(buffer,NULL);bool included=graph->sets!=0u && graph->profile!=TEST_GDEF_EXCLUDED;
    if(count!=(included?3u:2u))return false;const unsigned expected[]={included?2u:4u,5u,2u};
    /* Ligature-component placement uses the original plan direction even after
     * Latin's native-LTR pass: RTL chooses the mirrored component. */
    for(unsigned i=0u;i<count;++i){unsigned cluster=included?(i==2u?(graph->rtl?0u:3u):(graph->rtl?1u:0u)):0u;if(glyphs[i].codepoint!=expected[i] || glyphs[i].cluster!=cluster || positions[i].x_advance!=(i==1u?0:512) || positions[i].y_advance!=0 || positions[i].x_offset!=(i==1u?(included?-512:graph->rtl?-384:-640):0) || positions[i].y_offset!=(i==1u?832:0))return false;}
    return true;
}
enum {GD_METADATA,GD_PLAN,GD_APPLY,GD_PHASES};
static bool gd_query(gd_graph *graph,unsigned phase) {return phase==GD_METADATA?gd_metadata(graph):phase==GD_PLAN?gd_plan(graph,true):gd_shape(graph,graph->plan,graph->buffer);}
static bool gd_prepare(gd_graph *graph,unsigned profile,unsigned phase,gd_parent *face,gd_parent *font) {return gd_create(graph,profile,65u,false,face,font) && (phase!=GD_APPLY || gd_plan(graph,true));}
typedef struct gd_nested {unsigned profile,refusal;gd_parent *parent;} gd_nested;
static bool gd_nested_query(void *context) {gd_nested *nested=context;gd_graph graph={0};bool ok=gd_create(&graph,nested->profile,9u,false,nested->parent,nested->parent);if(ok && nested->refusal!=0u){nested->parent->memory.fail_at=nested->parent->memory.calls+1u;nested->parent->memory.failure=nested->refusal==1u?STL_OUT_OF_MEMORY:STL_CAPACITY_EXCEEDED;}if(ok)ok=gd_metadata(&graph);gd_destroy(&graph);return ok;}
typedef struct gd_worker {gd_graph *graph;cmeta_thread_t thread;bool release,success;} gd_worker;
static void gd_run(void *context) {gd_worker *worker=context;if(worker->release){gd_destroy(worker->graph);worker->success=true;}else worker->success=gd_metadata(worker->graph);}

suite("selected GDEF mark-set digest owners") {
    static gd_graph graph;static gd_parent parents[2];static gd_worker workers[4];const unsigned counts[]={0u,1u,9u,65u};
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(gd_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i)if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}gd_destroy(&graph);
        for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    for(unsigned profile=0u;profile<TEST_GDEF_PROFILES;++profile){for(unsigned ci=0u;ci<4u;++ci){for(unsigned rtl=0u;rtl<2u;++rtl){
    it("preserves glyph classes and exact mark-filtered ligatures with cold and warm digests profile=%u count=%u rtl=%u",profile,counts[ci],rtl) {
        check_true(gd_create(&graph,profile,counts[ci],rtl!=0u,&parents[0],&parents[1]));check_true(gd_metadata(&graph));check_true(gd_plan(&graph,ci%2u==0u));bool shaped=gd_shape(&graph,graph.plan,graph.buffer);
        if(!shaped){unsigned n=0u;hb_glyph_info_t *g=hb_buffer_get_glyph_infos(graph.buffer,&n);hb_glyph_position_t *p=hb_buffer_get_glyph_positions(graph.buffer,NULL);for(unsigned i=0u;i<n;++i)info("glyph%u=%u cluster%u advance%d offset%d/%d",i,g[i].codepoint,g[i].cluster,p[i].x_advance,p[i].x_offset,p[i].y_offset);}check_true(shaped);size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;
        check_true(gd_shape(&graph,graph.plan,graph.buffer));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);check_equal(hb_ot_layout_get_glyph_class(graph.face,258u),HB_OT_LAYOUT_GLYPH_CLASS_UNCLASSIFIED);check_true(gd_metadata(&graph));
    }
    }}
    for(unsigned phase=0u;phase<GD_PHASES;++phase){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops every digest table plan and apply refusal before further admission profile=%u phase=%u capacity=%u",profile,phase,capacity) {
        check_true(gd_prepare(&graph,profile,phase,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;check_true(gd_query(&graph,phase));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)0u);gd_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(gd_prepare(&graph,profile,phase,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;
            info("GDEF profile=%u phase=%u point=%zu/%zu",profile,phase,point,requests);check_false(gd_query(&graph,phase));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_false(gd_query(&graph,phase));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);gd_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);}
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges exact digest and downstream metadata peaks profile=%u phase=%u short=%u",profile,phase,short_limit) {
        check_true(gd_prepare(&graph,profile,phase,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(gd_query(&graph,phase));size_t peak=parents[0].memory.peak;gd_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(gd_prepare(&graph,profile,phase,&parents[0],&parents[1]));parents[0].memory.limit=peak-short_limit;parents[0].memory.peak=parents[0].memory.used;check_equal(gd_query(&graph,phase),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }
    for(unsigned refusal=0u;refusal<3u;++refusal){
    it("isolates nested GDEF owners and their errors profile=%u refusal=%u",profile,refusal) {check_true(gd_create(&graph,profile,65u,false,&parents[0],&parents[1]));static gd_nested nested;nested=(gd_nested){profile,refusal,&parents[1]};parents[0].nested=&nested;size_t retained=parents[1].memory.used;check_true(gd_metadata(&graph));check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);check_equal(parents[1].memory.used,retained);}
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("releases four actual digest-vector candidates and their partial failures profile=%u refusal=%u",profile,refusal) {check_true(gd_create(&graph,profile,65u,false,&parents[0],&parents[1]));parents[0].measure=true;check_true(gd_metadata(&graph));size_t candidate=parents[0].max_request,retained=parents[0].memory.used;check_greater(candidate,(size_t)1024u);gd_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(gd_create(&graph,profile,65u,false,&parents[0],&parents[1]));parents[0].measure=false;parents[0].gate_bytes=candidate;parents[0].gate=true;parents[0].refuse=refusal!=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(gd_worker){.graph=&graph};check_equal(cmeta_thread_create(&workers[i].thread,gd_run,&workers[i]),SALTS_OK);}for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);if(refusal==0u)check_true(workers[i].success);}check_equal(parents[0].entered,4u);check_equal(hb_face_allocation_successful(graph.face)!=0,refusal==0u);if(refusal==0u)check_equal(parents[0].memory.used,retained);size_t calls=parents[0].memory.calls;check_equal(gd_metadata(&graph),refusal==0u);check_equal(parents[0].memory.calls,calls);
    }
    }
    for(unsigned thread=0u;thread<2u;++thread){
    it("retains digest data after primary handles retire and frees off-thread profile=%u thread=%u",profile,thread) {check_true(gd_prepare(&graph,profile,GD_APPLY,&parents[0],&parents[1]));check_true(gd_query(&graph,GD_APPLY));hb_blob_destroy(graph.source);graph.source=NULL;hb_face_destroy(graph.face);graph.face=NULL;
        if(thread!=0u){workers[0]=(gd_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,gd_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);}else gd_destroy(&graph);}
    }
    it("keeps standard independent GDEF storage and filtering behavior profile=%u",profile) {check_true(gd_create(&graph,profile,9u,false,NULL,NULL));check_true(gd_metadata(&graph));check_true(gd_plan(&graph,false));check_true(gd_shape(&graph,graph.plan,graph.buffer));check_equal(parents[0].memory.calls,(size_t)0u);}
    }
}
