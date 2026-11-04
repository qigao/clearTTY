#define ALLOCATION_TEST_BLOCKS 1024
#include "cmap_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

typedef struct cm_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;unsigned profile;} cm_graph;
typedef struct cm_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool measure,gate,refuse;size_t max_request,gate_bytes;unsigned entered;void *nested;bool nested_entered,nested_ok;} cm_parent;
static bool cm_nested_query(void *context);
static void *cm_allocate(void *context,size_t bytes) {cm_parent *parent=context;void *storage=NULL;cmeta_mutex_lock(&parent->mutex);
    if(parent->gate && bytes==parent->gate_bytes && parent->entered==0u && parent->refuse)parent->memory.fail_at=parent->memory.calls+1u;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);if(parent->measure && bytes>parent->max_request)parent->max_request=bytes;
    if(parent->gate && bytes==parent->gate_bytes){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;cmeta_mutex_unlock(&parent->mutex);
    if(nested!=NULL)parent->nested_ok=cm_nested_query(nested);return status==STL_OK?storage:NULL;}
static void cm_deallocate(void *context,void *storage,size_t bytes) {cm_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t cm_allocator(cm_parent *parent) {return (hb_face_allocator_t){parent,cm_allocate,cm_deallocate};}
static void cm_destroy(cm_graph *graph) {hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(cm_graph){0};}
static bool cm_create(cm_graph *graph,unsigned profile,cm_parent *face,cm_parent *font) {
    graph->profile=profile;graph->source=test_cmap_owner_font(profile);if(graph->source==NULL)return false;
    if(face!=NULL){hb_face_allocator_t allocator=cm_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);}else graph->face=hb_face_create(graph->source,0u);
    if(graph->face==NULL || graph->face==hb_face_get_empty())return false;
    if(font!=NULL){hb_face_allocator_t allocator=cm_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);}else {graph->font=hb_font_create(graph->face);hb_ot_font_set_funcs(graph->font);}
    return graph->font!=NULL && graph->font!=hb_font_get_empty() && hb_font_allocation_successful(graph->font);
}
enum {CM_SCALAR,CM_BATCH,CM_DEFAULT_UVS,CM_EXPLICIT_UVS,CM_OPERATIONS};
static bool cm_query(cm_graph *graph,unsigned operation) {
    bool ok=false;hb_codepoint_t glyph=0u;
    if(operation==CM_SCALAR)ok=hb_font_get_nominal_glyph(graph->font,'A',&glyph) && glyph==2u;
    else if(operation==CM_BATCH){const hb_codepoint_t input[]={65u,0xaaaaaaaau,77u,0xbbbbbbbbu};hb_codepoint_t output[]={0u,0xccccccccu,0u,0xddddddddu};
        ok=hb_font_get_nominal_glyphs(graph->font,2u,input,2u*sizeof(input[0]),output,2u*sizeof(output[0]))==2u && output[0]==2u && output[2]==3u && output[1]==0xccccccccu && output[3]==0xddddddddu;}
    else ok=hb_font_get_variation_glyph(graph->font,operation==CM_DEFAULT_UVS?'A':'M',0xfe0fu,&glyph) && glyph==(operation==CM_DEFAULT_UVS?2u:4u);
    return ok && hb_font_allocation_successful(graph->font);
}
typedef struct cm_nested {unsigned profile,refusal;cm_parent *parent;} cm_nested;
static bool cm_nested_query(void *context) {cm_nested *nested=context;cm_graph graph={0};bool ok=cm_create(&graph,nested->profile,nested->parent,nested->parent);
    if(ok && nested->refusal!=0u){nested->parent->memory.fail_at=nested->parent->memory.calls+1u;nested->parent->memory.failure=nested->refusal==1u?STL_OUT_OF_MEMORY:STL_CAPACITY_EXCEEDED;}
    if(ok)ok=cm_query(&graph,CM_SCALAR);cm_destroy(&graph);return ok;}
typedef struct cm_worker {cm_graph *graph;cmeta_thread_t thread;bool release,success;} cm_worker;
static void cm_run(void *context) {cm_worker *worker=context;if(worker->release){cm_destroy(worker->graph);worker->success=true;}else {worker->success=true;for(unsigned i=0u;i<16u && worker->success;++i)for(unsigned operation=0u;operation<CM_OPERATIONS && worker->success;++operation)worker->success=cm_query(worker->graph,operation);}}

suite("selected native cmap lookup cache ownership") {
    static cm_graph graph;static cm_parent parents[2];static cm_worker workers[4];
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(cm_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i)if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}cm_destroy(&graph);
        for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    for(unsigned profile=0u;profile<TEST_CMAP_PROFILES;++profile){for(unsigned operation=0u;operation<CM_OPERATIONS;++operation){
    it("preserves exact scalar batch and variation mappings with warm cache profile=%u operation=%u",profile,operation) {
        check_true(cm_create(&graph,profile,&parents[0],&parents[1]));size_t before=parents[0].memory.used,font_calls=parents[1].memory.calls;parents[0].measure=true;
        check_true(cm_query(&graph,operation));check_greater(parents[0].memory.used,before);check_greater(parents[0].max_request,(size_t)1024u);check_equal(parents[1].memory.calls,font_calls);size_t calls=parents[0].memory.calls;check_true(cm_query(&graph,operation));check_equal(parents[0].memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops each cold table accelerator and lookup-cache refusal profile=%u operation=%u capacity=%u",profile,operation,capacity) {
        check_true(cm_create(&graph,profile,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;check_true(cm_query(&graph,operation));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)0u);cm_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(cm_create(&graph,profile,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;check_false(cm_query(&graph,operation));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;for(unsigned retry=0u;retry<CM_OPERATIONS;++retry)check_false(cm_query(&graph,retry));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);cm_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);
        }
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges exact complete lookup-cache peaks profile=%u operation=%u short=%u",profile,operation,short_limit) {
        check_true(cm_create(&graph,profile,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(cm_query(&graph,operation));size_t peak=parents[0].memory.peak;cm_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(cm_create(&graph,profile,&parents[0],&parents[1]));parents[0].memory.limit=peak-short_limit;parents[0].memory.peak=parents[0].memory.used;
        check_equal(cm_query(&graph,operation),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }
    it("preserves healthy misses Unicode ranges and colliding cache keys profile=%u",profile) {
        check_true(cm_create(&graph,profile,&parents[0],&parents[1]));check_true(cm_query(&graph,CM_SCALAR));size_t calls=parents[0].memory.calls;hb_codepoint_t glyph=0u;
        if(profile==TEST_CMAP_4 || profile==TEST_CMAP_12)for(unsigned i=0u;i<16u;++i){check_true(hb_font_get_nominal_glyph(graph.font,0x141u,&glyph));check_equal(glyph,4u);check_true(hb_font_get_nominal_glyph(graph.font,'A',&glyph));check_equal(glyph,2u);}
        check_equal(hb_font_get_nominal_glyph(graph.font,0x1f600u,&glyph)!=0,profile==TEST_CMAP_12);if(profile==TEST_CMAP_12)check_equal(glyph,2u);
        check_equal(hb_font_get_nominal_glyph(graph.font,0xe9u,&glyph)!=0,profile==TEST_CMAP_MACROMAN);if(profile==TEST_CMAP_MACROMAN)check_equal(glyph,2u);
        check_false(hb_font_get_nominal_glyph(graph.font,0x10ffffu,&glyph));check_false(hb_font_get_variation_glyph(graph.font,'A',0xfe0eu,&glyph));check_true(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,calls);
    }
    for(unsigned refusal=0u;refusal<3u;++refusal){
    it("isolates a nested lookup owner and its failure profile=%u refusal=%u",profile,refusal) {check_true(cm_create(&graph,profile,&parents[0],&parents[1]));static cm_nested nested;nested=(cm_nested){profile,refusal,&parents[1]};parents[0].nested=&nested;size_t retained=parents[1].memory.used;
        check_true(cm_query(&graph,CM_SCALAR));check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);check_equal(parents[1].memory.used,retained);}
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("releases four forced lookup cache candidates and partial refusals profile=%u refusal=%u",profile,refusal) {
        check_true(cm_create(&graph,profile,&parents[0],&parents[1]));parents[0].measure=true;check_true(cm_query(&graph,CM_SCALAR));size_t candidate=parents[0].max_request,retained=parents[0].memory.used;check_greater(candidate,(size_t)1024u);cm_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(cm_create(&graph,profile,&parents[0],&parents[1]));parents[0].measure=false;parents[0].gate_bytes=candidate;parents[0].gate=true;parents[0].refuse=refusal!=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(cm_worker){.graph=&graph};check_equal(cmeta_thread_create(&workers[i].thread,cm_run,&workers[i]),SALTS_OK);}for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);if(refusal==0u)check_true(workers[i].success);}
        check_equal(parents[0].entered,4u);check_equal(hb_face_allocation_successful(graph.face)!=0,refusal==0u);if(refusal==0u)check_equal(parents[0].memory.used,retained);size_t calls=parents[0].memory.calls;check_equal(cm_query(&graph,CM_EXPLICIT_UVS),refusal==0u);check_equal(parents[0].memory.calls,calls);
    }
    }
    for(unsigned thread=0u;thread<2u;++thread){
    it("retains lookup cache after handles retire and releases off-thread profile=%u thread=%u",profile,thread) {check_true(cm_create(&graph,profile,&parents[0],&parents[1]));check_true(cm_query(&graph,CM_SCALAR));hb_face_destroy(graph.face);graph.face=NULL;hb_blob_destroy(graph.source);graph.source=NULL;check_true(cm_query(&graph,CM_EXPLICIT_UVS));
        if(thread!=0u){workers[0]=(cm_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,cm_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);}else cm_destroy(&graph);}
    }
    it("preserves standard independent lookup-cache mode profile=%u",profile) {check_true(cm_create(&graph,profile,NULL,NULL));check_true(cm_query(&graph,CM_SCALAR));check_true(cm_query(&graph,CM_EXPLICIT_UVS));check_equal(parents[0].memory.calls,(size_t)0u);}
    }
}
