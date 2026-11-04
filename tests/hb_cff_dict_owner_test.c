#define ALLOCATION_TEST_BLOCKS 2048
#include "cff_dict_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

typedef struct cd_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_shape_plan_t *plan;hb_buffer_t *buffer;} cd_graph;
typedef struct cd_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool measure,gate;size_t max_request,gate_bytes;unsigned entered;void *nested;bool nested_entered,nested_ok;} cd_parent;
static bool cd_nested_query(void *context);
static void *cd_allocate(void *context,size_t bytes) {
    cd_parent *parent=context;void *storage=NULL;cmeta_mutex_lock(&parent->mutex);
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    if(parent->measure && bytes>parent->max_request)parent->max_request=bytes;
    if(parent->gate && bytes==parent->gate_bytes){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;
    cmeta_mutex_unlock(&parent->mutex);if(nested!=NULL)parent->nested_ok=cd_nested_query(nested);return status==STL_OK?storage:NULL;
}
static void cd_deallocate(void *context,void *storage,size_t bytes) {cd_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t cd_allocator(cd_parent *parent) {return (hb_face_allocator_t){parent,cd_allocate,cd_deallocate};}
static void cd_destroy(cd_graph *graph) {hb_buffer_destroy(graph->buffer);hb_shape_plan_destroy(graph->plan);hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(cd_graph){0};}
static bool cd_create(cd_graph *graph,unsigned profile,unsigned dictionaries,unsigned ops,cd_parent *face,cd_parent *font) {
    graph->source=test_cff_dict_owner_font(profile,dictionaries,ops);if(graph->source==NULL)return false;
    if(face!=NULL){hb_face_allocator_t allocator=cd_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);}else graph->face=hb_face_create(graph->source,0u);
    if(graph->face==NULL || graph->face==hb_face_get_empty())return false;
    if(font!=NULL){hb_face_allocator_t allocator=cd_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);}else {graph->font=hb_font_create(graph->face);hb_ot_font_set_funcs(graph->font);}
    if(graph->font==NULL || graph->font==hb_font_get_empty())return false;
    hb_codepoint_t glyph=0u;return hb_font_get_nominal_glyph(graph->font,'A',&glyph) && glyph==2u && hb_font_get_glyph_h_advance(graph->font,2u)==512 && hb_font_allocation_successful(graph->font);
}
static bool cd_query(cd_graph *graph) {
    hb_glyph_extents_t box={0};bool ok=hb_font_get_glyph_extents(graph->font,2u,&box)!=0;
    if(ok && (box.x_bearing!=64 || box.y_bearing!=512 || box.width!=256 || box.height!=-512)){info("CFF actual extent=%d/%d/%d/%d",box.x_bearing,box.y_bearing,box.width,box.height);return false;}
    return ok && hb_font_allocation_successful(graph->font);
}
typedef struct cd_nested {unsigned profile,refusal;cd_parent *parent;} cd_nested;
static bool cd_nested_query(void *context) {cd_nested *nested=context;cd_graph graph={0};bool ok=cd_create(&graph,nested->profile,nested->profile==TEST_CFF_NAME?1u:9u,40u,nested->parent,nested->parent);
    if(ok && nested->refusal!=0u){nested->parent->memory.fail_at=nested->parent->memory.calls+1u;nested->parent->memory.failure=nested->refusal==1u?STL_OUT_OF_MEMORY:STL_CAPACITY_EXCEEDED;}
    if(ok)ok=cd_query(&graph);cd_destroy(&graph);return ok;}
typedef struct cd_worker {cd_graph *graph;cmeta_thread_t thread;bool release,success;} cd_worker;
static void cd_run(void *context) {cd_worker *worker=context;if(worker->release){cd_destroy(worker->graph);worker->success=true;}else {worker->success=true;for(unsigned i=0u;i<8u && worker->success;++i)worker->success=cd_query(worker->graph);}}

suite("selected CFF dictionary array and operation-list owners") {
    static cd_graph graph;static cd_parent parents[2];static cd_worker workers[4];const unsigned counts[]={1u,9u,65u},operations[]={0u,1u,40u};
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(cd_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i)if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
        cd_destroy(&graph);for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    for(unsigned profile=0u;profile<TEST_CFF_PROFILES;++profile){
    for(unsigned ci=0u;ci<(profile==TEST_CFF_NAME?1u:3u);++ci){for(unsigned oi=0u;oi<3u;++oi){
    it("uses actual CFF outlines with exact boxes and retained warm storage profile=%u count=%u ops=%u",profile,counts[ci],operations[oi]) {
        check_true(cd_create(&graph,profile,counts[ci],operations[oi],&parents[0],&parents[1]));size_t before=parents[0].memory.used;
        check_true(cd_query(&graph));check_greater(parents[0].memory.used,before);size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;
        check_true(cd_query(&graph));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);
    }
    }}
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("preserves exact native OT combining mark placement with actual CFF extents profile=%u rtl=%u",profile,capacity) {
        check_true(cd_create(&graph,profile,profile==TEST_CFF_NAME?1u:9u,40u,&parents[0],&parents[1]));
        hb_segment_properties_t properties={capacity!=0u?HB_DIRECTION_RTL:HB_DIRECTION_LTR,HB_SCRIPT_LATIN,HB_LANGUAGE_INVALID,NULL,NULL};const char *shapers[]={"ot",NULL};
        graph.plan=hb_shape_plan_create_cached(graph.face,&properties,NULL,0u,shapers);check_true(graph.plan!=hb_shape_plan_get_empty());graph.buffer=hb_buffer_create();check_true(graph.buffer!=hb_buffer_get_empty());
        hb_buffer_set_segment_properties(graph.buffer,&properties);hb_buffer_add_utf8(graph.buffer,"A\xcc\x81",3,0,3);check_true(hb_shape_plan_execute(graph.plan,graph.font,graph.buffer,NULL,0u));check_true(hb_font_allocation_successful(graph.font));
        unsigned count=0u;hb_glyph_info_t *glyphs=hb_buffer_get_glyph_infos(graph.buffer,&count);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(graph.buffer,NULL);check_equal(count,2u);
        /* Latin is shaped in its native LTR direction; reverse_graphemes keeps
         * the base+mark together even when the caller requests RTL. */
        unsigned base=0u,mark=1u;check_equal(glyphs[base].codepoint,2u);check_equal(glyphs[mark].codepoint,5u);check_equal(glyphs[base].cluster,0u);check_equal(glyphs[mark].cluster,0u);
        check_equal(positions[base].x_advance,512);check_equal(positions[mark].x_advance,0);check_equal(positions[base].x_offset,0);check_equal(positions[base].y_offset,0);
        /* Horizontal positioning uses the512 advance, then subtracts it in LTR.
         * Above marks use base top512 + (1024/16) gap; mark bottom is zero. */
        check_equal(positions[mark].x_offset,-320);check_equal(positions[mark].y_offset,576);
    }
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops every cold dictionary and nested operation refusal profile=%u capacity=%u",profile,capacity) {
        unsigned count=profile==TEST_CFF_NAME?1u:9u;check_true(cd_create(&graph,profile,count,40u,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;check_true(cd_query(&graph));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)0u);cd_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(cd_create(&graph,profile,count,40u,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;
            info("CFF profile=%u request=%zu/%zu",profile,point,requests);check_false(cd_query(&graph));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_false(cd_query(&graph));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);
            cd_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);check_equal(parents[0].memory.live,(size_t)0u);
        }
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("fences every dictionary refusal in native CFF drawing profile=%u capacity=%u",profile,short_limit) {
        unsigned count=profile==TEST_CFF_NAME?1u:9u;check_true(cd_create(&graph,profile,count,40u,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;
        check_true(hb_font_draw_glyph_or_fail(graph.font,2u,hb_draw_funcs_get_empty(),NULL));check_true(hb_font_allocation_successful(graph.font));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)0u);cd_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=short_limit!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(cd_create(&graph,profile,count,40u,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;
            check_false(hb_font_draw_glyph_or_fail(graph.font,2u,hb_draw_funcs_get_empty(),NULL));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            size_t calls=parents[0].memory.calls;check_false(hb_font_draw_glyph_or_fail(graph.font,2u,hb_draw_funcs_get_empty(),NULL));check_equal(parents[0].memory.calls,calls);cd_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);
        }
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges original dictionary replacement peaks profile=%u short=%u",profile,short_limit) {
        unsigned count=profile==TEST_CFF_NAME?1u:9u;check_true(cd_create(&graph,profile,count,40u,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(cd_query(&graph));size_t peak=parents[0].memory.peak;cd_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(cd_create(&graph,profile,count,40u,&parents[0],&parents[1]));
        check_greater(peak,parents[0].memory.used);parents[0].memory.limit=peak-short_limit;parents[0].memory.peak=parents[0].memory.used;check_equal(cd_query(&graph),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    for(unsigned refusal=0u;refusal<3u;++refusal){
    it("isolates a real nested CFF owner and refusal profile=%u refusal=%u",profile,refusal) {
        check_true(cd_create(&graph,profile,profile==TEST_CFF_NAME?1u:9u,40u,&parents[0],&parents[1]));static cd_nested nested;nested=(cd_nested){profile,refusal,&parents[1]};parents[0].nested=&nested;size_t retained=parents[1].memory.used;
        check_true(cd_query(&graph));check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);check_equal(parents[1].memory.used,retained);
    }
    }
    it("releases four simultaneous dictionary candidates through their Face profile=%u",profile) {
        unsigned count=profile==TEST_CFF_NAME?1u:9u;check_true(cd_create(&graph,profile,count,40u,&parents[0],&parents[1]));parents[0].measure=true;check_true(cd_query(&graph));size_t candidate=parents[0].max_request,retained=parents[0].memory.used;cd_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(cd_create(&graph,profile,count,40u,&parents[0],&parents[1]));parents[0].measure=false;parents[0].gate_bytes=candidate;parents[0].gate=true;
        for(unsigned i=0u;i<4u;++i){workers[i]=(cd_worker){.graph=&graph};check_equal(cmeta_thread_create(&workers[i].thread,cd_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);check_true(workers[i].success);}check_equal(parents[0].entered,4u);check_equal(parents[0].memory.used,retained);
    }
    for(unsigned thread=0u;thread<2u;++thread){
    it("retains dictionary owner after original handles retire and releases off-thread profile=%u thread=%u",profile,thread) {
        check_true(cd_create(&graph,profile,profile==TEST_CFF_NAME?1u:9u,40u,&parents[0],&parents[1]));check_true(cd_query(&graph));hb_face_destroy(graph.face);graph.face=NULL;hb_blob_destroy(graph.source);graph.source=NULL;
        check_greater(parents[0].memory.used,(size_t)0u);check_true(cd_query(&graph));if(thread!=0u){workers[0]=(cd_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,cd_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);}else cd_destroy(&graph);
    }
    }
    it("preserves standard independent CFF extent ownership profile=%u",profile) {check_true(cd_create(&graph,profile,profile==TEST_CFF_NAME?1u:9u,40u,NULL,NULL));check_true(cd_query(&graph));check_equal(parents[0].memory.calls,(size_t)0u);}
    }
}
