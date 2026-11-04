#include "unicode_font_fixture.h"
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>

static void *uo_allocate(void *context,size_t bytes) {stl_allocator allocator=allocation_probe_allocator(context);void *storage=NULL;
    return allocator.allocate(allocator.context,bytes,&storage)==STL_OK?storage:NULL;}
static hb_buffer_allocator_t uo_allocator(allocation_probe *probe) {return (hb_buffer_allocator_t){probe,uo_allocate,allocation_probe_deallocate};}
typedef struct uo_property {uint32_t scalar;hb_unicode_general_category_t category;hb_script_t script;unsigned combining;uint32_t mirror;} uo_property;
static const uo_property uo_properties[]={
    {'A',HB_UNICODE_GENERAL_CATEGORY_UPPERCASE_LETTER,HB_SCRIPT_LATIN,0u,'A'},
    {0x301u,HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK,HB_SCRIPT_INHERITED,230u,0x301u},
    {0x4e2du,HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER,HB_SCRIPT_HAN,0u,0x4e2du},
    {0x627u,HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER,HB_SCRIPT_ARABIC,0u,0x627u},
    {0x5d0u,HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER,HB_SCRIPT_HEBREW,0u,0x5d0u},
    {0x915u,HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER,HB_SCRIPT_DEVANAGARI,0u,0x915u},
    {0xac00u,HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER,HB_SCRIPT_HANGUL,0u,0xac00u},
    {0x1f600u,HB_UNICODE_GENERAL_CATEGORY_OTHER_SYMBOL,HB_SCRIPT_COMMON,0u,0x1f600u},
    {'(',HB_UNICODE_GENERAL_CATEGORY_OPEN_PUNCTUATION,HB_SCRIPT_COMMON,0u,')'},
    {0x1d400u,HB_UNICODE_GENERAL_CATEGORY_UPPERCASE_LETTER,HB_SCRIPT_COMMON,0u,0x1d400u}
};
static bool uo_value(hb_unicode_funcs_t *unicode,const uo_property *value) {
    return hb_unicode_general_category(unicode,value->scalar)==value->category && hb_unicode_script(unicode,value->scalar)==value->script &&
        (unsigned)hb_unicode_combining_class(unicode,value->scalar)==value->combining && hb_unicode_mirroring(unicode,value->scalar)==value->mirror;
}
static bool uo_normalization(hb_unicode_funcs_t *unicode) {hb_codepoint_t composed=0,a=0,b=0;
    return hb_unicode_compose(unicode,'e',0x301u,&composed) && composed==0xe9u && hb_unicode_decompose(unicode,0xe9u,&a,&b) && a=='e' && b==0x301u;}
typedef struct uo_custom {unsigned calls,destroyed;} uo_custom;
static hb_script_t uo_script(hb_unicode_funcs_t *funcs,hb_codepoint_t scalar,void *context) {(void)funcs;(void)scalar;++((uo_custom *)context)->calls;return HB_SCRIPT_GREEK;}
static void uo_custom_destroy(void *context) {++((uo_custom *)context)->destroyed;}
typedef struct uo_worker {hb_unicode_funcs_t *unicode;bool success;cmeta_thread_t thread;} uo_worker;
static void uo_run(void *context) {uo_worker *worker=context;worker->success=true;
    for(unsigned repeat=0u;repeat<64u;++repeat){hb_unicode_funcs_t *reference=hb_unicode_funcs_reference(worker->unicode);
        for(unsigned i=0u;i<sizeof(uo_properties)/sizeof(uo_properties[0]);++i)if(!uo_value(reference,&uo_properties[i]))worker->success=false;
        if(!uo_normalization(reference))worker->success=false;hb_unicode_funcs_destroy(reference);}}
static void uo_release_run(void *context) {uo_worker *worker=context;worker->success=uo_normalization(worker->unicode);
    hb_unicode_funcs_destroy(worker->unicode);worker->unicode=NULL;}

suite("selected buffer Unicode ownership and normalization") {
    static allocation_probe memory,other;static hb_buffer_t *buffer,*copy;static hb_unicode_funcs_t *unicode,*child;static uo_custom custom;
    static hb_blob_t *source;static hb_face_t *face;static hb_font_t *font;static uo_worker workers[4];
    before_each() {memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};other=memory;custom=(uo_custom){0};}
    after_each() {
        for(unsigned i=0u;i<4u;++i)if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
        hb_unicode_funcs_destroy(child);child=NULL;hb_unicode_funcs_destroy(unicode);unicode=NULL;hb_buffer_destroy(copy);copy=NULL;hb_buffer_destroy(buffer);buffer=NULL;
        hb_font_destroy(font);font=NULL;hb_face_destroy(face);face=NULL;hb_blob_destroy(source);source=NULL;
        check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);check_equal(other.used,(size_t)0u);check_equal(other.live,(size_t)0u);
    }
    for(unsigned i=0u;i<sizeof(uo_properties)/sizeof(uo_properties[0]);++i){
    it("queries authored multilingual properties through the selected immutable provider sample=%u",i) {
        hb_buffer_allocator_t allocator=uo_allocator(&memory);buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        unicode=hb_unicode_funcs_reference(hb_buffer_get_unicode_funcs(buffer));check_true(hb_unicode_funcs_is_immutable(unicode));
        check_true(unicode!=hb_unicode_funcs_get_default());check_equal(memory.calls,(size_t)2u);memory.fail_at=memory.calls+1u;
        check_true(uo_value(unicode,&uo_properties[i]));check_true(uo_normalization(unicode));check_equal(memory.calls,(size_t)2u);
    }
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=2u;++point){
    it("rejects every selected buffer or UCD object admission without publishing a substitute capacity=%u point=%zu",capacity,point) {
        memory.fail_at=point;memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        hb_buffer_allocator_t allocator=uo_allocator(&memory);buffer=hb_buffer_create_with_allocator(&allocator);check_null(buffer);
        check_equal(memory.calls,point);check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
    }
    }}
    for(unsigned short_limit=0u;short_limit<2u;++short_limit){
    it("charges the actual buffer plus retained Unicode peak and rejects one byte less short=%u",short_limit) {
        hb_buffer_allocator_t allocator=uo_allocator(&memory);buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);size_t peak=memory.peak;
        hb_buffer_destroy(buffer);buffer=NULL;memory=(allocation_probe){.limit=peak-short_limit,.failure=STL_CAPACITY_EXCEEDED};
        buffer=hb_buffer_create_with_allocator(&allocator);check_equal(buffer!=NULL,short_limit==0u);check_less_equal(memory.peak,memory.limit);
    }
    }
    it("retains original descriptor storage after its buffer and input descriptor retire") {
        hb_buffer_allocator_t allocator=uo_allocator(&memory);buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        unicode=hb_unicode_funcs_reference(hb_buffer_get_unicode_funcs(buffer));memset(&allocator,0,sizeof(allocator));
        hb_buffer_destroy(buffer);buffer=NULL;check_greater(memory.used,(size_t)0u);check_equal(memory.live,(size_t)1u);
        check_true(uo_normalization(unicode));check_true(uo_value(unicode,&uo_properties[2]));hb_unicode_funcs_destroy(unicode);unicode=NULL;check_equal(memory.used,(size_t)0u);
    }
    it("restores its own admitted default on reset and NULL selection without new allocation") {
        hb_buffer_allocator_t allocator=uo_allocator(&memory);buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        unicode=hb_unicode_funcs_reference(hb_buffer_get_unicode_funcs(buffer));child=hb_unicode_funcs_create(NULL);check_true(child!=hb_unicode_funcs_get_empty());
        hb_unicode_funcs_set_script_func(child,uo_script,&custom,uo_custom_destroy);hb_buffer_set_unicode_funcs(buffer,child);
        check_equal(hb_unicode_script(hb_buffer_get_unicode_funcs(buffer),'A'),HB_SCRIPT_GREEK);check_equal(custom.calls,1u);
        size_t calls=memory.calls;memory.fail_at=calls+1u;hb_buffer_set_unicode_funcs(buffer,NULL);check_true(hb_buffer_get_unicode_funcs(buffer)==unicode);
        hb_buffer_set_unicode_funcs(buffer,child);hb_buffer_reset(buffer);check_true(hb_buffer_get_unicode_funcs(buffer)==unicode);
        check_true(uo_normalization(hb_buffer_get_unicode_funcs(buffer)));check_equal(memory.calls,calls);
        hb_unicode_funcs_destroy(child);child=NULL;check_equal(custom.destroyed,1u);
    }
    it("keeps current Unicode identity for similar buffers and an independent reset default") {
        hb_buffer_allocator_t allocator=uo_allocator(&memory);buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        unicode=hb_unicode_funcs_reference(hb_buffer_get_unicode_funcs(buffer));copy=hb_buffer_create_similar(buffer);check_not_null(copy);
        check_true(hb_buffer_get_unicode_funcs(copy)==unicode);hb_buffer_destroy(buffer);buffer=NULL;check_true(uo_normalization(hb_buffer_get_unicode_funcs(copy)));
        size_t calls=memory.calls;hb_buffer_reset(copy);check_true(hb_buffer_get_unicode_funcs(copy)!=unicode);check_true(uo_normalization(hb_buffer_get_unicode_funcs(copy)));check_equal(memory.calls,calls);
    }
    it("retains selected parent callbacks through an independently allocated derived provider") {
        hb_buffer_allocator_t allocator=uo_allocator(&memory);buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        child=hb_unicode_funcs_create(hb_buffer_get_unicode_funcs(buffer));check_true(child!=hb_unicode_funcs_get_empty());
        hb_buffer_destroy(buffer);buffer=NULL;check_equal(memory.live,(size_t)1u);check_true(uo_normalization(child));
        hb_unicode_funcs_set_script_func(child,uo_script,&custom,uo_custom_destroy);check_equal(hb_unicode_script(child,'A'),HB_SCRIPT_GREEK);
        hb_unicode_funcs_destroy(child);child=NULL;check_equal(custom.destroyed,1u);check_equal(memory.used,(size_t)0u);
    }
    for(unsigned composite=0u;composite<2u;++composite){
    it("uses owned Unicode callbacks for actual OT composition or decomposition composite=%u",composite) {
        source=test_unicode_font(composite!=0u);check_not_null(source);face=hb_face_create(source,0u);check_true(face!=hb_face_get_empty());
        const hb_face_allocator_t font_allocator={&other,uo_allocate,allocation_probe_deallocate};font=hb_font_create_with_allocator(face,&font_allocator);check_not_null(font);
        const hb_buffer_allocator_t allocator=uo_allocator(&memory);
        buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);hb_buffer_set_direction(buffer,HB_DIRECTION_LTR);hb_buffer_set_script(buffer,HB_SCRIPT_LATIN);
        const uint32_t decomposed[]={'e',0x301u},composed[]={0xe9u};hb_buffer_add_utf32(buffer,composite!=0u?decomposed:composed,composite!=0u?2:1,0u,composite!=0u?2:1);
        const char *shapers[]={"ot",NULL};check_true(hb_shape_full(font,buffer,NULL,0u,shapers));unsigned count=0u;
        const hb_glyph_info_t *info=hb_buffer_get_glyph_infos(buffer,&count);check_equal(count,composite!=0u?1u:2u);check_equal(info[0].codepoint,composite!=0u?3u:2u);check_equal(info[0].cluster,0u);
        if(composite==0u){check_equal(info[1].codepoint,4u);check_equal(info[1].cluster,0u);const hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(buffer,NULL);check_equal(positions[1].x_advance,0);}
    }
    }
    it("shares only immutable queries and atomic references across concurrent readers") {
        const hb_buffer_allocator_t allocator=uo_allocator(&memory);buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        unicode=hb_unicode_funcs_reference(hb_buffer_get_unicode_funcs(buffer));hb_buffer_destroy(buffer);buffer=NULL;size_t calls=memory.calls;
        for(unsigned i=0u;i<4u;++i){workers[i]=(uo_worker){.unicode=unicode};check_equal(cmeta_thread_create(&workers[i].thread,uo_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);check_true(workers[i].success);}
        check_equal(memory.calls,calls);check_equal(memory.live,(size_t)1u);
    }
    it("releases the last retained Unicode reference through the original context on another thread") {
        const hb_buffer_allocator_t allocator=uo_allocator(&memory);buffer=hb_buffer_create_with_allocator(&allocator);check_not_null(buffer);
        unicode=hb_unicode_funcs_reference(hb_buffer_get_unicode_funcs(buffer));hb_buffer_destroy(buffer);buffer=NULL;check_equal(memory.live,(size_t)1u);
        workers[0]=(uo_worker){.unicode=unicode};check_equal(cmeta_thread_create(&workers[0].thread,uo_release_run,&workers[0]),SALTS_OK);
        unicode=NULL; /* Successful thread admission transfers the retained reference. */
        check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_true(workers[0].success);
        check_null(workers[0].unicode);check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
    }
}
