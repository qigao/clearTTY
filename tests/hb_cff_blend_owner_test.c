#define ALLOCATION_TEST_BLOCKS 2048
#include "cff_blend_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

typedef struct cb_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_draw_funcs_t *draw;hb_shape_plan_t *plan;hb_buffer_t *buffer;unsigned regions,mode;} cb_graph;
typedef struct cb_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool gate,refuse;unsigned entered;void *nested;bool nested_entered,nested_ok;} cb_parent;
static bool cb_nested_query(void *context);
static void *cb_allocate(void *context,size_t bytes) {cb_parent *parent=context;void *storage=NULL;cmeta_mutex_lock(&parent->mutex);
    if(parent->gate && parent->entered==0u && parent->refuse)parent->memory.fail_at=parent->memory.calls+1u;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    if(parent->gate){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;
    cmeta_mutex_unlock(&parent->mutex);if(nested!=NULL)parent->nested_ok=cb_nested_query(nested);return status==STL_OK?storage:NULL;}
static void cb_deallocate(void *context,void *storage,size_t bytes) {cb_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t cb_allocator(cb_parent *parent) {return (hb_face_allocator_t){parent,cb_allocate,cb_deallocate};}
typedef struct cb_trace {unsigned points;float xmax,ymax;} cb_trace;
static void cb_point(hb_draw_funcs_t *draw,void *data,hb_draw_state_t *state,float x,float y,void *context) {(void)draw;(void)state;(void)context;cb_trace *trace=data;++trace->points;if(x>trace->xmax)trace->xmax=x;if(y>trace->ymax)trace->ymax=y;}
static void cb_destroy(cb_graph *graph) {hb_buffer_destroy(graph->buffer);hb_shape_plan_destroy(graph->plan);hb_draw_funcs_destroy(graph->draw);hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(cb_graph){0};}
static bool cb_coordinate(cb_graph *graph,unsigned mode) {graph->mode=mode;const float values[]={400.f,400.f,650.f,900.f};hb_font_set_var_coords_design(graph->font,mode!=0u?&values[mode]:NULL,mode!=0u?1u:0u);return hb_font_allocation_successful(graph->font)!=0;}
static bool cb_create_kind(cb_graph *graph,unsigned regions,unsigned mode,cb_parent *face,cb_parent *font,unsigned malformed) {
    graph->regions=regions;graph->source=test_cff_blend_owner_font_kind(regions,malformed);if(graph->source==NULL)return false;
    if(face!=NULL){hb_face_allocator_t allocator=cb_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);}else graph->face=hb_face_create(graph->source,0u);
    if(graph->face==NULL || graph->face==hb_face_get_empty())return false;
    if(font!=NULL){hb_face_allocator_t allocator=cb_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);}else {graph->font=hb_font_create(graph->face);hb_ot_font_set_funcs(graph->font);}
    if(graph->font==NULL || graph->font==hb_font_get_empty() || !cb_coordinate(graph,mode))return false;
    hb_codepoint_t glyph=0u;if(!hb_font_get_nominal_glyph(graph->font,'A',&glyph) || glyph!=2u || hb_font_get_glyph_h_advance(graph->font,2u)!=512)return false;
    graph->draw=hb_draw_funcs_create();if(graph->draw==hb_draw_funcs_get_empty())return false;hb_draw_funcs_set_move_to_func(graph->draw,cb_point,NULL,NULL);hb_draw_funcs_set_line_to_func(graph->draw,cb_point,NULL,NULL);hb_draw_funcs_make_immutable(graph->draw);
    hb_glyph_extents_t box;cb_trace trace={0};if(!hb_font_get_glyph_extents(graph->font,3u,&box) || !hb_font_draw_glyph_or_fail(graph->font,3u,graph->draw,&trace))return false;
    hb_segment_properties_t properties={HB_DIRECTION_LTR,HB_SCRIPT_LATIN,HB_LANGUAGE_INVALID,NULL,NULL};const char *shapers[]={"ot",NULL};
    graph->plan=hb_shape_plan_create_cached(graph->face,&properties,NULL,0u,shapers);graph->buffer=hb_buffer_create();if(graph->plan==hb_shape_plan_get_empty() || graph->buffer==hb_buffer_get_empty())return false;
    hb_buffer_set_segment_properties(graph->buffer,&properties);hb_buffer_add_utf8(graph->buffer,"M",1,0,1);return hb_shape_plan_execute(graph->plan,graph->font,graph->buffer,NULL,0u) && hb_font_allocation_successful(graph->font);
}
static bool cb_create(cb_graph *graph,unsigned regions,unsigned mode,cb_parent *face,cb_parent *font) {return cb_create_kind(graph,regions,mode,face,font,0u);}
enum {CB_EXTENTS,CB_DRAW,CB_SHAPE,CB_OPERATIONS};
static bool cb_query(cb_graph *graph,unsigned operation) {
    int delta=graph->regions!=0u?(graph->mode==2u?64:graph->mode==3u?128:0):0;bool ok=false;
    if(operation==CB_EXTENTS){hb_glyph_extents_t box={0};ok=hb_font_get_glyph_extents(graph->font,2u,&box) && box.x_bearing==64 && box.y_bearing==512+delta && box.width==256+delta && box.height==-512-delta;}
    else if(operation==CB_DRAW){cb_trace trace={0};ok=hb_font_draw_glyph_or_fail(graph->font,2u,graph->draw,&trace) && trace.points>0u && trace.xmax==(float)(320+delta) && trace.ymax==(float)(512+delta);}
    else {hb_buffer_clear_contents(graph->buffer);hb_segment_properties_t properties={HB_DIRECTION_LTR,HB_SCRIPT_LATIN,HB_LANGUAGE_INVALID,NULL,NULL};hb_buffer_set_segment_properties(graph->buffer,&properties);hb_buffer_add_utf8(graph->buffer,"A\xcc\x81",3,0,3);if(hb_shape_plan_execute(graph->plan,graph->font,graph->buffer,NULL,0u)){unsigned count=0u;hb_glyph_info_t *glyphs=hb_buffer_get_glyph_infos(graph->buffer,&count);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(graph->buffer,NULL);
            ok=count==2u && glyphs[0].codepoint==2u && glyphs[1].codepoint==5u && positions[0].x_advance==512 && positions[1].x_advance==0 && positions[1].x_offset==-320 && positions[1].y_offset==576+delta;}}
    return ok && hb_font_allocation_successful(graph->font);
}
typedef struct cb_nested {unsigned regions,refusal;cb_parent *parent;} cb_nested;
static bool cb_nested_query(void *context) {cb_nested *nested=context;cb_graph graph={0};bool ok=cb_create(&graph,nested->regions,2u,nested->parent,nested->parent);
    if(ok && nested->refusal!=0u){nested->parent->memory.fail_at=nested->parent->memory.calls+1u;nested->parent->memory.failure=nested->refusal==1u?STL_OUT_OF_MEMORY:STL_CAPACITY_EXCEEDED;}
    if(ok)ok=cb_query(&graph,CB_EXTENTS);cb_destroy(&graph);return ok;}
typedef struct cb_worker {cb_graph *graph;cmeta_thread_t thread;bool release,success;} cb_worker;
static void cb_run(void *context) {cb_worker *worker=context;if(worker->release){cb_destroy(worker->graph);worker->success=true;}else {worker->success=true;for(unsigned i=0u;i<8u && worker->success;++i)worker->success=cb_query(worker->graph,CB_EXTENTS);}}

suite("selected CFF2 blend scalar cache and payload owners") {
    static cb_graph graph;static hb_font_t *alternate;static cb_parent parents[2];static cb_worker workers[4];const unsigned regions[]={0u,1u,17u};
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(cb_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i)if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}hb_font_destroy(alternate);alternate=NULL;cb_destroy(&graph);
        for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    for(unsigned ri=0u;ri<3u;++ri){for(unsigned mode=0u;mode<4u;++mode){for(unsigned operation=0u;operation<CB_OPERATIONS;++operation){
    it("preserves actual blended extents drawing and marks with zero and varied coordinates regions=%u mode=%u operation=%u",regions[ri],mode,operation) {
        check_true(cb_create(&graph,regions[ri],mode,&parents[0],&parents[1]));size_t before=parents[0].memory.calls,font_calls=parents[1].memory.calls;
        check_true(cb_query(&graph,operation));check_greater(parents[0].memory.calls,before);check_equal(parents[1].memory.calls,font_calls);size_t calls=parents[0].memory.calls;check_true(cb_query(&graph,operation));check_equal(parents[0].memory.calls,calls);
    }
    }}}
    for(unsigned ri=0u;ri<3u;++ri){for(unsigned operation=0u;operation<CB_OPERATIONS;++operation){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops every blend header payload or shape refusal without reading failed scratch regions=%u operation=%u capacity=%u",regions[ri],operation,capacity) {
        check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;check_true(cb_query(&graph,operation));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)0u);cb_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;
            check_false(cb_query(&graph,operation));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_false(cb_query(&graph,operation));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);cb_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);}
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges exact blend shell and payload peaks regions=%u operation=%u short=%u",regions[ri],operation,short_limit) {
        check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(cb_query(&graph,operation));size_t peak=parents[0].memory.peak;cb_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));check_greater(peak,parents[0].memory.used);parents[0].memory.limit=peak-short_limit;parents[0].memory.peak=parents[0].memory.used;check_equal(cb_query(&graph,operation),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }
    it("recomputes a leased scalar cache after coordinate changes regions=%u",regions[ri]) {check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));check_true(cb_query(&graph,CB_EXTENTS));size_t calls=parents[0].memory.calls;const unsigned sequence[]={3u,1u,0u,2u};for(unsigned i=0u;i<4u;++i){check_true(cb_coordinate(&graph,sequence[i]));check_true(cb_query(&graph,CB_EXTENTS));check_equal(parents[0].memory.calls,calls);}}
    it("shares Face scratch across different Font coordinates and original Font retirement regions=%u",regions[ri]) {
        check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));check_true(cb_query(&graph,CB_EXTENTS));hb_face_allocator_t allocator=cb_allocator(&parents[1]);alternate=hb_font_create_with_allocator(graph.face,&allocator);check_not_null(alternate);check_true(alternate!=hb_font_get_empty());
        cb_graph other=graph;other.font=alternate;check_true(cb_coordinate(&other,3u));size_t calls=parents[0].memory.calls,retained=parents[0].memory.used;
        for(unsigned i=0u;i<4u;++i){check_true(cb_query(&other,CB_EXTENTS));check_true(cb_query(&graph,CB_EXTENTS));}check_equal(parents[0].memory.calls,calls);
        hb_font_destroy(graph.font);graph.font=NULL;check_equal(parents[0].memory.used,retained);check_true(cb_query(&other,CB_EXTENTS));check_equal(parents[0].memory.calls,calls);
    }
    for(unsigned refusal=0u;refusal<3u;++refusal){
    it("isolates a nested blend owner and its refusal regions=%u refusal=%u",regions[ri],refusal) {check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));static cb_nested nested;nested=(cb_nested){regions[ri],refusal,&parents[1]};parents[0].nested=&nested;size_t retained=parents[1].memory.used;check_true(cb_query(&graph,CB_EXTENTS));check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);check_equal(parents[1].memory.used,retained);}
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("releases four forced blend leases and failed candidates regions=%u refusal=%u",regions[ri],refusal) {check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));check_true(cb_query(&graph,CB_EXTENTS));size_t retained=parents[0].memory.used;cb_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));parents[0].gate=true;parents[0].refuse=refusal!=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(cb_worker){.graph=&graph};check_equal(cmeta_thread_create(&workers[i].thread,cb_run,&workers[i]),SALTS_OK);}for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);if(refusal==0u)check_true(workers[i].success);}
        check_equal(parents[0].entered,4u);check_equal(hb_face_allocation_successful(graph.face)!=0,refusal==0u);if(refusal==0u)check_equal(parents[0].memory.used,retained);size_t calls=parents[0].memory.calls;check_equal(cb_query(&graph,CB_EXTENTS),refusal==0u);check_equal(parents[0].memory.calls,calls);
    }
    }
    for(unsigned thread=0u;thread<2u;++thread){
    it("releases retained blend storage after handles retire including off-thread regions=%u thread=%u",regions[ri],thread) {check_true(cb_create(&graph,regions[ri],2u,&parents[0],&parents[1]));check_true(cb_query(&graph,CB_EXTENTS));hb_face_destroy(graph.face);graph.face=NULL;hb_blob_destroy(graph.source);graph.source=NULL;check_true(cb_query(&graph,CB_DRAW));
        if(thread!=0u){workers[0]=(cb_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,cb_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);}else cb_destroy(&graph);}
    }
    it("preserves standard independent CFF2 blend ownership regions=%u",regions[ri]) {check_true(cb_create(&graph,regions[ri],2u,NULL,NULL));check_true(cb_query(&graph,CB_EXTENTS));check_true(cb_query(&graph,CB_DRAW));check_equal(parents[0].memory.calls,(size_t)0u);}
    for(unsigned malformed=1u;malformed<=3u;++malformed){
    it("rejects overstated negative and missing blend counts before operand arithmetic regions=%u malformed=%u",regions[ri],malformed) {check_true(cb_create_kind(&graph,regions[ri],2u,&parents[0],&parents[1],malformed));hb_glyph_extents_t box={0};check_false(hb_font_get_glyph_extents(graph.font,2u,&box));cb_trace trace={0};check_false(hb_font_draw_glyph_or_fail(graph.font,2u,graph.draw,&trace));check_equal(trace.points,0u);check_true(hb_font_allocation_successful(graph.font));}
    }
    }
}
