#include <hb.h>
#include <hb-ot.h>
#include "allocation_fixture.h"
#include <salts/thread.h>
#include <tinytest.h>
#include <locale.h>

typedef struct lang_parent {
    allocation_probe memory;cmeta_mutex_t mutex;cmeta_cond_t condition;
    size_t first_request,gate_bytes;unsigned entered;
    bool gate,refuse,nested,nested_entered,nested_ok,nil_success,closing_probe,closing_seen;
} lang_parent;
static hb_language_storage_status_t lang_allocate(void *context,size_t bytes,void **out) {
    lang_parent *parent=context;cmeta_mutex_lock(&parent->mutex);*out=NULL;
    if(parent->first_request==0u)parent->first_request=bytes;
    bool gated=parent->gate && bytes==parent->gate_bytes;
    if(gated && parent->refuse && parent->entered==0u)parent->memory.fail_at=parent->memory.calls+1u;
    stl_status status;
    if(parent->nil_success){++parent->memory.calls;status=STL_OK;}
    else {stl_allocator allocator=allocation_probe_allocator(&parent->memory);status=allocator.allocate(allocator.context,bytes,out);}
    if(gated){++parent->entered;if(parent->entered==4u){parent->gate=false;cmeta_cond_broadcast(&parent->condition);}while(parent->gate)cmeta_cond_wait(&parent->condition,&parent->mutex);}
    bool nested=parent->nested && !parent->nested_entered;if(nested)parent->nested_entered=true;cmeta_mutex_unlock(&parent->mutex);
    if(nested)parent->nested_ok=hb_language_from_string("nested-from-allocator",-1)!=HB_LANGUAGE_INVALID;
    if(status==STL_OK)return HB_LANGUAGE_STORAGE_OK;
    return status==STL_CAPACITY_EXCEEDED?HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED:HB_LANGUAGE_STORAGE_OUT_OF_MEMORY;
}
static void lang_deallocate(void *context,void *storage,size_t bytes) {
    lang_parent *parent=context;cmeta_mutex_lock(&parent->mutex);allocation_probe_deallocate(&parent->memory,storage,bytes);
    bool probe=parent->closing_probe && !parent->closing_seen;if(probe)parent->closing_seen=true;cmeta_mutex_unlock(&parent->mutex);
    if(probe)parent->nested_ok=hb_language_from_string("must-not-admit-during-close",-1)==HB_LANGUAGE_INVALID && hb_language_storage_status()==HB_LANGUAGE_STORAGE_INVALID_STATE;
}
static hb_language_allocator_t lang_allocator(lang_parent *parent){return (hb_language_allocator_t){parent,lang_allocate,lang_deallocate};}
typedef struct lang_worker {cmeta_thread_t thread;hb_language_t language;hb_language_allocator_t allocator;bool close;hb_language_storage_status_t status;} lang_worker;
static void lang_run(void *context){lang_worker *worker=context;if(worker->close)worker->status=hb_language_storage_close(&worker->allocator);else worker->language=hb_language_from_string("same-race-key",-1);}

suite("selected process language storage") {
    group("selected process language storage") {
    static lang_parent parent;static hb_language_allocator_t allocator;static bool active;static lang_worker workers[4];
    before_each(){parent=(lang_parent){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};cmeta_mutex_init(&parent.mutex);check_not_null(parent.mutex);cmeta_cond_init(&parent.condition);check_not_null(parent.condition);
        allocator=lang_allocator(&parent);check_equal(hb_language_storage_open(&allocator),HB_LANGUAGE_STORAGE_OK);active=true;}
    after_each(){if(parent.mutex!=NULL){cmeta_mutex_lock(&parent.mutex);parent.gate=false;if(parent.condition!=NULL)cmeta_cond_broadcast(&parent.condition);cmeta_mutex_unlock(&parent.mutex);}
        for(unsigned i=0u;i<4u;++i)if(workers[i].thread!=NULL){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
        if(active){check_equal(hb_language_storage_close(&allocator),HB_LANGUAGE_STORAGE_OK);active=false;}check_equal(parent.memory.used,(size_t)0u);check_equal(parent.memory.live,(size_t)0u);cmeta_cond_destroy(&parent.condition);cmeta_mutex_destroy(&parent.mutex);}
    it("opens without allocation and preserves empty-input semantics") {
        check_equal(parent.memory.calls,(size_t)0u);check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_OK);
        check_null(hb_language_from_string(NULL,-1));check_null(hb_language_from_string("",-1));check_null(hb_language_from_string("en",0));check_equal(parent.memory.calls,(size_t)0u);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=4u;++point){
    it("preserves nullable reverse conversion on every intern refusal capacity=%u point=%zu",capacity,point) {
        parent.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;parent.memory.fail_at=point;
        hb_script_t script=HB_SCRIPT_INVALID;hb_language_t language=HB_LANGUAGE_INVALID;
        hb_ot_tags_to_script_and_language(HB_TAG('D','F','L','T'),HB_TAG('E','N','G',' '),&script,&language);
        check_equal(script,hb_ot_tag_to_script(HB_TAG('D','F','L','T')));check_null(language);
        check_equal(parent.memory.calls,point);check_equal(parent.memory.live,point<=2u?(size_t)0u:(size_t)2u);
        check_equal(hb_language_storage_status(),capacity!=0u?HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED:HB_LANGUAGE_STORAGE_OUT_OF_MEMORY);
        hb_ot_tags_to_script_and_language(HB_TAG('d','e','v','a'),HB_TAG('M','A','R',' '),NULL,&language);
        check_null(language);check_equal(parent.memory.calls,point);
    }}}
    it("preserves the first failure when converting a previously interned language") {
        hb_language_t retained=hb_ot_tag_to_language(HB_TAG('E','N','G',' '));check_not_null(retained);
        parent.memory.fail_at=parent.memory.calls+1u;check_null(hb_language_from_string("force-terminal-error",-1));size_t calls=parent.memory.calls;
        hb_script_t script=HB_SCRIPT_INVALID;hb_language_t language=retained;
        hb_ot_tags_to_script_and_language(HB_TAG('D','F','L','T'),HB_TAG('E','N','G',' '),&script,&language);
        check_null(language);check_equal(hb_language_to_string(retained),"en");check_equal(parent.memory.calls,calls);
        check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_OUT_OF_MEMORY);
    }
    it("rejects reverse conversion after explicit close without restoring the heap") {
        check_equal(hb_language_storage_close(&allocator),HB_LANGUAGE_STORAGE_OK);active=false;size_t calls=parent.memory.calls;
        hb_script_t script=HB_SCRIPT_INVALID;hb_language_t language=HB_LANGUAGE_INVALID;
        hb_ot_tags_to_script_and_language(HB_TAG('D','F','L','T'),HB_TAG('E','N','G',' '),&script,&language);
        check_null(language);check_equal(parent.memory.calls,calls);check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_INVALID_STATE);
    }
    for(unsigned kind=0u;kind<6u;++kind){
    it("preserves exact reverse mappings canonical identity and tag round trips kind=%u",kind) {
        /* Native private-subtag parsing flips the reserved DFLT tag to dflt. */
        static const struct {const char *script,*tag,*expected,*roundtrip;} cases[]={
            {"DFLT","ENG","en-x-hbsc-44464c54","dflt"},{"latn","ENG","en","latn"},
            {"deva","MAR","mr-x-hbsc-64657661","deva"},{"dev2","MAR","mr-x-hbsc-64657632","dev2"},
            {"dev3","MAR","mr","dev3"},{"qaa","QTZ0","x-hbot-51545a30-hbsc-71616120","qaa"}};
        hb_tag_t script_tag=hb_tag_from_string(cases[kind].script,-1),language_tag=hb_tag_from_string(cases[kind].tag,-1);
        hb_script_t script=HB_SCRIPT_INVALID;hb_language_t language=HB_LANGUAGE_INVALID;
        hb_ot_tags_to_script_and_language(script_tag,language_tag,&script,&language);check_not_null(language);
        check_equal(hb_language_to_string(language),cases[kind].expected);check_equal(script,hb_ot_tag_to_script(script_tag));
        hb_tag_t scripts[HB_OT_MAX_TAGS_PER_SCRIPT],languages[HB_OT_MAX_TAGS_PER_LANGUAGE];
        unsigned script_count=HB_OT_MAX_TAGS_PER_SCRIPT,language_count=HB_OT_MAX_TAGS_PER_LANGUAGE;
        hb_ot_tags_from_script_and_language(script,language,&script_count,scripts,&language_count,languages);
        check_greater(script_count,0u);check_greater(language_count,0u);check_equal(scripts[0],hb_tag_from_string(cases[kind].roundtrip,-1));check_equal(languages[0],language_tag);
        size_t calls=parent.memory.calls;hb_language_t again=HB_LANGUAGE_INVALID;
        hb_ot_tags_to_script_and_language(script_tag,language_tag,NULL,&again);check_equal((const void *)again,(const void *)language);
        check_equal(parent.memory.calls,calls);check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_OK);
    }}
    for(unsigned kind=0u;kind<3u;++kind){
    it("keeps a legitimate default language absent without synthesizing suffix storage kind=%u",kind) {
        const hb_tag_t tags[]={HB_TAG('D','F','L','T'),HB_TAG('l','a','t','n'),HB_TAG('d','e','v','a')};
        hb_script_t script=HB_SCRIPT_INVALID;hb_language_t language=HB_LANGUAGE_INVALID;
        hb_ot_tags_to_script_and_language(tags[kind],HB_OT_TAG_DEFAULT_LANGUAGE,&script,&language);
        check_equal(script,hb_ot_tag_to_script(tags[kind]));check_null(language);check_equal(parent.memory.calls,(size_t)0u);
        check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_OK);
    }}
    it("does no language admission when its output is omitted even after closure") {
        check_equal(hb_language_storage_close(&allocator),HB_LANGUAGE_STORAGE_OK);active=false;
        hb_script_t script=HB_SCRIPT_INVALID;
        hb_ot_tags_to_script_and_language(HB_TAG('d','e','v','a'),HB_TAG('E','N','G',' '),&script,NULL);
        check_equal(script,HB_SCRIPT_DEVANAGARI);check_equal(parent.memory.calls,(size_t)0u);
        hb_ot_tags_to_script_and_language(HB_TAG('D','F','L','T'),HB_TAG('E','N','G',' '),NULL,NULL);
        check_equal(parent.memory.calls,(size_t)0u);check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_INVALID_STATE);
    }
    it("preserves canonical aliases identity and native language matching") {
        hb_language_t a=hb_language_from_string("ZH_Hans_CN.UTF-8",-1);check_not_null(a);check_equal(hb_language_to_string(a),"zh-hans-cn");check_equal(parent.memory.calls,(size_t)2u);
        hb_language_t b=hb_language_from_string("zh-hans-cn",-1);check_equal((const void *)a,(const void *)b);check_equal(parent.memory.calls,(size_t)2u);
        check_true(hb_language_matches(hb_language_from_string("zh",2),a));check_false(hb_language_matches(a,hb_language_from_string("en",2)));
    }
    it("preserves explicit-length63 truncation and terminated long input without allocator substitution") {
        char input[4097];memset(input,'a',sizeof(input));input[4096]='\0';
        hb_language_t finite=hb_language_from_string(input,64);check_not_null(finite);check_equal(strlen(hb_language_to_string(finite)),(size_t)63u);
        char bounded[64];memset(bounded,'a',63u);bounded[63]='\0';check_equal((const void *)finite,(const void *)hb_language_from_string(bounded,-1));size_t calls=parent.memory.calls;
        hb_language_t full=hb_language_from_string(input,-1);check_not_null(full);check_equal(strlen(hb_language_to_string(full)),(size_t)4096u);check_equal(parent.memory.calls,calls+2u);check_not_equal((const void *)finite,(const void *)full);
    }
    it("adopts current locale once and retains its original canonical handle") {
        const char *locale=setlocale(LC_CTYPE,NULL);check_not_null(locale);hb_language_t expected=hb_language_from_string(locale,-1);check_not_null(expected);size_t calls=parent.memory.calls;
        check_equal((const void *)hb_language_get_default(),(const void *)expected);check_equal((const void *)hb_language_get_default(),(const void *)expected);check_equal(parent.memory.calls,calls);
    }
    for(unsigned capacity=0u;capacity<2u;++capacity){for(size_t point=1u;point<=2u;++point){
    it("stops each node or string refusal with sticky status capacity=%u point=%zu",capacity,point) {
        parent.memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;parent.memory.fail_at=point;
        check_null(hb_language_from_string("refused-entry",-1));check_equal(parent.memory.calls,point);check_equal(parent.memory.used,(size_t)0u);
        check_equal(hb_language_storage_status(),capacity!=0u?HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED:HB_LANGUAGE_STORAGE_OUT_OF_MEMORY);
        parent.memory.fail_at=0u;check_null(hb_language_from_string("another-entry",-1));check_null(hb_language_get_default());check_equal(parent.memory.calls,point);
    }}}
    it("keeps admitted handles readable after failure while refusing further intern queries") {
        hb_language_t language=hb_language_from_string("retained-language",-1);check_not_null(language);parent.memory.fail_at=parent.memory.calls+2u;
        check_null(hb_language_from_string("refused-language",-1));check_equal(hb_language_to_string(language),"retained-language");size_t calls=parent.memory.calls;
        check_null(hb_language_from_string("retained-language",-1));check_equal(parent.memory.calls,calls);
    }
    it("rejects success with NULL storage as a terminal provider error") {
        parent.nil_success=true;check_null(hb_language_from_string("invalid-provider",-1));check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_INVALID_DATA);check_equal(parent.memory.calls,(size_t)1u);
    }
    it("rejects occupied or wrong-identity scope mutation without disturbing canonical handles") {
        hb_language_t language=hb_language_from_string("kept",-1);size_t calls=parent.memory.calls;hb_language_allocator_t wrong=allocator;wrong.context=&workers;
        check_equal(hb_language_storage_open(&allocator),HB_LANGUAGE_STORAGE_INVALID_STATE);check_equal(hb_language_storage_close(&wrong),HB_LANGUAGE_STORAGE_INVALID_STATE);
        check_equal(hb_language_storage_open(NULL),HB_LANGUAGE_STORAGE_INVALID_ARGUMENT);wrong=allocator;wrong.allocate=NULL;check_equal(hb_language_storage_close(&wrong),HB_LANGUAGE_STORAGE_INVALID_ARGUMENT);
        check_equal((const void *)language,(const void *)hb_language_from_string("kept",-1));check_equal(parent.memory.calls,calls);
    }
    it("accounts exact live peaks and rejects one byte short") {
        check_not_null(hb_language_from_string("peak-language",-1));size_t peak=parent.memory.peak;check_equal(hb_language_storage_close(&allocator),HB_LANGUAGE_STORAGE_OK);active=false;
        parent.memory=(allocation_probe){.limit=peak,.failure=STL_CAPACITY_EXCEEDED};check_equal(hb_language_storage_open(&allocator),HB_LANGUAGE_STORAGE_OK);active=true;check_not_null(hb_language_from_string("peak-language",-1));
        check_equal(hb_language_storage_close(&allocator),HB_LANGUAGE_STORAGE_OK);active=false;parent.memory=(allocation_probe){.limit=peak-1u,.failure=STL_CAPACITY_EXCEEDED};
        check_equal(hb_language_storage_open(&allocator),HB_LANGUAGE_STORAGE_OK);active=true;check_null(hb_language_from_string("peak-language",-1));check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED);
    }
    it("reopens explicitly with a cleared default cache and no implicit heap mode") {
        check_not_null(hb_language_get_default());check_equal(hb_language_storage_close(&allocator),HB_LANGUAGE_STORAGE_OK);active=false;size_t calls=parent.memory.calls;
        check_null(hb_language_get_default());check_null(hb_language_from_string("closed",-1));check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_INVALID_STATE);check_equal(parent.memory.calls,calls);
        check_equal(hb_language_storage_open(&allocator),HB_LANGUAGE_STORAGE_OK);active=true;check_not_null(hb_language_get_default());check_equal(parent.memory.calls,calls+2u);
    }
    it("rejects reentrant admission during close and clears all charged blocks") {
        check_not_null(hb_language_from_string("closing",-1));parent.closing_probe=true;size_t calls=parent.memory.calls;
        check_equal(hb_language_storage_close(&allocator),HB_LANGUAGE_STORAGE_OK);active=false;check_true(parent.closing_seen);check_true(parent.nested_ok);check_equal(parent.memory.calls,calls);check_equal(parent.memory.used,(size_t)0u);
    }
    it("retains the context through off-thread exclusive shutdown") {
        check_not_null(hb_language_get_default());workers[0]=(lang_worker){.allocator=allocator,.close=true};check_equal(cmeta_thread_create(&workers[0].thread,lang_run,&workers[0]),SALTS_OK);
        check_equal(cmeta_thread_join(&workers[0].thread),SALTS_OK);cmeta_thread_destroy(&workers[0].thread);check_equal(workers[0].status,HB_LANGUAGE_STORAGE_OK);active=false;check_equal(parent.memory.used,(size_t)0u);
    }
    it("keeps nested admission and CAS-losing outer candidate cleanup independent") {
        parent.nested=true;hb_language_t outer=hb_language_from_string("outer-from-allocator",-1);check_not_null(outer);check_true(parent.nested_entered);check_true(parent.nested_ok);
        check_equal(hb_language_to_string(outer),"outer-from-allocator");check_equal(parent.memory.live,(size_t)4u);check_greater(parent.memory.calls,(size_t)4u);
    }
    for(unsigned refusal=0u;refusal<2u;++refusal){
    it("releases concurrent canonical candidates with exact ownership refusal=%u",refusal) {
        check_not_null(hb_language_from_string("same-race-key",-1));size_t node_bytes=parent.first_request;check_equal(hb_language_storage_close(&allocator),HB_LANGUAGE_STORAGE_OK);active=false;
        parent.memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_CAPACITY_EXCEEDED};parent.first_request=0u;parent.gate_bytes=node_bytes;parent.entered=0u;parent.refuse=refusal!=0u;parent.gate=true;
        check_equal(hb_language_storage_open(&allocator),HB_LANGUAGE_STORAGE_OK);active=true;
        for(unsigned i=0u;i<4u;++i){workers[i]=(lang_worker){0};check_equal(cmeta_thread_create(&workers[i].thread,lang_run,&workers[i]),SALTS_OK);}
        for(unsigned i=0u;i<4u;++i){check_equal(cmeta_thread_join(&workers[i].thread),SALTS_OK);cmeta_thread_destroy(&workers[i].thread);}
        check_equal(parent.entered,4u);
        if(refusal==0u){check_not_null(workers[0].language);for(unsigned i=1u;i<4u;++i)check_equal((const void *)workers[i].language,(const void *)workers[0].language);check_equal(parent.memory.calls,(size_t)8u);check_equal(parent.memory.live,(size_t)2u);}
        else {check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_CAPACITY_EXCEEDED);size_t calls=parent.memory.calls;check_null(hb_language_from_string("after-refusal",-1));check_equal(parent.memory.calls,calls);}
    }}
    }
}

suite("independent process language storage") {
    group("independent process language storage") {
    it("preserves native reverse mappings optional outputs and a nullable default") {
        hb_script_t script=HB_SCRIPT_INVALID;hb_language_t language=HB_LANGUAGE_INVALID;
        hb_ot_tags_to_script_and_language(HB_TAG('D','F','L','T'),HB_TAG('E','N','G',' '),&script,&language);
        check_equal(script,HB_SCRIPT_INVALID);check_not_null(language);check_equal(hb_language_to_string(language),"en-x-hbsc-44464c54");
        hb_ot_tags_to_script_and_language(HB_TAG('d','e','v','a'),HB_OT_TAG_DEFAULT_LANGUAGE,&script,&language);
        check_equal(script,HB_SCRIPT_DEVANAGARI);check_null(language);
        hb_ot_tags_to_script_and_language(HB_TAG('l','a','t','n'),HB_TAG('E','N','G',' '),NULL,&language);
        check_not_null(language);check_equal(hb_language_to_string(language),"en");
        hb_ot_tags_to_script_and_language(HB_TAG('d','e','v','a'),HB_TAG('E','N','G',' '),&script,NULL);
        check_equal(script,HB_SCRIPT_DEVANAGARI);check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_OK);
    }
    it("retains native heap mode and rejects takeover of existing canonical borrowers") {
        hb_language_t a=hb_language_from_string("EN_us.UTF-8",-1);check_not_null(a);check_equal(hb_language_to_string(a),"en-us");check_equal((const void *)a,(const void *)hb_language_from_string("en-US",-1));
        lang_parent parent={.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};hb_language_allocator_t allocator=lang_allocator(&parent);
        check_equal(hb_language_storage_open(&allocator),HB_LANGUAGE_STORAGE_INVALID_STATE);check_equal(parent.memory.calls,(size_t)0u);check_equal(hb_language_storage_status(),HB_LANGUAGE_STORAGE_OK);check_not_null(hb_language_get_default());
    }
    }
}
