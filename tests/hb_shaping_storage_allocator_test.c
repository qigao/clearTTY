#include "shaping_storage_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

typedef struct ss_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool gate;unsigned entered;} ss_parent;
static void *ss_allocate(void *context,size_t bytes) {
    ss_parent *parent=context;cmeta_mutex_lock(&parent->mutex);void *storage=NULL;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    if(parent->gate){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}
        while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    cmeta_mutex_unlock(&parent->mutex);return status==STL_OK?storage:NULL;
}
static void ss_deallocate(void *context,void *storage,size_t bytes) {
    ss_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);
}
static hb_face_allocator_t ss_allocator(ss_parent *parent) {return (hb_face_allocator_t){parent,ss_allocate,ss_deallocate};}
typedef struct ss_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;int external[2];} ss_graph;
static void ss_destroy(ss_graph *graph) {hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(ss_graph){0};}
static bool ss_create_source(ss_graph *graph,hb_blob_t *source,ss_parent *face,ss_parent *font) {
    graph->source=source;if(graph->source==NULL)return false;
    hb_face_allocator_t allocator=ss_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);if(graph->face==NULL)return false;
    allocator=ss_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);if(graph->font==NULL)return false;
    const float defaults[]={400.f,100.f};hb_font_set_var_coords_design(graph->font,defaults,2u);
    return hb_font_allocation_successful(graph->font)!=0;
}
static bool ss_create(ss_graph *graph,unsigned regions,bool avar,ss_parent *face,ss_parent *font) {
    return ss_create_source(graph,test_shaping_storage_font(regions,avar),face,font);
}
enum {SS_DESIGN,SS_VARIATIONS,SS_VARIATION,SS_NAMED,SS_RAW_COORDS,SS_RAW_VARIATIONS,SS_APIS};
static bool ss_coordinates(ss_graph *graph,unsigned api) {
    const float values[]={650.f,150.f};const hb_variation_t variations[]={{HB_TAG('w','g','h','t'),650.f},{HB_TAG('w','d','t','h'),150.f}};
    if(api==SS_DESIGN)hb_font_set_var_coords_design(graph->font,values,2u);
    else if(api==SS_VARIATIONS)hb_font_set_variations(graph->font,variations,2u);
    else if(api==SS_VARIATION)hb_font_set_variation(graph->font,HB_TAG('w','g','h','t'),650.f);
    else if(api==SS_NAMED)hb_font_set_var_named_instance(graph->font,0u);
    else if(api==SS_RAW_COORDS)hb_ot_var_normalize_coords(graph->face,2u,values,graph->external);
    else hb_ot_var_normalize_variations(graph->face,variations,2u,graph->external,2u);
    return hb_font_allocation_successful(graph->font) && hb_face_data_successful(graph->face);
}
static bool ss_coordinate_value(ss_graph *graph,unsigned regions,unsigned api) {
    unsigned count=2u;const int *values=api>=SS_RAW_COORDS?graph->external:hb_font_get_var_coords_normalized(graph->font,&count);
    int delta=regions!=0u?4096:0;
    return count==2u && values[0]==8192+delta && values[1]==(api==SS_VARIATION?0:8192)+delta;
}
static bool ss_committed_defaults(ss_graph *graph) {
    unsigned count=0u;const int *normalized=hb_font_get_var_coords_normalized(graph->font,&count);
    if(count!=2u || normalized[0]!=0 || normalized[1]!=0)return false;
    const float *design=hb_font_get_var_coords_design(graph->font,&count);
    return count==2u && design[0]==400.f && design[1]==100.f && hb_font_get_var_named_instance(graph->font)==HB_FONT_NO_VAR_NAMED_INSTANCE;
}
static bool ss_shape(ss_graph *graph,int offset) {
    hb_buffer_t *buffer=hb_buffer_create();if(buffer==hb_buffer_get_empty())return false;
    hb_buffer_set_direction(buffer,HB_DIRECTION_LTR);hb_buffer_set_script(buffer,HB_SCRIPT_LATIN);
    hb_buffer_add_utf8(buffer,"M",1,0,1);const char *shapers[]={"ot",NULL};
    bool result=hb_shape_full(graph->font,buffer,NULL,0u,shapers)!=0;
    if(result){unsigned count=0u;hb_glyph_info_t *info=hb_buffer_get_glyph_infos(buffer,&count);
        hb_glyph_position_t *position=hb_buffer_get_glyph_positions(buffer,NULL);
        int scale=0;hb_font_get_scale(graph->font,&scale,NULL);
        result=count==1u && info[0].codepoint==3u && position[0].x_advance==scale/2 && position[0].x_offset==offset;}
    hb_buffer_destroy(buffer);return result;
}
typedef struct ss_worker {ss_graph *graph;int offset,coordinate;bool success,normalize;cmeta_thread_t thread;} ss_worker;
static void ss_run(void *context) {ss_worker *worker=context;worker->success=true;
    for(unsigned i=0u;i<16u;++i){if(worker->normalize){const float design[]={650.f,150.f};int values[]={123,456};
            hb_ot_var_normalize_coords(worker->graph->face,2u,design,values);
            if(!hb_face_allocation_successful(worker->graph->face) || values[0]!=worker->coordinate || values[1]!=worker->coordinate)worker->success=false;
        } else if(!ss_shape(worker->graph,worker->offset))worker->success=false;}}

suite("selected shaping and avar working storage") {
    static ss_parent parents[2];static ss_graph graph;static ss_worker workers[4];
    const unsigned counts[]={0u,1u,17u};
    before_each() {for(unsigned i=0u;i<2u;++i){parents[i]=(ss_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};
        cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each() {
        for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;
            if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i)if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
        ss_destroy(&graph);for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);
            cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}
    }
    for(unsigned profile=0u;profile<3u;++profile){for(unsigned api=0u;api<SS_APIS;++api){
    it("maps the authored avar2 two-axis coordinates profile=%u api=%u",profile,api) {
        unsigned regions=counts[profile];check_true(ss_create(&graph,regions,true,&parents[0],&parents[1]));
        check_true(ss_coordinates(&graph,api));check_true(ss_coordinate_value(&graph,regions,api));
        if(api==SS_NAMED)check_equal(hb_font_get_var_named_instance(graph.font),0u);
    }
    for(unsigned domain=0u;domain<2u;++domain){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("preserves committed coordinates at every refused avar2 request profile=%u api=%u domain=%u capacity=%u",profile,api,domain,capacity) {
        unsigned regions=counts[profile];check_true(ss_create(&graph,regions,true,&parents[0],&parents[1]));size_t before=parents[domain].memory.calls;
        check_true(ss_coordinates(&graph,api));check_true(ss_coordinate_value(&graph,regions,api));size_t requests=parents[domain].memory.calls-before;
        if(domain==0u)check_greater(requests,(size_t)0u);ss_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){for(unsigned i=0u;i<2u;++i)parents[i].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_true(ss_create(&graph,regions,true,&parents[0],&parents[1]));parents[domain].memory.fail_at=parents[domain].memory.calls+point;
            graph.external[0]=123;graph.external[1]=456;check_false(ss_coordinates(&graph,api));check_true(ss_committed_defaults(&graph));
            check_false(hb_font_allocation_successful(graph.font));check_true(hb_face_data_successful(graph.face));
            if(api>=SS_RAW_COORDS){check_equal(graph.external[0],0);check_equal(graph.external[1],0);}
            check_equal(parents[domain].memory.calls,parents[domain].memory.fail_at);size_t face_calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;
            check_false(ss_coordinates(&graph,api));check_equal(parents[0].memory.calls,face_calls);check_equal(parents[1].memory.calls,font_calls);
            check_true(ss_committed_defaults(&graph));ss_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);check_equal(parents[1].memory.used,(size_t)0u);
        }
    }
    }}
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("admits the exact avar2 temporary plus committed peak and rejects one byte less profile=%u api=%u short=%u",profile,api,short_limit) {
        unsigned regions=counts[profile];check_true(ss_create(&graph,regions,true,&parents[0],&parents[0]));parents[0].memory.peak=parents[0].memory.used;
        check_true(ss_coordinates(&graph,api));size_t peak=parents[0].memory.peak;ss_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(ss_create(&graph,regions,true,&parents[0],&parents[0]));
        check_greater(peak,parents[0].memory.used);parents[0].memory.limit=peak-short_limit;parents[0].memory.peak=parents[0].memory.used;
        check_equal(ss_coordinates(&graph,api),short_limit==0u);if(short_limit==0u)check_true(ss_coordinate_value(&graph,regions,api));
        else check_true(ss_committed_defaults(&graph));check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }}
    for(unsigned negative=0u;negative<2u;++negative){for(unsigned raw=0u;raw<2u;++raw){
    it("clamps valid long-word avar2 deltas before integer conversion negative=%u raw=%u",negative,raw) {
        check_true(ss_create_source(&graph,test_shaping_storage_font_with_delta(1u,true,negative!=0u?0x80000000u:0x7fffffffu),&parents[0],&parents[1]));
        check_true(ss_coordinates(&graph,raw!=0u?SS_RAW_COORDS:SS_DESIGN));unsigned count=2u;
        const int *values=raw!=0u?graph.external:hb_font_get_var_coords_normalized(graph.font,&count);check_equal(count,2u);
        check_equal(values[0],negative!=0u?-16384:16384);check_equal(values[1],negative!=0u?-16384:16384);
    }
    }}
    for(unsigned omitted=0u;omitted<2u;++omitted){
    it("normalizes the completed design array when input axes are omitted omitted=%u",omitted) {
        check_true(ss_create(&graph,1u,true,&parents[0],&parents[1]));
        /* Poison a present but excluded second element: short input must use its
         * fvar default, not adjacent caller bytes. Zero-length NULL is legal. */
        const float input[]={650.f,200.f};hb_font_set_var_coords_design(graph.font,omitted!=0u?NULL:input,omitted!=0u?0u:1u);
        unsigned count=0u;const int *normalized=hb_font_get_var_coords_normalized(graph.font,&count);check_equal(count,2u);
        check_equal(normalized[0],omitted!=0u?0:12288);check_equal(normalized[1],omitted!=0u?0:4096);
        const float *design=hb_font_get_var_coords_design(graph.font,&count);check_equal(count,2u);check_equal(design[0],omitted!=0u?400.f:650.f);check_equal(design[1],100.f);
    }
    }
    for(unsigned profile=0u;profile<3u;++profile){
    it("uses GDEF variation positioning and releases cached Font data on coordinate change profile=%u",profile) {
        unsigned regions=counts[profile];check_true(ss_create(&graph,regions,false,&parents[0],&parents[1]));check_true(ss_coordinates(&graph,SS_DESIGN));
        check_true(ss_shape(&graph,regions!=0u?64:0));size_t face_calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;
        check_true(ss_shape(&graph,regions!=0u?64:0));check_equal(parents[0].memory.calls,face_calls);check_equal(parents[1].memory.calls,font_calls);
        const float maximum[]={900.f,200.f};hb_font_set_var_coords_design(graph.font,maximum,2u);check_true(ss_shape(&graph,regions!=0u?128:0));
        size_t retained=parents[1].memory.used;hb_font_set_scale(graph.font,2048,2048);
        if(regions!=0u)check_less(parents[1].memory.used,retained);else check_equal(parents[1].memory.used,retained);
        check_true(ss_shape(&graph,regions!=0u?256:0));
    }
    for(unsigned domain=0u;domain<2u;++domain){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("rejects every observed GDEF shaping request without successful base positioning profile=%u domain=%u capacity=%u",profile,domain,capacity) {
        unsigned regions=counts[profile];check_true(ss_create(&graph,regions,false,&parents[0],&parents[1]));check_true(ss_coordinates(&graph,SS_DESIGN));
        size_t before=parents[domain].memory.calls;check_true(ss_shape(&graph,regions!=0u?64:0));size_t requests=parents[domain].memory.calls-before;ss_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){for(unsigned i=0u;i<2u;++i)parents[i].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_true(ss_create(&graph,regions,false,&parents[0],&parents[1]));check_true(ss_coordinates(&graph,SS_DESIGN));parents[domain].memory.fail_at=parents[domain].memory.calls+point;
            check_false(ss_shape(&graph,regions!=0u?64:0));check_false(hb_font_allocation_successful(graph.font));
            check_equal(parents[domain].memory.calls,parents[domain].memory.fail_at);size_t face_calls=parents[0].memory.calls,font_calls=parents[1].memory.calls;
            check_false(ss_shape(&graph,regions!=0u?64:0));check_equal(parents[0].memory.calls,face_calls);check_equal(parents[1].memory.calls,font_calls);ss_destroy(&graph);
        }
    }
    }}
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("admits the exact retained GDEF shaping peak and rejects one byte less profile=%u short=%u",profile,short_limit) {
        unsigned regions=counts[profile];check_true(ss_create(&graph,regions,false,&parents[0],&parents[0]));check_true(ss_coordinates(&graph,SS_DESIGN));
        parents[0].memory.peak=parents[0].memory.used;check_true(ss_shape(&graph,regions!=0u?64:0));size_t peak=parents[0].memory.peak;ss_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(ss_create(&graph,regions,false,&parents[0],&parents[0]));
        check_true(ss_coordinates(&graph,SS_DESIGN));parents[0].memory.limit=peak-short_limit;check_equal(ss_shape(&graph,regions!=0u?64:0),short_limit==0u);
        check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
    }
    }
    }
    it("keeps a zero-region GDEF cache logical while recreating shaper data") {
        check_true(ss_create(&graph,0u,false,&parents[0],&parents[1]));check_true(ss_coordinates(&graph,SS_DESIGN));check_true(ss_shape(&graph,0));
        hb_font_changed(graph.font);size_t calls=parents[1].memory.calls;check_true(ss_shape(&graph,0));check_equal(parents[1].memory.calls,calls);
    }
    it("charges all seventeen scalar slots in both the retained GDEF and temporary avar2 caches") {
        check_true(ss_create(&graph,1u,false,&parents[0],&parents[1]));check_true(ss_coordinates(&graph,SS_DESIGN));check_true(ss_shape(&graph,64));
        size_t retained=parents[1].memory.used;ss_destroy(&graph);
        check_true(ss_create(&graph,17u,false,&parents[0],&parents[1]));check_true(ss_coordinates(&graph,SS_DESIGN));check_true(ss_shape(&graph,64));
        check_equal(parents[1].memory.used,retained+16u*sizeof(int));ss_destroy(&graph);
        check_true(ss_create(&graph,1u,true,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;
        check_true(ss_coordinates(&graph,SS_RAW_COORDS));size_t temporary=parents[0].memory.peak-parents[0].memory.used;ss_destroy(&graph);
        check_true(ss_create(&graph,17u,true,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;
        check_true(ss_coordinates(&graph,SS_RAW_COORDS));check_equal(parents[0].memory.peak-parents[0].memory.used,temporary+16u*sizeof(int));
    }
    for(unsigned profile=0u;profile<3u;++profile){
    it("keeps concurrent Face normalizations independent through local descriptor destruction profile=%u",profile) {
        check_true(ss_create(&graph,counts[profile],true,&parents[0],&parents[1]));size_t retained=parents[0].memory.used;
        parents[0].gate=true;parents[0].entered=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(ss_worker){.graph=&graph,.normalize=true,.coordinate=counts[profile]!=0u?12288:8192};
            check_equal(cmeta_thread_create(&workers[i].thread,ss_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);check_true(workers[i].success);}
        check_equal(parents[0].entered,4u);check_equal(parents[0].memory.used,retained);
    }
    }
    for(unsigned profile=1u;profile<3u;++profile){
    it("releases concurrent GDEF cache publication losers in the original Font domain profile=%u",profile) {
        check_true(ss_create(&graph,counts[profile],false,&parents[0],&parents[1]));check_true(ss_coordinates(&graph,SS_DESIGN));check_true(ss_shape(&graph,64));
        size_t retained=parents[1].memory.used;hb_blob_destroy(graph.source);graph.source=NULL;hb_font_changed(graph.font);hb_font_make_immutable(graph.font);
        parents[1].gate=true;parents[1].entered=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(ss_worker){.graph=&graph,.offset=64};check_equal(cmeta_thread_create(&workers[i].thread,ss_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);check_true(workers[i].success);}
        check_equal(parents[1].entered,4u);check_equal(parents[1].memory.used,retained);
    }
    it("rejects concurrent GDEF candidate pressure within the original capacity profile=%u",profile) {
        check_true(ss_create(&graph,counts[profile],false,&parents[0],&parents[1]));check_true(ss_coordinates(&graph,SS_DESIGN));check_true(ss_shape(&graph,64));
        size_t capacity=parents[1].memory.used;hb_font_changed(graph.font);hb_font_make_immutable(graph.font);
        parents[1].memory.limit=capacity;parents[1].memory.peak=parents[1].memory.used;parents[1].memory.failure=STL_CAPACITY_EXCEEDED;
        parents[1].gate=true;parents[1].entered=0u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(ss_worker){.graph=&graph,.offset=64};check_equal(cmeta_thread_create(&workers[i].thread,ss_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
        check_equal(parents[1].entered,4u);check_false(hb_font_allocation_successful(graph.font));check_less_equal(parents[1].memory.peak,capacity);
        size_t calls=parents[1].memory.calls;check_false(ss_shape(&graph,64));check_equal(parents[1].memory.calls,calls);
    }
    }
}
