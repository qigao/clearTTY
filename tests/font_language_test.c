#include "context_owner_font_fixture.h"
#include "allocation_fixture.h"
#include <cleartty/font.h>
#include <cleartty/font_language.h>
#include <cleartty/terminal.h>
#include <threads/threads.h>
#include <tinytest.h>

typedef struct font_lang_parent {allocation_probe memory;sync_mutex_t mutex;allocation_probe *font;size_t font_calls_at_failure;} font_lang_parent;
static stl_status font_lang_allocate(void *context,size_t bytes,void **out) {
    font_lang_parent *parent=context;sync_mutex_lock(&parent->mutex);stl_allocator allocator=allocation_probe_allocator(&parent->memory);
    stl_status status=allocator.allocate(allocator.context,bytes,out);if(status!=STL_OK && parent->font!=NULL)parent->font_calls_at_failure=parent->font->calls;sync_mutex_unlock(&parent->mutex);return status;
}
static void font_lang_free(void *context,void *storage,size_t bytes) {font_lang_parent *parent=context;sync_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);sync_mutex_unlock(&parent->mutex);}
static stl_allocator font_lang_allocator(font_lang_parent *parent){return (stl_allocator){parent,font_lang_allocate,font_lang_free};}
static hb_language_storage_status_t font_lang_native_allocate(void *context,size_t bytes,void **out) {
    stl_status status=font_lang_allocate(context,bytes,out);return status==STL_OK?HB_LANGUAGE_STORAGE_OK:status==STL_CAPACITY_EXCEEDED?HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED:HB_LANGUAGE_STORAGE_OUT_OF_MEMORY;
}
typedef struct font_lang_worker {cleartty_font_language_owner *owner;sync_thread_t thread;cleartty_status status;} font_lang_worker;
static void font_lang_close_thread(void *context){font_lang_worker *worker=context;worker->status=cleartty_font_language_close(worker->owner);}

suite("actual Font process language admission") {
    static font_lang_parent parent;static allocation_probe fonts,clones;static cleartty_font_language_owner owner;
    static hb_language_allocator_t native;static bool native_active;static hb_blob_t *source;static vstr bytes;
    static cleartty_font *font,*clone;static cleartty_terminal terminal;static cleartty_render_state state;static font_lang_worker worker;
    static const cleartty_font_options options={16u,128u,128u,8u,true};
    before_each(){parent=(font_lang_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};sync_mutex_init(&parent.mutex);check_not_null(parent.mutex);fonts=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};clones=fonts;
        source=test_context_owner_font(false,5u,2u);check_not_null(source);unsigned length=0u;const char *data=hb_blob_get_data(source,&length);bytes=vstr_from_buf(data,length);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,1u,8u),CLEARTTY_OK);check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,1u,8u),CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)"AAAAA",5u),CLEARTTY_OK);size_t copied=0u;check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK);
        native=(hb_language_allocator_t){&parent,font_lang_native_allocate,font_lang_free};}
    after_each(){if(worker.thread!=NULL){check_equal(sync_thread_join(&worker.thread),SALTS_OK);sync_thread_destroy(&worker.thread);}cleartty_font_destroy(clone);clone=NULL;cleartty_font_destroy(font);font=NULL;
        if(native_active){check_equal(hb_language_storage_close(&native),HB_LANGUAGE_STORAGE_OK);native_active=false;}check_equal(cleartty_font_language_close(&owner),CLEARTTY_OK);
        cleartty_render_state_destroy(&state);cleartty_terminal_destroy(&terminal);hb_blob_destroy(source);source=NULL;
        check_equal(parent.memory.used,(size_t)0u);check_equal(parent.memory.live,(size_t)0u);check_equal(fonts.used,(size_t)0u);check_equal(clones.used,(size_t)0u);sync_mutex_destroy(&parent.mutex);}
    it("requires valid empty owner and keeps occupied scope identity") {
        stl_allocator absent={0};check_equal(cleartty_font_language_open(absent,&owner),CLEARTTY_INVALID_ARGUMENT);check_equal(cleartty_font_language_open(font_lang_allocator(&parent),NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),CLEARTTY_OK);size_t calls=parent.memory.calls;check_equal(calls,(size_t)2u);check_true(cleartty_font_language_active(&owner));
        check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),CLEARTTY_INVALID_STATE);check_equal(parent.memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=2u;++point){
    it("rolls back each default-language warm admission refusal capacity=%u point=%zu",capacity,point) {
        parent.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;parent.memory.fail_at=point;
        check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);check_false(cleartty_font_language_active(&owner));check_equal(parent.memory.calls,point);check_equal(parent.memory.used,(size_t)0u);
        check_equal(cleartty_font_language_status(),CLEARTTY_INVALID_STATE);parent.memory.fail_at=0u;check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),CLEARTTY_OK);
    }}}
    it("admits exact warm peak and rejects one byte short without a retained scope") {
        check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),CLEARTTY_OK);size_t peak=parent.memory.peak;check_equal(cleartty_font_language_close(&owner),CLEARTTY_OK);
        parent.memory=(allocation_probe){.limit=peak,.failure=STL_CAPACITY_EXCEEDED};check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),CLEARTTY_OK);check_equal(cleartty_font_language_close(&owner),CLEARTTY_OK);
        parent.memory=(allocation_probe){.limit=peak-1u,.failure=STL_CAPACITY_EXCEEDED};check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),CLEARTTY_CAPACITY_EXCEEDED);check_false(cleartty_font_language_active(&owner));check_equal(parent.memory.used,(size_t)0u);
    }
    it("retains the canonical scope independently after primary Font and source retirement") {
        check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),CLEARTTY_OK);check_equal(cleartty_font_create(allocation_probe_allocator(&fonts),bytes,&options,&font),CLEARTTY_OK);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),CLEARTTY_OK);
        hb_blob_destroy(source);source=NULL;cleartty_font_destroy(font);font=NULL;size_t calls=parent.memory.calls;
        cleartty_cell_text cells[16];size_t count=0u;check_equal(cleartty_font_build_row(clone,&state,0u,cells,16u,&count),CLEARTTY_OK);check_equal(count,(size_t)6u);check_equal(parent.memory.calls,calls);
        for(size_t i=0u;i<count;++i){check_equal(cells[i].glyph_w,8u);check_equal(cells[i].glyph_h,12u);}cleartty_font_destroy(clone);clone=NULL;check_equal(fonts.used,(size_t)0u);check_greater(parent.memory.used,(size_t)0u);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=2u;++point){
    it("stops cold segment-guess refusal before shape-plan admission and row publication capacity=%u point=%zu",capacity,point) {
        check_equal(hb_language_storage_open(&native),HB_LANGUAGE_STORAGE_OK);native_active=true;check_equal(parent.memory.calls,(size_t)0u);
        check_equal(cleartty_font_create(allocation_probe_allocator(&fonts),bytes,&options,&font),CLEARTTY_OK);check_equal(parent.memory.calls,(size_t)0u);parent.font=&fonts;
        parent.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;parent.memory.fail_at=point;
        cleartty_cell_text cells[16],untouched[16];memset(cells,0xa5,sizeof(cells));memcpy(untouched,cells,sizeof(cells));size_t count=99u;cleartty_status error=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,16u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(parent.memory.calls,point);check_equal(fonts.calls,parent.font_calls_at_failure);size_t font_calls=fonts.calls;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,16u,&count),error);check_equal(count,(size_t)0u);check_equal(fonts.calls,font_calls);check_equal(parent.memory.calls,point);
        bool present=true;check_equal(cleartty_font_has_codepoint(font,'A',&present),error);check_true(present);check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),error);check_null(clone);check_equal(clones.calls,(size_t)0u);
    }}}
    for(unsigned capacity=0u;capacity<2u;++capacity){
    it("keeps exact global failure for healthy existing Fonts and rejects new admission capacity=%u",capacity) {
        check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),CLEARTTY_OK);check_equal(cleartty_font_create(allocation_probe_allocator(&fonts),bytes,&options,&font),CLEARTTY_OK);hb_language_t retained=hb_language_get_default();check_not_null(retained);
        parent.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;parent.memory.fail_at=parent.memory.calls+2u;check_null(hb_language_from_string("failed-new-language",-1));cleartty_status error=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
        check_equal(cleartty_font_language_status(),error);check_not_null(hb_language_to_string(retained));size_t font_calls=fonts.calls,calls=parent.memory.calls;
        cleartty_cell_text cells[16],untouched[16];memset(cells,0xa5,sizeof(cells));memcpy(untouched,cells,sizeof(cells));size_t count=99u;
        check_equal(cleartty_font_build_row(font,&state,0u,cells,16u,&count),error);check_equal(count,(size_t)0u);check_equal(cells,untouched,sizeof(cells));check_equal(cleartty_font_create(allocation_probe_allocator(&clones),bytes,&options,&clone),error);check_null(clone);
        check_equal(cleartty_font_clone(allocation_probe_allocator(&clones),font,&clone),error);check_equal(clones.calls,(size_t)0u);check_equal(fonts.calls,font_calls);check_equal(parent.memory.calls,calls);
    }}
    it("closes the language scope on another thread after all Font borrowers finish") {
        check_equal(cleartty_font_language_open(font_lang_allocator(&parent),&owner),CLEARTTY_OK);check_equal(cleartty_font_create(allocation_probe_allocator(&fonts),bytes,&options,&font),CLEARTTY_OK);cleartty_font_destroy(font);font=NULL;
        worker=(font_lang_worker){.owner=&owner};check_equal(sync_thread_create(&worker.thread,font_lang_close_thread,&worker),SALTS_OK);check_equal(sync_thread_join(&worker.thread),SALTS_OK);sync_thread_destroy(&worker.thread);
        check_equal(worker.status,CLEARTTY_OK);check_false(cleartty_font_language_active(&owner));check_equal(parent.memory.used,(size_t)0u);check_equal(cleartty_font_language_status(),CLEARTTY_INVALID_STATE);
    }
}
