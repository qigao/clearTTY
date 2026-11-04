#include "context_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

typedef struct cx_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_buffer_t *buffer;hb_shape_plan_t *plan;unsigned n,expansion,rounds;bool chain,position;} cx_graph;
static void *cx_allocate(void *context,size_t bytes){allocation_probe *probe=context;stl_allocator allocator=allocation_probe_allocator(probe);void *storage=NULL;return allocator.allocate(allocator.context,bytes,&storage)==STL_OK?storage:NULL;}
static hb_buffer_allocator_t cx_allocator(allocation_probe *probe){return (hb_buffer_allocator_t){probe,cx_allocate,allocation_probe_deallocate};}
static void cx_destroy(cx_graph *graph){hb_buffer_destroy(graph->buffer);hb_shape_plan_destroy(graph->plan);hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(cx_graph){0};}
static bool cx_fill(cx_graph *graph){hb_buffer_clear_contents(graph->buffer);hb_buffer_set_direction(graph->buffer,HB_DIRECTION_LTR);hb_buffer_set_script(graph->buffer,HB_SCRIPT_LATIN);hb_buffer_set_content_type(graph->buffer,HB_BUFFER_CONTENT_TYPE_UNICODE);
    if(graph->chain)hb_buffer_add(graph->buffer,'B',0u);for(unsigned i=0u;i<graph->n;++i)hb_buffer_add(graph->buffer,'A',i+(graph->chain?1u:0u));if(graph->chain)hb_buffer_add(graph->buffer,'B',graph->n+1u);return hb_buffer_allocation_successful(graph->buffer)!=0;}
static bool cx_shape(cx_graph *graph){if(!cx_fill(graph))return false;bool shaped=hb_shape_plan_execute(graph->plan,graph->font,graph->buffer,NULL,0u)!=0;
    if(!shaped || !hb_buffer_allocation_successful(graph->buffer))return false;unsigned count=0u;hb_glyph_info_t *glyphs=hb_buffer_get_glyph_infos(graph->buffer,&count);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(graph->buffer,NULL);
    bool active=graph->n<=64u;unsigned expanded=active?1u+graph->rounds*(graph->expansion-1u):1u;unsigned expected=graph->n+expanded-1u+(graph->chain?2u:0u);if(count!=expected)return false;
    for(unsigned i=0u;i<count;++i){unsigned offset=graph->chain?1u:0u;bool edge=graph->chain && (i==0u || i+1u==count);unsigned j=i-offset;
        unsigned glyph=edge || (active && !graph->position && j==0u)?4u:2u;unsigned cluster=edge?(i==0u?0u:graph->n+1u):(j<expanded?offset:j-expanded+1u+offset);
        if(glyphs[i].codepoint!=glyph || glyphs[i].cluster!=cluster || positions[i].x_advance!=(active && graph->position && !edge && j==0u?384:512) || positions[i].y_advance!=0 || positions[i].x_offset!=0 || positions[i].y_offset!=0)return false;}
    return true;}
static bool cx_create_impl(cx_graph *graph,bool chain,unsigned n,unsigned expansion,unsigned rounds,bool position,allocation_probe *probe){graph->chain=chain;graph->n=n;graph->expansion=expansion;graph->rounds=rounds;graph->position=position;
    graph->source=test_context_owner_font_impl(chain,n,expansion,rounds,position);if(graph->source==NULL)return false;graph->face=hb_face_create(graph->source,0u);graph->font=hb_font_create(graph->face);hb_ot_font_set_funcs(graph->font);
    if(probe!=NULL){hb_buffer_allocator_t allocator=cx_allocator(probe);graph->buffer=hb_buffer_create_with_allocator(&allocator);}else graph->buffer=hb_buffer_create();
    if(graph->buffer==NULL || graph->buffer==hb_buffer_get_empty() || !hb_buffer_pre_allocate(graph->buffer,512u))return false;
    const hb_segment_properties_t props={HB_DIRECTION_LTR,HB_SCRIPT_LATIN,HB_LANGUAGE_INVALID,NULL,NULL};const char *shapers[]={"ot",NULL};graph->plan=hb_shape_plan_create(graph->face,&props,NULL,0u,shapers);
    return graph->plan!=hb_shape_plan_get_empty() && cx_shape(graph);}
static bool cx_create_rounds(cx_graph *graph,bool chain,unsigned n,unsigned expansion,unsigned rounds,allocation_probe *probe){return cx_create_impl(graph,chain,n,expansion,rounds,false,probe);}
static bool cx_create(cx_graph *graph,bool chain,unsigned n,unsigned expansion,allocation_probe *probe){return cx_create_rounds(graph,chain,n,expansion,1u,probe);}
typedef struct cx_worker {cx_graph *graph;cmeta_thread_t thread;bool release,success;} cx_worker;
static void cx_run(void *context){cx_worker *worker=context;worker->success=true;if(worker->release){cx_destroy(worker->graph);return;}for(unsigned i=0u;i<16u && worker->success;++i)worker->success=cx_shape(worker->graph);}
typedef struct cx_nested {allocation_probe outer,inner;bool armed,entered,success;cx_graph graph;} cx_nested;
static void *cx_nested_allocate(void *context,size_t bytes){cx_nested *nested=context;if(nested->armed && !nested->entered){nested->entered=true;nested->success=cx_create(&nested->graph,true,9u,2u,&nested->inner);cx_destroy(&nested->graph);}return cx_allocate(&nested->outer,bytes);}
static void cx_nested_free(void *context,void *storage,size_t bytes){cx_nested *nested=context;allocation_probe_deallocate(&nested->outer,storage,bytes);}

suite("selected contextual match-position scratch owners") {
    static cx_graph graph,parallel;static allocation_probe memory,other;static cx_worker workers[2];static hb_buffer_t *retained;static cx_nested nested;
    before_each(){memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};other=memory;nested=(cx_nested){.outer=memory,.inner=memory};}
    after_each(){for(unsigned i=0u;i<2u;++i)if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}hb_buffer_destroy(retained);retained=NULL;
        cx_destroy(&graph);cx_destroy(&parallel);cx_destroy(&nested.graph);check_equal(memory.used,(size_t)0u);check_equal(other.used,(size_t)0u);check_equal(nested.outer.used,(size_t)0u);check_equal(nested.inner.used,(size_t)0u);}
    const unsigned sizes[]={1u,4u,5u,9u,64u,65u};
    for(unsigned chain=0u;chain<2u;++chain){for(unsigned ni=0u;ni<6u;++ni){
    it("preserves exact contextual positioning and owns its scratch chain=%u count=%u",chain,sizes[ni]){check_true(cx_create_impl(&graph,chain!=0u,sizes[ni],1u,1u,true,&memory));size_t calls=memory.calls,used=memory.used;check_true(cx_shape(&graph));check_equal(memory.used,used);check_equal(memory.calls-calls,sizes[ni]>4u && sizes[ni]<=64u?(size_t)1u:(size_t)0u);}
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops contextual positioning scratch refusal chain=%u capacity=%u",chain,capacity){check_true(cx_create_impl(&graph,chain!=0u,9u,1u,1u,true,&memory));memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;memory.fail_at=memory.calls+1u;check_false(cx_shape(&graph));check_equal(memory.calls,memory.fail_at);check_false(hb_buffer_allocation_successful(graph.buffer));}
    }}
    for(unsigned chain=0u;chain<2u;++chain){for(unsigned ni=0u;ni<6u;++ni){for(unsigned expansion=1u;expansion<=(sizes[ni]>=64u?1u:2u);++expansion){
    it("preserves exact contextual output and releases temporary arrays chain=%u count=%u expansion=%u",chain,sizes[ni],expansion){
        check_true(cx_create(&graph,chain!=0u,sizes[ni],expansion,&memory));size_t calls=memory.calls,used=memory.used;check_true(cx_shape(&graph));check_equal(memory.used,used);
        if((sizes[ni]>4u && sizes[ni]<=64u) || expansion>1u)check_greater(memory.calls,calls);else check_equal(memory.calls,calls);
        calls=memory.calls;check_true(cx_shape(&graph));check_equal(memory.used,used);check_equal(memory.calls-calls,(sizes[ni]>4u && sizes[ni]<=64u?1u:0u)+(expansion>1u?1u:0u));}
    }}}
    for(unsigned chain=0u;chain<2u;++chain){for(unsigned n=4u;n<=5u;++n){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops every initial and recursive scratch refusal before further allocation chain=%u count=%u capacity=%u",chain,n,capacity){
        check_true(cx_create(&graph,chain!=0u,n,2u,&memory));size_t before=memory.calls;check_true(cx_shape(&graph));size_t requests=memory.calls-before;check_equal(requests,n==4u?(size_t)1u:(size_t)2u);cx_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};check_true(cx_create(&graph,chain!=0u,n,2u,&memory));memory.fail_at=memory.calls+point;
            check_false(cx_shape(&graph));check_false(hb_buffer_allocation_successful(graph.buffer));check_equal(memory.calls,memory.fail_at);size_t calls=memory.calls;hb_buffer_clear_contents(graph.buffer);check_false(hb_buffer_allocation_successful(graph.buffer));hb_buffer_reset(graph.buffer);check_false(hb_buffer_allocation_successful(graph.buffer));check_false(cx_shape(&graph));check_equal(memory.calls,calls);cx_destroy(&graph);check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);}
    }}}}
    for(unsigned chain=0u;chain<2u;++chain){
    it("reallocates recursive scratch repeatedly and preserves exact failure cleanup chain=%u",chain){
        check_true(cx_create_rounds(&graph,chain!=0u,5u,5u,2u,&memory));size_t before=memory.calls;check_true(cx_shape(&graph));size_t requests=memory.calls-before;check_equal(requests,(size_t)3u);size_t peak=memory.peak;cx_destroy(&graph);
        for(unsigned capacity=0u;capacity<2u;++capacity)for(size_t point=1u;point<=requests;++point){memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};check_true(cx_create_rounds(&graph,chain!=0u,5u,5u,2u,&memory));memory.fail_at=memory.calls+point;check_false(cx_shape(&graph));check_equal(memory.calls,memory.fail_at);cx_destroy(&graph);check_equal(memory.used,(size_t)0u);}
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};check_true(cx_create_rounds(&graph,chain!=0u,5u,5u,2u,&memory));memory.limit=peak;check_true(cx_shape(&graph));cx_destroy(&graph);
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};check_true(cx_create_rounds(&graph,chain!=0u,5u,5u,2u,&memory));memory.limit=peak-1u;check_false(cx_shape(&graph));}
    it("accounts exact replacement peaks and refuses one byte short chain=%u",chain){check_true(cx_create(&graph,chain!=0u,5u,2u,&memory));size_t peak=memory.peak;cx_destroy(&graph);
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};check_true(cx_create(&graph,chain!=0u,5u,2u,&memory));memory.limit=peak;check_true(cx_shape(&graph));cx_destroy(&graph);
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};check_true(cx_create(&graph,chain!=0u,5u,2u,&memory));memory.limit=peak-1u;check_false(cx_shape(&graph));}
    it("keeps retained buffers and last-reference cleanup on another thread chain=%u",chain){check_true(cx_create(&graph,chain!=0u,9u,2u,&memory));retained=hb_buffer_reference(graph.buffer);hb_buffer_destroy(graph.buffer);graph.buffer=retained;retained=NULL;
        check_true(cx_shape(&graph));workers[0]=(cx_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,cx_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);check_equal(memory.used,(size_t)0u);}
    it("isolates concurrent distinct Buffer owners chain=%u",chain){check_true(cx_create(&graph,chain!=0u,5u,2u,&memory));check_true(cx_create(&parallel,chain==0u,9u,2u,&other));
        workers[0]=(cx_worker){.graph=&graph};workers[1]=(cx_worker){.graph=&parallel};for(unsigned i=0u;i<2u;++i)check_equal(cmeta_thread_create(&workers[i].thread,cx_run,&workers[i]),SALTS_OK);
        for(unsigned i=0u;i<2u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);check_true(workers[i].success);}}
    it("preserves independent allocator mode chain=%u",chain){check_true(cx_create(&graph,chain!=0u,9u,2u,NULL));check_true(cx_shape(&graph));check_equal(memory.calls,(size_t)0u);}
    }
    it("allows nested shaping admission without sharing scratch or allocator state"){check_true(cx_create(&graph,false,5u,2u,NULL));hb_buffer_destroy(graph.buffer);hb_buffer_allocator_t allocator={&nested,cx_nested_allocate,cx_nested_free};graph.buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(graph.buffer);check_true(hb_buffer_pre_allocate(graph.buffer,512u));nested.armed=true;check_true(cx_shape(&graph));check_true(nested.entered);check_true(nested.success);cx_destroy(&graph);check_equal(nested.outer.used,(size_t)0u);}
}
