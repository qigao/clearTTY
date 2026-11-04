#include "context_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <cleartty/font.h>
#include <cleartty/font_language.h>
#include <cleartty/terminal.h>
#include <salts/thread.h>
#include <tinytest.h>

typedef struct font_lang_parent {allocation_probe memory;cmeta_mutex_t mutex;allocation_probe *font;size_t font_calls_at_failure;} font_lang_parent;
static stl_status font_lang_allocate(void *context,size_t bytes,void **out) {
    font_lang_parent *parent=context;cmeta_mutex_lock(&parent->mutex);stl_allocator allocator=allocation_probe_allocator(&parent->memory);
    stl_status status=allocator.allocate(allocator.context,bytes,out);if(status!=STL_OK && parent->font!=NULL)parent->font_calls_at_failure=parent->font->calls;cmeta_mutex_unlock(&parent->mutex);return status;
}
static void font_lang_free(void *context,void *storage,size_t bytes) {font_lang_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);cmeta_mutex_unlock(&parent->mutex);}
static stl_allocator font_lang_allocator(font_lang_parent *parent){return (stl_allocator){parent,font_lang_allocate,font_lang_free};}
static hb_language_storage_status_t font_lang_native_allocate(void *context,size_t bytes,void **out) {
    stl_status status=font_lang_allocate(context,bytes,out);return status==STL_OK?HB_LANGUAGE_STORAGE_OK:status==STL_CAPACITY_EXCEEDED?HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED:HB_LANGUAGE_STORAGE_OUT_OF_MEMORY;
}
typedef struct font_lang_worker {gty_font_language_owner *owner;cmeta_thread_t thread;gty_status status;} font_lang_worker;
static void font_lang_close_thread(void *context){font_lang_worker *worker=context;worker->status=gty_font_language_close(worker->owner);}

suite("actual Font process language admission") {
    static font_lang_parent parent;static allocation_probe fonts,clones;static gty_font_language_owner owner;
    static hb_language_allocator_t native;static bool native_active;static hb_blob_t *source;static vstr bytes;
    static gty_font *font,*clone;static gty_terminal terminal;static gty_render_state state;static font_lang_worker worker;
    static const gty_font_options options={16u,128u,128u,8u,true};
    before_each(){parent=(font_lang_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};cmeta_mutex_init(&parent.mutex);check_not_null(parent.mutex);fonts=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};clones=fonts;
        source=test_context_owner_font(false,5u,2u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(gty_terminal_init(gty_heap_allocator(),&terminal,1u,8u),GTY_OK);check_equal(gty_render_state_init(gty_heap_allocator(),&state,1u,8u),GTY_OK);
        check_equal(gty_terminal_feed(&terminal,(const uint8_t *)"AAAAA",5u),GTY_OK);size_t copied=0u;check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        native=(hb_language_allocator_t){&parent,font_lang_native_allocate,font_lang_free};}
    after_each(){if(worker.thread!=NULL){check_equal(cmeta_thread_join(&worker.thread),SALTS_OK);cmeta_thread_destroy(&worker.thread);}gty_font_destroy(clone);clone=NULL;gty_font_destroy(font);font=NULL;
        if(native_active){check_equal(hb_language_storage_close(&native),HB_LANGUAGE_STORAGE_OK);native_active=false;}check_equal(gty_font_language_close(&owner),GTY_OK);
        gty_render_state_destroy(&state);gty_terminal_destroy(&terminal);hb_blob_destroy(source);source=NULL;
        check_equal(parent.memory.used,(size_t)0u);check_equal(parent.memory.live,(size_t)0u);check_equal(fonts.used,(size_t)0u);check_equal(clones.used,(size_t)0u);cmeta_mutex_destroy(&parent.mutex);}
    it("requires valid empty owner and keeps occupied scope identity") {
        stl_allocator absent={0};check_equal(gty_font_language_open(absent,&owner),GTY_INVALID_ARGUMENT);check_equal(gty_font_language_open(font_lang_allocator(&parent),NULL),GTY_INVALID_ARGUMENT);
        check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),GTY_OK);size_t calls=parent.memory.calls;check_equal(calls,(size_t)2u);check_true(gty_font_language_active(&owner));
        check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),GTY_INVALID_STATE);check_equal(parent.memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=2u;++point){
    it("rolls back each default-language warm admission refusal capacity=%u point=%zu",capacity,point) {
        parent.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;parent.memory.fail_at=point;
        check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);check_false(gty_font_language_active(&owner));check_equal(parent.memory.calls,point);check_equal(parent.memory.used,(size_t)0u);
        check_equal(gty_font_language_status(),GTY_INVALID_STATE);parent.memory.fail_at=0u;check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),GTY_OK);
    }}}
    it("admits exact warm peak and rejects one byte short without a retained scope") {
        check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),GTY_OK);size_t peak=parent.memory.peak;check_equal(gty_font_language_close(&owner),GTY_OK);
        parent.memory=(allocation_probe){.limit=peak,.failure=STL_CAPACITY_EXCEEDED};check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),GTY_OK);check_equal(gty_font_language_close(&owner),GTY_OK);
        parent.memory=(allocation_probe){.limit=peak-1u,.failure=STL_CAPACITY_EXCEEDED};check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),GTY_CAPACITY_EXCEEDED);check_false(gty_font_language_active(&owner));check_equal(parent.memory.used,(size_t)0u);
    }
    it("retains the canonical scope independently after primary Font and source retirement") {
        check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),GTY_OK);check_equal(gty_font_create(allocation_probe_allocator(&fonts),bytes,&options,&font),GTY_OK);check_equal(gty_font_clone(allocation_probe_allocator(&clones),font,&clone),GTY_OK);
        hb_blob_destroy(source);source=NULL;gty_font_destroy(font);font=NULL;size_t calls=parent.memory.calls;
        gty_cell_text cells[16];size_t count=0u;check_equal(gty_font_build_row(clone,&state,0u,cells,16u,&count),GTY_OK);check_equal(count,(size_t)6u);check_equal(parent.memory.calls,calls);
        for(size_t i=0u;i<count;++i){check_equal(cells[i].glyph_w,8u);check_equal(cells[i].glyph_h,12u);}gty_font_destroy(clone);clone=NULL;check_equal(fonts.used,(size_t)0u);check_greater(parent.memory.used,(size_t)0u);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=2u;++point){
    it("stops cold segment-guess refusal before shape-plan admission and row publication capacity=%u point=%zu",capacity,point) {
        check_equal(hb_language_storage_open(&native),HB_LANGUAGE_STORAGE_OK);native_active=true;check_equal(parent.memory.calls,(size_t)0u);
        check_equal(gty_font_create(allocation_probe_allocator(&fonts),bytes,&options,&font),GTY_OK);check_equal(parent.memory.calls,(size_t)0u);parent.font=&fonts;
        parent.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;parent.memory.fail_at=point;
        gty_cell_text cells[16],untouched[16];memset(cells,0xa5,sizeof(cells));memcpy(untouched,cells,sizeof(cells));size_t count=99u;gty_status error=capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY;
        check_equal(gty_font_build_row(font,&state,0u,cells,16u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(parent.memory.calls,point);check_equal(fonts.calls,parent.font_calls_at_failure);size_t font_calls=fonts.calls;
        check_equal(gty_font_build_row(font,&state,0u,cells,16u,&count),error);check_equal(count,(size_t)0u);check_equal(fonts.calls,font_calls);check_equal(parent.memory.calls,point);
        bool present=true;check_equal(gty_font_has_codepoint(font,'A',&present),error);check_true(present);check_equal(gty_font_clone(allocation_probe_allocator(&clones),font,&clone),error);check_null(clone);check_equal(clones.calls,(size_t)0u);
    }}}
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("keeps exact global failure for healthy existing Fonts and rejects new admission capacity=%u",capacity) {
        check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),GTY_OK);check_equal(gty_font_create(allocation_probe_allocator(&fonts),bytes,&options,&font),GTY_OK);hb_language_t retained=hb_language_get_default();check_not_null(retained);
        parent.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;parent.memory.fail_at=parent.memory.calls+2u;check_null(hb_language_from_string("failed-new-language",-1));gty_status error=capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY;
        check_equal(gty_font_language_status(),error);check_not_null(hb_language_to_string(retained));size_t font_calls=fonts.calls,calls=parent.memory.calls;
        gty_cell_text cells[16],untouched[16];memset(cells,0xa5,sizeof(cells));memcpy(untouched,cells,sizeof(cells));size_t count=99u;
        check_equal(gty_font_build_row(font,&state,0u,cells,16u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(gty_font_create(allocation_probe_allocator(&clones),bytes,&options,&clone),error);check_null(clone);
        check_equal(gty_font_clone(allocation_probe_allocator(&clones),font,&clone),error);check_equal(clones.calls,(size_t)0u);check_equal(fonts.calls,font_calls);check_equal(parent.memory.calls,calls);
    }}
    it("closes the language scope on another thread after all Font borrowers finish") {
        check_equal(gty_font_language_open(font_lang_allocator(&parent),&owner),GTY_OK);check_equal(gty_font_create(allocation_probe_allocator(&fonts),bytes,&options,&font),GTY_OK);gty_font_destroy(font);font=NULL;
        worker=(font_lang_worker){.owner=&owner};check_equal(cmeta_thread_create(&worker.thread,font_lang_close_thread,&worker),SALTS_OK);check_equal(cmeta_thread_join(&worker.thread),SALTS_OK);cmeta_thread_destroy(&worker.thread);
        check_equal(worker.status,GTY_OK);check_false(gty_font_language_active(&owner));check_equal(parent.memory.used,(size_t)0u);check_equal(gty_font_language_status(),GTY_INVALID_STATE);
    }
}
