#include "plan_storage_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

static bool ps_nested_query(void *context);
typedef struct ps_parent {allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;bool gate;unsigned entered;void *nested;bool nested_entered,nested_ok;bool watch_rehash,saw_rehash_overlap;} ps_parent;
static void *ps_allocate(void *context,size_t bytes) {ps_parent *parent=context;cmeta_mutex_lock(&parent->mutex);void *storage=NULL;
    stl_allocator allocator=allocation_probe_allocator(&parent->memory);stl_status status=allocator.allocate(allocator.context,bytes,&storage);
    /* The pinned trivial feature-index entry has three32-bit words. Observe an
     * actual admitted512-slot candidate while its256-slot predecessor is live. */
    if(parent->watch_rehash && status==STL_OK && bytes==512u*3u*sizeof(uint32_t))
        for(unsigned i=0u;i<ALLOCATION_TEST_BLOCKS;++i)if(parent->memory.blocks[i].data!=NULL && parent->memory.blocks[i].bytes==256u*3u*sizeof(uint32_t))parent->saw_rehash_overlap=true;
    if(parent->gate){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    void *nested=parent->nested!=NULL && !parent->nested_entered?parent->nested:NULL;if(nested!=NULL)parent->nested_entered=true;
    cmeta_mutex_unlock(&parent->mutex);if(nested!=NULL)parent->nested_ok=ps_nested_query(nested);return status==STL_OK?storage:NULL;}
static void ps_deallocate(void *context,void *storage,size_t bytes) {ps_parent *parent=context;cmeta_mutex_lock(&parent->mutex);
    allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static hb_face_allocator_t ps_allocator(ps_parent *parent) {return (hb_face_allocator_t){parent,ps_allocate,ps_deallocate};}
typedef struct ps_graph {hb_blob_t *source;hb_face_t *face;hb_font_t *font;hb_shape_plan_t *plan;hb_buffer_t *buffer;unsigned profile,extras;hb_feature_t features[132];hb_segment_properties_t properties;} ps_graph;
static void ps_destroy(ps_graph *graph) {hb_shape_plan_destroy(graph->plan);hb_buffer_destroy(graph->buffer);hb_font_destroy(graph->font);hb_face_destroy(graph->face);hb_blob_destroy(graph->source);*graph=(ps_graph){0};}
static bool ps_create_script(ps_graph *graph,unsigned profile,unsigned extras,bool required,ps_parent *face,ps_parent *font,hb_script_t script) {
    graph->profile=profile;graph->extras=extras;graph->properties=(hb_segment_properties_t){HB_DIRECTION_LTR,script,HB_LANGUAGE_INVALID,NULL,NULL};
    graph->source=script==HB_SCRIPT_LATIN?test_plan_storage_font(profile,extras,required,true,graph->features):
        test_plan_storage_font_script(profile,extras,required,true,graph->features,script==HB_SCRIPT_DEVANAGARI?HB_TAG('d','e','v','2'):HB_TAG('D','F','L','T'));
    if(graph->source==NULL)return false;
    hb_face_allocator_t allocator=ps_allocator(face);graph->face=hb_face_create_with_allocator(graph->source,0u,&allocator);if(graph->face==NULL)return false;
    allocator=ps_allocator(font);graph->font=hb_font_create_with_allocator(graph->face,&allocator);if(graph->font==NULL)return false;
    hb_codepoint_t glyph=0u;if(!hb_font_get_nominal_glyph(graph->font,'A',&glyph) || glyph!=2u || hb_font_get_glyph_h_advance(graph->font,2u)!=512)return false;
    if(hb_font_get_glyph_h_advance(graph->font,4u)!=512)return false;
    hb_ot_layout_table_get_lookup_count(graph->face,HB_OT_TAG_GSUB);hb_ot_layout_table_get_lookup_count(graph->face,HB_OT_TAG_GPOS);
    graph->buffer=hb_buffer_create();return graph->buffer!=hb_buffer_get_empty() && hb_font_allocation_successful(graph->font);}
static bool ps_create(ps_graph *graph,unsigned profile,unsigned extras,bool required,ps_parent *face,ps_parent *font) {
    return ps_create_script(graph,profile,extras,required,face,font,HB_SCRIPT_LATIN);}
static bool ps_plan(ps_graph *graph,bool cached,unsigned features) {const char *shapers[]={"ot",NULL};hb_shape_plan_destroy(graph->plan);
    graph->plan=cached?hb_shape_plan_create_cached(graph->face,&graph->properties,graph->features,features,shapers):hb_shape_plan_create(graph->face,&graph->properties,graph->features,features,shapers);
    return graph->plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(graph->face);}
typedef struct ps_nested {unsigned profile,refusal;ps_parent *parent;} ps_nested;
static bool ps_nested_query(void *context) {ps_nested *nested=context;ps_graph graph={0};
    bool ok=ps_create(&graph,nested->profile,64u,false,nested->parent,nested->parent);
    if(ok && nested->refusal!=0u){nested->parent->memory.fail_at=nested->parent->memory.calls+1u;nested->parent->memory.failure=nested->refusal==1u?STL_OUT_OF_MEMORY:STL_CAPACITY_EXCEEDED;}
    if(ok)ok=ps_plan(&graph,false,graph.extras);ps_destroy(&graph);return ok;}
static bool ps_validate(ps_graph *graph) {hb_tag_t tags[256];unsigned count=256u,total=hb_ot_shape_plan_get_feature_tags(graph->plan,0u,&count,tags);
    if(total!=count || count>256u)return false;for(unsigned i=1u;i<count;++i)if(tags[i-1u]>=tags[i])return false;
    for(unsigned i=0u;i<graph->extras;++i){unsigned found=0u;for(unsigned j=0u;j<count;++j)if(tags[j]==test_plan_tag(i))++found;if(found!=1u)return false;}
    hb_set_t *lookups=hb_set_create();hb_ot_shape_plan_collect_lookups(graph->plan,graph->profile==TEST_LOOKUP_LIGATURE?HB_OT_TAG_GSUB:HB_OT_TAG_GPOS,lookups);
    bool ok=hb_set_allocation_successful(lookups) && hb_set_get_population(lookups)==1u && hb_set_has(lookups,0u);hb_set_destroy(lookups);return ok;}
static bool ps_shape(ps_graph *graph,unsigned count,bool enabled) {hb_buffer_clear_contents(graph->buffer);hb_buffer_set_segment_properties(graph->buffer,&graph->properties);hb_buffer_add_utf8(graph->buffer,"AA",2,0,2);
    if(!hb_shape_plan_execute(graph->plan,graph->font,graph->buffer,graph->features,count))return false;
    unsigned length=0u;hb_glyph_info_t *info=hb_buffer_get_glyph_infos(graph->buffer,&length);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(graph->buffer,NULL);
    if(enabled && graph->profile==TEST_LOOKUP_LIGATURE)return length==1u && info[0].codepoint==4u && positions[0].x_advance==512;
    return length==2u && info[0].codepoint==2u && info[1].codepoint==2u && positions[0].x_advance==((enabled && graph->profile!=TEST_LOOKUP_LIGATURE)?448:512) && positions[1].x_advance==512;
}
typedef struct ps_worker {ps_graph *graph;hb_shape_plan_t *plan;cmeta_thread_t thread;bool success,release;} ps_worker;
static void ps_run(void *context) {ps_worker *worker=context;
    if(worker->release){worker->success=ps_validate(worker->graph);ps_destroy(worker->graph);return;}
    const char *shapers[]={"ot",NULL};ps_graph *graph=worker->graph;worker->plan=hb_shape_plan_create_cached(graph->face,&graph->properties,graph->features,graph->extras,shapers);
    worker->success=worker->plan!=hb_shape_plan_get_empty() && hb_face_allocation_successful(graph->face);}

suite("selected OT plan maps and builders") {
    static ps_parent parents[2];static ps_graph graph;static ps_worker workers[4];
    const unsigned counts[]={0u,1u,9u,64u,129u};
    before_each(){for(unsigned i=0u;i<2u;++i){parents[i]=(ps_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};
        cmeta_mutex_init(&parents[i].mutex);check_not_null(parents[i].mutex);cmeta_cond_init(&parents[i].condition);check_not_null(parents[i].condition);}}
    after_each(){for(unsigned i=0u;i<2u;++i)if(parents[i].mutex!=NULL){cmeta_mutex_lock(&parents[i].mutex);parents[i].gate=false;if(parents[i].condition!=NULL)cmeta_cond_broadcast(&parents[i].condition);cmeta_mutex_unlock(&parents[i].mutex);}
        for(unsigned i=0u;i<4u;++i){if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}hb_shape_plan_destroy(workers[i].plan);workers[i].plan=NULL;}
        ps_destroy(&graph);for(unsigned i=0u;i<2u;++i){check_equal(parents[i].memory.used,(size_t)0u);check_equal(parents[i].memory.live,(size_t)0u);cmeta_cond_destroy(&parents[i].condition);cmeta_mutex_destroy(&parents[i].mutex);}}
    const hb_script_t scripts[]={HB_SCRIPT_ARABIC,HB_SCRIPT_KHMER,HB_SCRIPT_DEVANAGARI};
    for(unsigned script=0u;script<sizeof(scripts)/sizeof(scripts[0]);++script){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("consumes each multi-pause script builder refusal script=%u capacity=%u",script,capacity) {
        check_true(ps_create_script(&graph,TEST_LOOKUP_LIGATURE,9u,true,&parents[0],&parents[1],scripts[script]));size_t before=parents[0].memory.calls;
        check_true(ps_plan(&graph,false,graph.extras));check_true(ps_validate(&graph));size_t requests=parents[0].memory.calls-before;check_greater(requests,(size_t)8u);ps_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(ps_create_script(&graph,TEST_LOOKUP_LIGATURE,9u,true,&parents[0],&parents[1],scripts[script]));parents[0].memory.fail_at=parents[0].memory.calls+point;
            info("script request %zu of %zu, absolute refusal %zu",point,requests,parents[0].memory.fail_at);check_false(ps_plan(&graph,false,graph.extras));check_false(hb_face_allocation_successful(graph.face));
            check_equal(parents[0].memory.calls,parents[0].memory.fail_at);ps_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);}
    }
    }}
    for(unsigned profile=0u;profile<TEST_LOOKUP_PROFILES;++profile){
    for(unsigned c=0u;c<sizeof(counts)/sizeof(counts[0]);++c){for(unsigned cached=0u;cached<2u;++cached){
    it("preserves authored feature tags duplicate-map precedence and real output profile=%u count=%u cached=%u",profile,counts[c],cached) {
        check_true(ps_create(&graph,profile,counts[c],false,&parents[0],&parents[1]));parents[0].watch_rehash=counts[c]==64u;
        check_true(ps_plan(&graph,cached!=0u,graph.extras));if(counts[c]==64u)check_true(parents[0].saw_rehash_overlap);check_true(ps_validate(&graph));check_true(ps_shape(&graph,graph.extras,true));
        if(cached!=0u){size_t calls=parents[0].memory.calls;workers[0].plan=hb_shape_plan_reference(graph.plan);check_true(ps_plan(&graph,true,graph.extras));check_equal((void *)graph.plan,(void *)workers[0].plan);check_equal(parents[0].memory.calls,calls);hb_shape_plan_destroy(workers[0].plan);workers[0].plan=NULL;}
    }
    }}
    for(unsigned cached=0u;cached<2u;++cached){for(unsigned capacity=0u;capacity<2u;++capacity){
    it("stops each plan builder vector or colliding feature-map refusal profile=%u cached=%u capacity=%u",profile,cached,capacity) {
        check_true(ps_create(&graph,profile,64u,false,&parents[0],&parents[1]));size_t before=parents[0].memory.calls;check_true(ps_plan(&graph,cached!=0u,graph.extras));size_t requests=parents[0].memory.calls-before;
        check_greater(requests,(size_t)8u);ps_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(ps_create(&graph,profile,64u,false,&parents[0],&parents[1]));parents[0].memory.fail_at=parents[0].memory.calls+point;
            info("plan request %zu of %zu, absolute refusal %zu",point,requests,parents[0].memory.fail_at);check_false(ps_plan(&graph,cached!=0u,graph.extras));
            check_equal((void *)graph.plan,(void *)hb_shape_plan_get_empty());check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            size_t calls=parents[0].memory.calls;check_false(ps_plan(&graph,true,graph.extras));check_equal(parents[0].memory.calls,calls);ps_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);
        }
    }
    }}
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("consumes feature-info shrink refusal for many duplicate user features profile=%u capacity=%u",profile,capacity) {
        check_true(ps_create(&graph,profile,129u,false,&parents[0],&parents[1]));
        for(unsigned i=0u;i<129u;++i)graph.features[i]=(hb_feature_t){test_plan_tag(0u),1u,HB_FEATURE_GLOBAL_START,HB_FEATURE_GLOBAL_END};
        size_t before=parents[0].memory.calls;check_true(ps_plan(&graph,false,129u));size_t requests=parents[0].memory.calls-before;graph.extras=1u;
        check_true(ps_validate(&graph));check_true(ps_shape(&graph,129u,true));ps_destroy(&graph);
        for(size_t point=1u;point<=requests;++point){parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
            check_true(ps_create(&graph,profile,129u,false,&parents[0],&parents[1]));for(unsigned i=0u;i<129u;++i)graph.features[i]=(hb_feature_t){test_plan_tag(0u),1u,HB_FEATURE_GLOBAL_START,HB_FEATURE_GLOBAL_END};
            parents[0].memory.fail_at=parents[0].memory.calls+point;info("duplicate request %zu of %zu, absolute refusal %zu",point,requests,parents[0].memory.fail_at);
            check_false(ps_plan(&graph,false,129u));check_false(hb_face_allocation_successful(graph.face));check_equal(parents[0].memory.calls,parents[0].memory.fail_at);
            ps_destroy(&graph);check_equal(parents[0].memory.used,(size_t)0u);
        }
    }
    }
    for(unsigned cached=0u;cached<2u;++cached){for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges builder retained and old plus candidate peaks profile=%u cached=%u short=%u",profile,cached,short_limit) {
        check_true(ps_create(&graph,profile,64u,false,&parents[0],&parents[1]));parents[0].memory.peak=parents[0].memory.used;check_true(ps_plan(&graph,cached!=0u,graph.extras));size_t peak=parents[0].memory.peak;ps_destroy(&graph);
        parents[0].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parents[1].memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};check_true(ps_create(&graph,profile,64u,false,&parents[0],&parents[1]));
        check_greater(peak,parents[0].memory.used);parents[0].memory.peak=parents[0].memory.used;parents[0].memory.limit=peak-short_limit;check_equal(ps_plan(&graph,cached!=0u,graph.extras),short_limit==0u);check_less_equal(parents[0].memory.peak,parents[0].memory.limit);
        if(short_limit==0u)check_true(ps_validate(&graph));
    }
    }}
    for(unsigned cached=0u;cached<2u;++cached){
    it("retains plan vectors and original descriptor after Face and Font retirement profile=%u cached=%u",profile,cached) {
        check_true(ps_create(&graph,profile,129u,false,&parents[0],&parents[1]));check_true(ps_plan(&graph,cached!=0u,graph.extras));check_true(ps_validate(&graph));
        memset(graph.features,0,sizeof(graph.features));hb_font_destroy(graph.font);graph.font=NULL;hb_face_destroy(graph.face);graph.face=NULL;hb_blob_destroy(graph.source);graph.source=NULL;
        check_true(ps_validate(&graph));check_greater(parents[0].memory.used,(size_t)0u);hb_shape_plan_destroy(graph.plan);graph.plan=NULL;check_equal(parents[0].memory.used,(size_t)0u);
    }
    }
    for(unsigned range=0u;range<3u;++range){
    it("preserves duplicate global and range overrides profile=%u range=%u",profile,range) {
        check_true(ps_create(&graph,profile,0u,false,&parents[0],&parents[1]));hb_tag_t tag=test_plan_original(profile);
        graph.features[0]=(hb_feature_t){tag,0u,HB_FEATURE_GLOBAL_START,HB_FEATURE_GLOBAL_END};unsigned n=1u;
        if(range!=0u){graph.features[1]=(hb_feature_t){tag,1u,range==1u?0u:1u,2u};n=2u;}
        check_true(ps_plan(&graph,false,n));check_true(ps_shape(&graph,n,range==1u));
    }
    }
    it("keeps required feature lookup even when user requests it disabled profile=%u",profile) {
        check_true(ps_create(&graph,profile,0u,true,&parents[0],&parents[1]));graph.features[0]=(hb_feature_t){test_plan_original(profile),0u,HB_FEATURE_GLOBAL_START,HB_FEATURE_GLOBAL_END};
        check_true(ps_plan(&graph,false,1u));check_true(ps_validate(&graph));check_true(ps_shape(&graph,1u,true));
    }
    it("destroys final plan arrays on another thread after Face retirement profile=%u",profile) {
        check_true(ps_create(&graph,profile,64u,false,&parents[0],&parents[1]));check_true(ps_plan(&graph,false,graph.extras));hb_font_destroy(graph.font);graph.font=NULL;hb_face_destroy(graph.face);graph.face=NULL;
        workers[0]=(ps_worker){.graph=&graph,.release=true};check_equal(cmeta_thread_create(&workers[0].thread,ps_run,&workers[0]),SALTS_OK);check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);
        check_true(workers[0].success);check_equal(parents[0].memory.used,(size_t)0u);
    }
    for(unsigned refusal=0u;refusal<3u;++refusal){
    it("isolates a nested actual plan builder owner and refusal profile=%u refusal=%u",profile,refusal) {
        check_true(ps_create(&graph,profile,64u,false,&parents[0],&parents[1]));static ps_nested nested;nested=(ps_nested){profile,refusal,&parents[1]};
        size_t retained=parents[1].memory.used;parents[0].nested=&nested;check_true(ps_plan(&graph,false,graph.extras));check_true(ps_validate(&graph));
        check_true(parents[0].nested_entered);check_equal(parents[0].nested_ok,refusal==0u);check_equal(parents[1].memory.used,retained);check_true(hb_face_allocation_successful(graph.face));
    }
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("releases concurrent cached-plan candidates and fences failure profile=%u refusal=%u",profile,refusal) {
        check_true(ps_create(&graph,profile,64u,false,&parents[0],&parents[1]));parents[0].gate=true;if(refusal!=0u)parents[0].memory.fail_at=parents[0].memory.calls+1u;
        for(unsigned i=0u;i<4u;++i){workers[i]=(ps_worker){.graph=&graph};check_equal(cmeta_thread_create(&workers[i].thread,ps_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);if(refusal==0u)check_true(workers[i].success);}
        check_equal(parents[0].entered,4u);check_equal(hb_face_allocation_successful(graph.face)!=0,refusal==0u);
        if(refusal==0u)for(unsigned i=1u;i<4u;++i)check_equal((void *)workers[i].plan,(void *)workers[0].plan);
        size_t calls=parents[0].memory.calls;check_equal(ps_plan(&graph,true,graph.extras),refusal==0u);check_equal(parents[0].memory.calls,calls);
    }
    }
    }
}
