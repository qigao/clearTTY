#include "bitmap_font_fixture.h"
#include "allocation_fixture.h"
#include <tinytest.h>

static void *fp_allocate(void *context,size_t bytes) {
    stl_allocator allocator=allocation_probe_allocator(context);void *storage=NULL;
    return allocator.allocate(allocator.context,bytes,&storage)==STL_OK?storage:NULL;
}
static hb_face_allocator_t fp_allocator(allocation_probe *probe) {
    return (hb_face_allocator_t){probe,fp_allocate,allocation_probe_deallocate};
}
/* Authored one-axis fvar over the existing authored five-glyph SFNT. No system
 * font discovery or downloaded asset participates in these ownership tests. */
static hb_blob_t *fp_source(void) {
    hb_blob_t *base=test_bitmap_font(TEST_BITMAP_MONO,false,false),*result=NULL;
    hb_face_t *input=hb_face_create(base,0u),*builder=hb_face_builder_create();
    hb_tag_t tags[64];unsigned count=64u;
    if(hb_face_get_table_tags(input,0u,&count,tags)>64u)goto done;
    for(unsigned i=0u;i<count;++i) {
        hb_blob_t *table=hb_face_reference_table(input,tags[i]);
        bool ok=hb_face_builder_add_table(builder,tags[i],table);hb_blob_destroy(table);if(!ok)goto done;
    }
    uint8_t fvar[44]={0};test_bitmap_u32(fvar,0x00010000u);test_bitmap_u16(fvar+4u,16u);
    test_bitmap_u16(fvar+6u,2u);test_bitmap_u16(fvar+8u,1u);test_bitmap_u16(fvar+10u,20u);
    test_bitmap_u16(fvar+12u,1u);test_bitmap_u16(fvar+14u,8u);test_bitmap_u32(fvar+16u,HB_TAG('w','g','h','t'));
    test_bitmap_u32(fvar+20u,100u<<16u);test_bitmap_u32(fvar+24u,400u<<16u);
    test_bitmap_u32(fvar+28u,900u<<16u);test_bitmap_u16(fvar+34u,256u);
    test_bitmap_u16(fvar+36u,257u);test_bitmap_u32(fvar+40u,650u<<16u);
    if(test_bitmap_table(builder,HB_TAG('f','v','a','r'),fvar,sizeof(fvar)))result=hb_face_reference_blob(builder);
done:
    hb_face_destroy(builder);hb_face_destroy(input);hb_blob_destroy(base);return result;
}
static void fp_coordinates(hb_font_t *font,unsigned kind) {
    if(kind==0u){const float value=650.0f;hb_font_set_var_coords_design(font,&value,1u);}
    else if(kind==1u){const int value=8192;hb_font_set_var_coords_normalized(font,&value,1u);}
    else if(kind==2u){const hb_variation_t value={HB_TAG('w','g','h','t'),650.0f};hb_font_set_variations(font,&value,1u);}
    else hb_font_set_var_named_instance(font,0u);
}
static hb_segment_properties_t fp_properties(void) {
    hb_segment_properties_t props=HB_SEGMENT_PROPERTIES_DEFAULT;props.direction=HB_DIRECTION_LTR;
    props.script=HB_SCRIPT_LATIN;return props;
}
static hb_shape_plan_t *fp_plan(hb_face_t *face,bool cached,hb_feature_t *features,unsigned count) {
    hb_segment_properties_t props=fp_properties();const char *shapers[]={"ot",NULL};
    return cached?hb_shape_plan_create_cached(face,&props,features,count,shapers):
        hb_shape_plan_create(face,&props,features,count,shapers);
}
typedef struct fp_callback {unsigned destroyed,calls;hb_codepoint_t glyph;} fp_callback;
static hb_bool_t fp_nominal(hb_font_t *font,void *data,hb_codepoint_t cp,hb_codepoint_t *glyph,void *context) {
    (void)font;(void)data;(void)cp;fp_callback *probe=context;++probe->calls;*glyph=probe->glyph;return true;
}
static hb_bool_t fp_nominal_without_data(hb_font_t *font,void *data,hb_codepoint_t cp,hb_codepoint_t *glyph,void *context) {
    (void)font;(void)data;(void)cp;(void)context;*glyph=7u;return true;
}
static void fp_destroy(void *context) {++((fp_callback *)context)->destroyed;}
static unsigned fp_null_destroyed;
static void fp_destroy_null(void *context) {if(context!=NULL)abort();++fp_null_destroyed;}
typedef struct fp_nested {allocation_probe *outer,*inner;bool entered,success;} fp_nested;
static void *fp_nested_allocate(void *context,size_t bytes) {
    fp_nested *probe=context;
    if(!probe->entered){probe->entered=true;hb_face_allocator_t allocator=fp_allocator(probe->inner);
        hb_font_funcs_t *funcs=hb_font_funcs_create_with_allocator(&allocator);probe->success=funcs!=NULL;hb_font_funcs_destroy(funcs);}
    return fp_allocate(probe->outer,bytes);
}
static void fp_nested_deallocate(void *context,void *storage,size_t bytes) {
    fp_nested *probe=context;allocation_probe_deallocate(probe->outer,storage,bytes);
}

suite("HarfBuzz selected Font and plan storage") {
    static allocation_probe memory,other;
    static hb_blob_t *source;
    static hb_face_t *face,*replacement;
    static hb_font_t *font,*child,*reference;
    static hb_font_funcs_t *funcs;
    static hb_shape_plan_t *plan,*second;
    static hb_buffer_t *buffer;
    static fp_callback first,incoming,last;
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};other=memory;
        source=fp_source();check_not_null(source);face=hb_face_create(source,0u);
        check_true(face!=hb_face_get_empty());check_equal(hb_ot_var_get_axis_count(face),1u);
        first=(fp_callback){.glyph=9u};incoming=(fp_callback){.glyph=11u};last=(fp_callback){.glyph=13u};fp_null_destroyed=0u;
    }
    after_each() {
        hb_buffer_destroy(buffer);buffer=NULL;
        hb_shape_plan_destroy(second);second=NULL;hb_shape_plan_destroy(plan);plan=NULL;
        hb_font_destroy(child);child=NULL;hb_font_destroy(reference);reference=NULL;hb_font_destroy(font);font=NULL;
        hb_font_funcs_destroy(funcs);funcs=NULL;hb_face_destroy(replacement);replacement=NULL;
        hb_face_destroy(face);face=NULL;hb_blob_destroy(source);source=NULL;
        check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        check_equal(other.used,(size_t)0u);check_equal(other.live,(size_t)0u);
    }
    for(unsigned invalid=0u;invalid<5u;++invalid) {
    it("requires an admitted face and complete Font descriptor kind=%u",invalid) {
        hb_face_allocator_t allocator=fp_allocator(&memory);
        if(invalid==2u)allocator.allocate=NULL;if(invalid==3u)allocator.deallocate=NULL;
        font=hb_font_create_with_allocator(invalid==0u?NULL:invalid==1u?hb_face_get_empty():face,invalid==4u?NULL:&allocator);
        check_null(font);check_equal(memory.calls,(size_t)0u);check_false(hb_font_allocation_successful(font));
    }
    }
    for(unsigned invalid=0u;invalid<3u;++invalid) {
    it("requires both callback-storage allocator operations kind=%u",invalid) {
        hb_face_allocator_t allocator=fp_allocator(&memory);
        if(invalid==0u)allocator.allocate=NULL;if(invalid==1u)allocator.deallocate=NULL;
        funcs=hb_font_funcs_create_with_allocator(invalid==2u?NULL:&allocator);
        check_null(funcs);check_equal(memory.calls,(size_t)0u);check_false(hb_font_funcs_allocation_successful(funcs));
    }
    }
    it("copies the Font descriptor and retains exact object payload and coordinate extents") {
        hb_face_allocator_t allocator=fp_allocator(&memory);font=hb_font_create_with_allocator(face,&allocator);
        check_not_null(font);memset(&allocator,0,sizeof(allocator));check_true(hb_font_allocation_successful(font));
        unsigned count=0u;const float *coords=hb_font_get_var_coords_design(font,&count);check_equal(count,1u);check_equal(coords[0],400.0f);
        reference=hb_font_reference(font);size_t retained=memory.used;hb_font_destroy(font);font=NULL;
        check_equal(memory.used,retained);hb_font_destroy(reference);reference=NULL;check_equal(memory.used,(size_t)0u);
    }
    it("rejects every observed Font construction refusal and releases its partial graph") {
        hb_face_allocator_t allocator=fp_allocator(&memory);font=hb_font_create_with_allocator(face,&allocator);
        check_not_null(font);size_t requests=memory.calls;check_greater_equal(requests,(size_t)4u);hb_font_destroy(font);font=NULL;
        for(size_t point=1u;point<=requests;++point) {
            memory.calls=0u;memory.fail_at=point;font=hb_font_create_with_allocator(face,&allocator);
            check_null(font);check_equal(memory.calls,point);check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
        }
    }
    it("returns NULL on the callback object refusal without a substitute") {
        hb_face_allocator_t allocator=fp_allocator(&memory);memory.fail_at=1u;
        funcs=hb_font_funcs_create_with_allocator(&allocator);check_null(funcs);check_equal(memory.calls,(size_t)1u);
    }
    for(size_t point=1u;point<=2u;++point) {
    it("consumes refused callback data once and stops both array domains point=%zu",point) {
        hb_face_allocator_t allocator=fp_allocator(&memory);funcs=hb_font_funcs_create_with_allocator(&allocator);check_not_null(funcs);
        memory.fail_at=memory.calls+point;hb_font_funcs_set_nominal_glyph_func(funcs,fp_nominal,&incoming,fp_destroy);
        check_false(hb_font_funcs_allocation_successful(funcs));check_equal(incoming.destroyed,1u);check_equal(memory.calls,memory.fail_at);
        hb_font_funcs_set_nominal_glyph_func(funcs,fp_nominal,&last,fp_destroy);
        check_equal(last.destroyed,1u);check_equal(memory.calls,memory.fail_at);
    }
    }
    it("retains the installed callback obligation when replacement admission refuses") {
        hb_face_allocator_t allocator=fp_allocator(&memory);funcs=hb_font_funcs_create_with_allocator(&allocator);check_not_null(funcs);
        hb_font_funcs_set_nominal_glyph_func(funcs,fp_nominal_without_data,NULL,fp_destroy_null);
        memory.fail_at=memory.calls+1u;hb_font_funcs_set_nominal_glyph_func(funcs,fp_nominal,&incoming,fp_destroy);
        check_false(hb_font_funcs_allocation_successful(funcs));check_equal(incoming.destroyed,1u);check_equal(fp_null_destroyed,0u);
        font=hb_font_create(face);hb_font_set_funcs(font,funcs,NULL,NULL);check_false(hb_font_allocation_successful(font));
        hb_codepoint_t glyph=0u;check_true(hb_font_get_nominal_glyph(font,'M',&glyph));check_equal(glyph,7u);
        hb_font_funcs_destroy(funcs);funcs=NULL;hb_font_destroy(font);font=NULL;check_equal(fp_null_destroyed,1u);
    }
    it("retains function-table ownership across references replacement and immutable refusal") {
        hb_face_allocator_t allocator=fp_allocator(&memory);funcs=hb_font_funcs_create_with_allocator(&allocator);check_not_null(funcs);
        memset(&allocator,0,sizeof(allocator));hb_font_funcs_set_nominal_glyph_func(funcs,fp_nominal,&first,fp_destroy);
        hb_font_funcs_set_nominal_glyph_func(funcs,fp_nominal,&incoming,fp_destroy);check_equal(first.destroyed,1u);
        hb_font_funcs_make_immutable(funcs);size_t calls=memory.calls;
        hb_font_funcs_set_nominal_glyph_func(funcs,fp_nominal,&last,fp_destroy);check_equal(last.destroyed,1u);check_equal(memory.calls,calls);
        font=hb_font_create(face);hb_font_set_funcs(font,funcs,NULL,NULL);hb_font_funcs_destroy(funcs);funcs=NULL;
        check_equal(incoming.destroyed,0u);hb_codepoint_t glyph=0u;check_true(hb_font_get_nominal_glyph(font,'M',&glyph));check_equal(glyph,11u);
        hb_font_destroy(font);font=NULL;check_equal(incoming.destroyed,1u);check_equal(memory.used,(size_t)0u);
    }
    for(unsigned kind=0u;kind<4u;++kind) {for(size_t point=1u;point<=2u;++point) {
    it("keeps both committed coordinate arrays on refusal and never retries kind=%u point=%zu",kind,point) {
        hb_face_allocator_t allocator=fp_allocator(&memory);font=hb_font_create_with_allocator(face,&allocator);check_not_null(font);
        unsigned count=0u;const float *old_design=hb_font_get_var_coords_design(font,&count);check_equal(count,1u);
        const int *old_normalized=hb_font_get_var_coords_normalized(font,&count);
        size_t retained=memory.used;memory.fail_at=memory.calls+point;fp_coordinates(font,kind);
        check_false(hb_font_allocation_successful(font));check_equal(memory.calls,memory.fail_at);check_equal(memory.used,retained);
        check_true(hb_font_get_var_coords_design(font,&count)==old_design);check_equal(old_design[0],400.0f);
        check_true(hb_font_get_var_coords_normalized(font,&count)==old_normalized);check_equal(old_normalized[0],0);
        check_equal(hb_font_get_var_named_instance(font),HB_FONT_NO_VAR_NAMED_INSTANCE);
        fp_coordinates(font,kind);hb_font_set_var_named_instance(font,0u);hb_ot_font_set_funcs(font);child=hb_font_create_sub_font(font);
        check_equal(hb_font_get_var_named_instance(font),HB_FONT_NO_VAR_NAMED_INSTANCE);
        check_true(child==hb_font_get_empty());check_equal(memory.calls,memory.fail_at);
    }
    }}
    it("commits the named-instance identity and coordinate arrays together") {
        hb_face_allocator_t allocator=fp_allocator(&memory);font=hb_font_create_with_allocator(face,&allocator);check_not_null(font);
        check_equal(hb_ot_var_get_named_instance_count(face),1u);fp_coordinates(font,3u);
        check_true(hb_font_allocation_successful(font));check_equal(hb_font_get_var_named_instance(font),0u);
        unsigned count=0u;const float *coords=hb_font_get_var_coords_design(font,&count);check_equal(count,1u);check_equal(coords[0],650.0f);
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("charges old and candidate coordinate arrays at the exact peak short=%u",short_limit) {
        hb_face_allocator_t allocator=fp_allocator(&memory);font=hb_font_create_with_allocator(face,&allocator);check_not_null(font);
        memory.peak=memory.used;fp_coordinates(font,0u);check_true(hb_font_allocation_successful(font));size_t peak=memory.peak;
        hb_font_destroy(font);font=NULL;memory.limit=peak-short_limit;font=hb_font_create_with_allocator(face,&allocator);check_not_null(font);
        fp_coordinates(font,0u);check_equal(hb_font_allocation_successful(font),short_limit==0u);
        unsigned count=0u;const float *coords=hb_font_get_var_coords_design(font,&count);check_equal(count,1u);
        check_equal(coords[0],short_limit!=0u?400.0f:650.0f);
    }
    }
    it("inherits the selected parent domain and retains parent coordinates through child lifetime") {
        hb_face_allocator_t allocator=fp_allocator(&memory);font=hb_font_create_with_allocator(face,&allocator);check_not_null(font);fp_coordinates(font,0u);
        child=hb_font_create_sub_font(font);check_true(child!=hb_font_get_empty());check_true(hb_font_allocation_successful(child));
        unsigned count=0u;const float *values=hb_font_get_var_coords_design(child,&count);check_equal(count,1u);check_equal(values[0],650.0f);
        hb_font_destroy(font);font=NULL;check_greater(memory.used,(size_t)0u);hb_font_destroy(child);child=NULL;check_equal(memory.used,(size_t)0u);
    }
    for(size_t point=1u;point<=3u;++point) {
    it("never publishes a partial selected child after object or coordinate refusal point=%zu",point) {
        hb_face_allocator_t allocator=fp_allocator(&memory);font=hb_font_create_with_allocator(face,&allocator);check_not_null(font);
        size_t retained=memory.used;memory.fail_at=memory.calls+point;child=hb_font_create_sub_font(font);
        check_true(child==hb_font_get_empty());check_equal(memory.calls,memory.fail_at);check_equal(memory.used,retained);
        check_true(hb_font_allocation_successful(font));
    }
    }
    it("keeps the original Font storage owner when changing its referenced face") {
        hb_face_allocator_t allocator=fp_allocator(&memory);font=hb_font_create_with_allocator(face,&allocator);check_not_null(font);
        replacement=hb_face_create(source,0u);hb_font_set_face(font,replacement);hb_face_destroy(face);face=NULL;
        hb_face_destroy(replacement);replacement=NULL;size_t calls=memory.calls;fp_coordinates(font,0u);
        check_true(hb_font_allocation_successful(font));check_equal(memory.calls,calls+2u);
        hb_font_destroy(font);font=NULL;check_equal(memory.used,(size_t)0u);
    }
    for(unsigned invalid=0u;invalid<4u;++invalid) {
    it("rejects plan properties and spans before any selected request kind=%u",invalid) {
        hb_face_destroy(face);hb_face_allocator_t allocator=fp_allocator(&memory);face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);
        hb_segment_properties_t props=fp_properties();if(invalid==1u)props.direction=HB_DIRECTION_INVALID;
        size_t calls=memory.calls;plan=hb_shape_plan_create2(face,invalid==0u?NULL:&props,NULL,invalid==2u?1u:0u,NULL,invalid==3u?1u:0u,NULL);
        second=hb_shape_plan_create_cached2(face,invalid==0u?NULL:&props,NULL,invalid==2u?1u:0u,NULL,invalid==3u?1u:0u,NULL);
        check_true(plan==hb_shape_plan_get_empty());check_true(second==hb_shape_plan_get_empty());check_equal(memory.calls,calls);
    }
    }
    for(size_t point=1u;point<=2u;++point) {
    it("rejects plan-object and copied-feature-key refusal without another request point=%zu",point) {
        hb_face_destroy(face);hb_face_allocator_t allocator=fp_allocator(&memory);face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);
        plan=fp_plan(face,false,NULL,0u);check_true(plan!=hb_shape_plan_get_empty());hb_shape_plan_destroy(plan);plan=NULL;
        hb_feature_t feature={HB_TAG('l','i','g','a'),1u,HB_FEATURE_GLOBAL_START,HB_FEATURE_GLOBAL_END};
        memory.fail_at=memory.calls+point;plan=fp_plan(face,true,&feature,1u);
        check_true(plan==hb_shape_plan_get_empty());check_false(hb_face_allocation_successful(face));check_equal(memory.calls,memory.fail_at);
        second=fp_plan(face,true,&feature,1u);check_true(second==hb_shape_plan_get_empty());check_equal(memory.calls,memory.fail_at);
    }
    }
    for(unsigned cached=0u;cached<2u;++cached) {
    it("copies feature keys and destroys retained plans after their borrowed Face cached=%u",cached) {
        hb_face_destroy(face);hb_face_allocator_t allocator=fp_allocator(&memory);face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);
        hb_feature_t feature={HB_TAG('l','i','g','a'),1u,HB_FEATURE_GLOBAL_START,HB_FEATURE_GLOBAL_END};
        plan=fp_plan(face,cached!=0u,&feature,1u);check_true(plan!=hb_shape_plan_get_empty());feature.value=0u;
        if(cached!=0u){hb_feature_t original={HB_TAG('l','i','g','a'),1u,HB_FEATURE_GLOBAL_START,HB_FEATURE_GLOBAL_END};
            second=fp_plan(face,true,&original,1u);check_true(second==plan);}
        else second=hb_shape_plan_reference(plan);
        buffer=hb_buffer_create();hb_buffer_add_utf8(buffer,"M",1,0u,1);hb_segment_properties_t props=fp_properties();hb_buffer_set_segment_properties(buffer,&props);
        font=hb_font_create(face);hb_ot_font_set_funcs(font);
        check_true(hb_shape_plan_execute(plan,font,buffer,NULL,0u));check_equal(hb_buffer_get_length(buffer),1u);
        hb_font_destroy(font);font=NULL;hb_face_destroy(face);face=NULL;check_greater(memory.used,(size_t)0u);
        hb_shape_plan_destroy(plan);plan=NULL;check_greater(memory.used,(size_t)0u);
        hb_shape_plan_destroy(second);second=NULL;check_equal(memory.used,(size_t)0u);
    }
    }
    it("releases copied keys and object storage for an unsupported requested shaper") {
        hb_face_destroy(face);hb_face_allocator_t allocator=fp_allocator(&memory);face=hb_face_create_with_allocator(source,0u,&allocator);check_not_null(face);
        plan=fp_plan(face,false,NULL,0u);check_true(plan!=hb_shape_plan_get_empty());hb_shape_plan_destroy(plan);plan=NULL;
        size_t retained=memory.used;hb_segment_properties_t props=fp_properties();const char *shapers[]={"unsupported",NULL};
        const hb_feature_t feature={HB_TAG('l','i','g','a'),1u,HB_FEATURE_GLOBAL_START,HB_FEATURE_GLOBAL_END};
        plan=hb_shape_plan_create(face,&props,&feature,1u,shapers);check_true(plan==hb_shape_plan_get_empty());
        check_true(hb_face_allocation_successful(face));check_equal(memory.used,retained);
    }
    for(unsigned refusal=0u;refusal<2u;++refusal) {
    it("isolates nested callback-table construction from Font admission refusal=%u",refusal) {
        static fp_nested nested;nested=(fp_nested){.outer=&memory,.inner=&other};other.fail_at=refusal!=0u?1u:0u;
        const hb_face_allocator_t allocator={&nested,fp_nested_allocate,fp_nested_deallocate};font=hb_font_create_with_allocator(face,&allocator);
        check_not_null(font);check_true(nested.entered);check_equal(nested.success,refusal==0u);check_equal(other.used,(size_t)0u);
    }
    }
}
