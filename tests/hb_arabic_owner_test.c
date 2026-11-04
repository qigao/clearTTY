#define ALLOCATION_TEST_BLOCKS 1024
#include "arabic_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <limits.h>
#include <salts/thread.h>
#include <tinytest.h>

static bool ar_nested_query(void *context);
typedef struct ar_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool gate,measure,refuse_gated;size_t gate_bytes,first_request;unsigned entered;void *nested;bool nested_entered,nested_ok;} ar_parent;
static void *ar_allocate(void *context,size_t bytes) {ar_parent *parent=context;cmeta_mutex_lock(&parent->mutex);void *storage=NULL;
    if(parent->gate && bytes==parent->gate_bytes && parent->entered==0u && parent->refuse_gated)parent->memory.fail_at=parent->memory.calls+1u;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    if(parent->measure && parent->first_request==0u)parent->first_request=bytes;
    if(parent->gate && bytes==parent->gate_bytes){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;
    cmeta_mutex_unlock(&parent->mutex);if(nested!=NULL)parent->nested_ok=ar_nested_query(nested);return status==STL_OK?storage:NULL;}
static void ar_deallocate(void *context,void *storage,size_t bytes) {ar_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t ar_allocator(ar_parent *parent) {return (hb_face_allocator_t){parent,ar_allocate,ar_deallocate};}
typedef struct ar_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_shape_plan_t *plan;hb_buffer_t *buffer;unsigned profile,mode;hb_feature_t feature;hb_segment_properties_t properties;} ar_graph;
static void ar_destroy(ar_graph *graph) {hb_shape_plan_destroy(graph->plan);hb_buffer_destroy(graph->buffer);hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(ar_graph){0};}
static bool ar_create(ar_graph *graph,unsigned profile,unsigned mode,bool rtl,bool cached,ar_parent *face,ar_parent *font) {
    graph->profile=profile;graph->mode=mode;graph->properties=(hb_segment_properties_t){rtl?HB_DIRECTION_RTL:HB_DIRECTION_LTR,HB_SCRIPT_ARABIC,HB_LANGUAGE_INVALID,NULL,NULL};
    graph->feature=(hb_feature_t){test_arabic_is_ligature(profile)?HB_TAG('r','l','i','g'):HB_TAG('i','n','i','t'),0u,0u,UINT_MAX};
    graph->source=test_arabic_owner_font(profile);if(graph->source==NULL)return false;
    if(face!=NULL){hb_face_allocator_t allocator=ar_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);}else graph->face=hb_face_create(graph->source,0u);
    if(graph->face==NULL || graph->face==hb_face_get_empty())return false;
    if(font!=NULL){hb_face_allocator_t allocator=ar_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);}else {graph->font=hb_font_create(graph->face);hb_ot_font_set_funcs(graph->font);}
    if(graph->font==NULL || graph->font==hb_font_get_empty())return false;
    hb_codepoint_t glyph=0u;if(!hb_font_get_nominal_glyph(graph->font,test_arabic_is_ligature(profile)?0x644u:0x628u,&glyph) || glyph!=(profile==TEST_ARABIC_WIN1256?200u:profile==TEST_ARABIC_MANY?84u:2u) || hb_font_get_glyph_h_advance(graph->font,2u)!=512 || hb_font_get_glyph_h_advance(graph->font,4u)!=512)return false;
    const char *shapers[]={"ot",NULL};graph->plan=cached?hb_shape_plan_create_cached(graph->face,&graph->properties,&graph->feature,mode,shapers):hb_shape_plan_create(graph->face,&graph->properties,&graph->feature,mode,shapers);
    graph->buffer=hb_buffer_create();return graph->plan!=hb_shape_plan_get_empty() && graph->buffer!=hb_buffer_get_empty() && hb_font_allocation_successful(graph->font);}
static bool ar_shape(ar_graph *graph,hb_buffer_t *buffer,unsigned length) {uint32_t text[4];for(unsigned i=0u;i<length;++i)text[i]=test_arabic_is_ligature(graph->profile)?(i%2u==0u?0x644u:0x627u):0x628u;
    hb_buffer_clear_contents(buffer);hb_buffer_set_segment_properties(buffer,&graph->properties);hb_buffer_add_codepoints(buffer,text,(int)length,0,(int)length);
    if(!hb_shape_plan_execute(graph->plan,graph->font,buffer,&graph->feature,graph->mode) || !hb_font_allocation_successful(graph->font))return false;
    unsigned count=0u;hb_glyph_info_t *info=hb_buffer_get_glyph_infos(buffer,&count);hb_glyph_position_t *pos=hb_buffer_get_glyph_positions(buffer,NULL);
    bool rtl=graph->properties.direction==HB_DIRECTION_RTL,ligature=test_arabic_is_ligature(graph->profile);
    /* HB reverses non-native LTR Arabic graphemes before joining. Keep exact
     * LTR coverage as well as native RTL resource tests; this is not bidi. */
    unsigned expected_count=ligature && graph->mode==0u && length>1u?(rtl?length/2u:length/2u+1u):length;
    if(count!=expected_count){info("Arabic profile=%u mode=%u rtl=%u length=%u count=%u expected=%u",graph->profile,graph->mode,rtl,length,count,expected_count);return false;}
    for(unsigned i=0u;i<count;++i){unsigned logical=graph->properties.direction==HB_DIRECTION_RTL?count-1u-i:i,cluster=logical,glyph=2u;
        if(graph->profile==TEST_ARABIC_SINGLE){unsigned joined=rtl?logical:length-1u-logical;glyph=graph->mode!=0u?2u:length==1u || joined==0u?3u:4u;}
        else if(ligature){bool many=graph->profile==TEST_ARABIC_MANY;unsigned isolated_lam=many?1069u:8u,isolated_alef=many?989u:3u,initial=many?1071u:5u,final=many?990u:9u,joined=many?1099u:4u;
            if(length==1u)glyph=isolated_lam;
            else if(rtl){if(graph->mode==0u){glyph=joined;cluster=logical*2u;}else glyph=logical%2u==0u?initial:final;}
            else if(graph->mode==0u){glyph=i==0u?isolated_lam:i+1u==count?isolated_alef:joined;cluster=i+1u==count?length-1u:i;}
            else glyph=i==0u?isolated_lam:i+1u==length?isolated_alef:i%2u==0u?initial:final;
        }
        else if(graph->profile==TEST_ARABIC_WIN1256){unsigned joined=rtl?logical:length-1u-logical;glyph=graph->mode!=0u || joined+1u==length?200u:4u;}
        if(info[i].codepoint!=glyph || info[i].cluster!=cluster || pos[i].x_advance!=512 || pos[i].y_advance!=0 || pos[i].x_offset!=0 || pos[i].y_offset!=0){info("Arabic profile=%u mode=%u length=%u index=%u: glyph=%u cluster=%u advance=%d offset=%d expected=%u/%u",graph->profile,graph->mode,length,i,info[i].codepoint,info[i].cluster,pos[i].x_advance,pos[i].x_offset,glyph,cluster);return false;}}
    return true;}
typedef struct ar_nested {unsigned profile,refusal;ar_parent *parent;} ar_nested;
static bool ar_nested_query(void *context) {ar_nested *nested=context;ar_graph graph={0};bool ok=ar_create(&graph,nested->profile,0u,true,false,nested->parent,nested->parent);
    if(ok && nested->refusal!=0u){nested->parent->memory.fail_at=nested->parent->memory.calls+1u;nested->parent->memory.failure=nested->refusal==1u?STL_OUT_OF_MEMORY:STL_CAPACITY_EXCEEDED;}
    if(ok)ok=ar_shape(&graph,graph.buffer,4u);ar_destroy(&graph);return ok;}
typedef struct ar_worker {ar_graph *graph;hb_buffer_t *buffer;cmeta_thread_t thread;bool success,release;} ar_worker;
static void ar_run(void *context) {ar_worker *worker=context;if(worker->release){worker->success=strcmp(hb_shape_plan_get_shaper(worker->graph->plan),"ot")==0;ar_destroy(worker->graph);return;}
    worker->success=ar_shape(worker->graph,worker->buffer,4u);for(unsigned i=0u;i<7u && worker->success;++i)worker->success=ar_shape(worker->graph,worker->buffer,4u);}

suite("selected Arabic synthesized lookup owners") {
    static ar_parent parents[2];static ar_graph graph;static ar_worker workers[4];
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(ar_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i){if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}hb_buffer_destroy(workers[i].buffer);workers[i].buffer=NULL;}
        ar_destroy(&graph);for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    for(unsigned profile=0u;profile<TEST_ARABIC_PROFILES;++profile){
    for(unsigned mode=0u;mode<2u;++mode){for(unsigned rtl=0u;rtl<2u;++rtl){for(unsigned length=1u;length<=4u;length*=2u){for(unsigned cached=0u;cached<2u;++cached){
    it("preserves actual forms ligatures empty and static font data profile=%u mode=%u rtl=%u length=%u cached=%u",profile,mode,rtl,length,cached) {
        check_true(ar_create(&graph,profile,mode,rtl!=0u,cached!=0u,&parents[0],&parents[1]));check_true(ar_shape(&graph,graph.buffer,length));size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;
        check_true(ar_shape(&graph,graph.buffer,length));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);
    }
    }}}}
    for(unsigned mode=0u;mode<2u;++mode){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops every serializer pool link map copy and accelerator refusal profile=%u mode=%u capacity=%u",profile,mode,capacity) {
        check_true(ar_create(&graph,profile,mode,true,true,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;check_true(ar_shape(&graph,graph.buffer,4u));size_t requests=parents[0].memory.calls-before;
        /* Disabling init removes a required synthesis mask, so native HB does
         * not create any lazy plan. There is no refusal to inject on that path. */
        if(mode!=0u && !test_arabic_is_ligature(profile))check_equal(requests,(size_t)0u);else check_greater(requests,(size_t)0u);ar_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(ar_create(&graph,profile,mode,true,true,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;info("Arabic request %zu/%zu at %zu",point,requests,parents[0].memory.fail_at);
            check_false(ar_shape(&graph,graph.buffer,4u));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            size_t calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;check_false(ar_shape(&graph,graph.buffer,4u));check_equal(parents[0].memory.calls,calls);check_equal(parents[1].memory.calls,font_calls);
            ar_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);check_equal(parents[0].memory.live,(size_t)0u);
        }
    }
    }}
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges exact retained serializer candidate peaks profile=%u short=%u",profile,short_limit) {
        check_true(ar_create(&graph,profile,0u,true,true,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(ar_shape(&graph,graph.buffer,4u));size_t peak=parents[0].memory.peak;ar_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(ar_create(&graph,profile,0u,true,true,&parents[0],&parents[1]));
        check_greater(peak,parents[0].memory.used);parents[0].memory.peak=parents[0].memory.used;parents[0].memory.limit=peak-short_limit;check_equal(ar_shape(&graph,graph.buffer,4u),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    for(unsigned refusal=0u;refusal<3u;++refusal){
    it("isolates a real nested synthesis owner and its error profile=%u refusal=%u",profile,refusal) {
        check_true(ar_create(&graph,profile,0u,true,true,&parents[0],&parents[1]));static ar_nested nested;nested=(ar_nested){profile,refusal,&parents[1]};parents[0].nested=&nested;size_t retained=parents[1].memory.used;
        check_true(ar_shape(&graph,graph.buffer,4u));check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);check_equal(parents[1].memory.used,retained);
    }
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("frees four forced plan candidates and partial refusals profile=%u refusal=%u",profile,refusal) {
        check_true(ar_create(&graph,profile,0u,true,true,&parents[0],&parents[1]));parents[0].measure=true;check_true(ar_shape(&graph,graph.buffer,4u));size_t candidate=parents[0].first_request,retained=parents[0].memory.used;check_greater(candidate,(size_t)0u);ar_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(ar_create(&graph,profile,0u,true,true,&parents[0],&parents[1]));
        parents[0].measure=false;parents[0].gate_bytes=candidate;parents[0].gate=true;parents[0].refuse_gated=refusal!=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(ar_worker){.graph=&graph,.buffer=hb_buffer_create()};check_true(workers[i].buffer!=hb_buffer_get_empty());check_equal(cmeta_thread_create(&workers[i].thread,ar_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);if(refusal==0u)check_true(workers[i].success);}
        check_equal(parents[0].entered,4u);check_equal(hb_face_allocation_successful(graph.face)!=0,refusal==0u);if(refusal==0u)check_equal(parents[0].memory.used,retained);
        size_t calls=parents[0].memory.calls;check_equal(ar_shape(&graph,graph.buffer,4u),refusal==0u);check_equal(parents[0].memory.calls,calls);
    }
    }
    for(unsigned release_thread=0u;release_thread<2u;++release_thread){
    it("releases synthesized lookups after source Font Face retirement profile=%u thread=%u",profile,release_thread) {
        check_true(ar_create(&graph,profile,0u,true,true,&parents[0],&parents[1]));check_true(ar_shape(&graph,graph.buffer,4u));hb_font_destroy(graph.font);graph.font=NULL;hb_face_destroy(graph.face);graph.face=NULL;hb_blob_destroy(graph.source);graph.source=NULL;
        check_greater(parents[0].memory.used,(size_t)0u);
        if(release_thread!=0u){workers[0]=(ar_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,ar_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);}
        else ar_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);
    }
    }
    it("keeps independent standard serializers and synthesis working profile=%u",profile) {check_true(ar_create(&graph,profile,0u,true,false,NULL,NULL));check_true(ar_shape(&graph,graph.buffer,4u));check_equal(parents[0].memory.calls,(size_t)0u);}
    }
}
