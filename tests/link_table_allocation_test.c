#include <cleartty/terminal.h>
#include <cleartty/hyperlink.h>
#include <core/fmt.h>
#include <tinytest.h>
#define ALLOCATION_TEST_BLOCKS (CLEARTTY_LINK_MAX_SLOTS+64)
#include "allocation_fixture.h"

static void link_table_sample(cleartty_screen *screen) {
    const char *uris[]={"https://e/a","file:///\xe4\xb8\xad","https://e/\xf0\x9f\x98\x80"};
    for (size_t i=0u;i<3u;++i) {
        check_equal(cleartty_screen_set_hyperlink(screen,vstr_from_cstr(uris[i])),CLEARTTY_OK);
        check_equal(cleartty_screen_put(screen,'a'+(uint32_t)i),CLEARTTY_OK);
    }
}
static void link_table_fill(cleartty_screen *screen,bool paint) {
    char target[64];
    for (unsigned i=0u;i<CLEARTTY_LINK_MAX_SLOTS;++i) {
        check_true(fmt(target,sizeof(target),"https://e/{}",i)>0);
        check_equal(cleartty_screen_set_hyperlink(screen,vstr_from_cstr(target)),CLEARTTY_OK);
        if (paint) check_equal(cleartty_screen_put(screen,'x'),CLEARTTY_OK);
    }
}

suite("selected active hyperlink storage") {
    static allocation_probe memory,other;
    static cleartty_screen source,destination;
    static char text[CLEARTTY_LINK_MAX_BYTES+1],large[CLEARTTY_LINK_MAX_BYTES+1];
    static size_t length;
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        other=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&source,1u,4096u,0u),CLEARTTY_OK);
        memset(large,'a',CLEARTTY_LINK_MAX_BYTES); memcpy(large,"https://e/",10u); large[CLEARTTY_LINK_MAX_BYTES]='\0';
    }
    after_each() {
        cleartty_screen_destroy(&destination); cleartty_screen_destroy(&source);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        check_equal(other.used,(size_t)0u); check_equal(other.live,(size_t)0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("does not publish a partial first table on allocation refusal=%u",capacity) {
        size_t retained=memory.used,live=memory.live; uint64_t generation=source.generation;
        for (size_t point=1u;point<=2u;++point) {
            size_t before=memory.calls; memory.fail_at=before+point;
            memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
            check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr(large)),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_null(source.hyperlinks); check_equal(source.active_hyperlink,(uint16_t)0u);
            check_equal(source.generation,generation); check_equal(memory.used,retained);
            check_equal(memory.live,live); check_equal(memory.calls,before+point);
        }
    }
    }
    it("admits first metadata and1025 payload bytes at their exact total and rejects one byte less") {
        size_t retained=memory.used,calls=memory.calls;
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr(large)),CLEARTTY_OK);
        size_t total=memory.used;
        check_equal(memory.calls,calls+2u); /* Table and immutable payload. */
        check_true(total>=retained+CLEARTTY_LINK_MAX_BYTES+1u);
        cleartty_screen_reset(&source); check_equal(memory.used,retained);
        memory.limit=total;
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr(large)),CLEARTTY_OK);
        check_equal(memory.used,total); cleartty_screen_reset(&source); check_equal(memory.used,retained);
        memory.limit=total-1u;
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr(large)),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(source.hyperlinks); check_equal(memory.used,retained);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves the existing active handle cells and generation on payload refusal=%u",capacity) {
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr("https://e/old")),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&source,'x'),CLEARTTY_OK);
        uint16_t active=source.active_hyperlink; uint64_t generation=source.generation;
        const struct cleartty_hyperlinks *table=source.hyperlinks; cleartty_cell cell=source.cells[0];
        size_t retained=memory.used,before=memory.calls; memory.fail_at=before+1u;
        memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr(large)),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_true(source.hyperlinks==table); check_equal(source.active_hyperlink,active); check_equal(source.generation,generation);
        check_equal(&source.cells[0],&cell,sizeof(cell)); check_equal(memory.used,retained); check_equal(memory.calls,before+1u);
        check_equal(cleartty_screen_copy_hyperlink(&source,0u,0u,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"https://e/old");
    }
    }
    it("allocates nothing for duplicate selection and explicit close") {
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr(large)),CLEARTTY_OK);
        uint16_t active=source.active_hyperlink; size_t calls=memory.calls,retained=memory.used;
        memory.fail_at=calls+1u;
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr(large)),CLEARTTY_OK);
        check_equal(source.active_hyperlink,active);
        vstr empty={0}; check_equal(cleartty_screen_set_hyperlink(&source,empty),CLEARTTY_OK);
        check_equal(source.active_hyperlink,(uint16_t)0u); check_equal(memory.calls,calls); check_equal(memory.used,retained);
    }
    for (unsigned first=0u;first<2u;++first) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates OSC8 allocation refusal without counting protocol rejection first=%u capacity=%u",first,capacity) {
        if (first==0u) {
            check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr("https://e/old")),CLEARTTY_OK);
            check_equal(cleartty_screen_put(&source,'o'),CLEARTTY_OK);
        }
        cleartty_vt_parser parser;
        check_equal(cleartty_vt_parser_init(&parser,&source),CLEARTTY_OK);
        size_t retained=memory.used,calls=memory.calls; uint16_t active=source.active_hyperlink;
        uint32_t col=source.cursor_col; uint64_t generation=source.generation;
        memory.fail_at=calls+1u; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        static const char sequence[]="\x1b]8;;https://e/new\x07Z";
        check_equal(cleartty_vt_parser_feed(&parser,(const uint8_t *)sequence,sizeof(sequence)-1u),
            capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(source.hyperlink_rejections,UINT64_C(0)); check_equal(source.active_hyperlink,active);
        check_equal(source.generation,generation); check_equal(source.cursor_col,col);
        check_equal(memory.used,retained); check_equal(memory.calls,calls+1u);
        if (first!=0u) check_null(source.hyperlinks);
        else {
            check_equal(cleartty_screen_copy_hyperlink(&source,0u,0u,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"https://e/old");
        }
    }
    }
    }
    it("keeps all4095 selected payloads and refuses a fully referenced table before allocation") {
        link_table_fill(&source,true);
        size_t retained=memory.used,calls=memory.calls; uint16_t active=source.active_hyperlink;
        memory.fail_at=calls+1u;
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr("https://e/new")),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,calls); check_equal(memory.used,retained); check_equal(source.active_hyperlink,active);
        check_equal(cleartty_screen_copy_hyperlink(&source,0u,0u,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"https://e/0");
        check_equal(cleartty_screen_copy_hyperlink(&source,0u,CLEARTTY_LINK_MAX_SLOTS-1u,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"https://e/4094");
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("prepares new bytes before GC and leaves unreachable slots untouched on refusal=%u",capacity) {
        size_t baseline=memory.used,base_live=memory.live;
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr("https://e/0")),CLEARTTY_OK);
        size_t table_bytes=memory.used-baseline-sizeof("https://e/0");
        link_table_fill(&source,false);
        size_t retained=memory.used,live=memory.live,calls=memory.calls;
        uint16_t active=source.active_hyperlink; uint64_t generation=source.generation;
        const char *candidate="https://e/new";
        if (capacity!=0u) memory.limit=retained+strlen(candidate); /* Candidate NUL is one byte short. */
        else { memory.fail_at=calls+1u; memory.failure=STL_OUT_OF_MEMORY; }
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr(candidate)),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(source.active_hyperlink,active); check_equal(source.generation,generation);
        check_equal(memory.used,retained); check_equal(memory.live,live); check_equal(memory.calls,calls+1u);
        /* A previously unreachable slot must still deduplicate without allocation. */
        calls=memory.calls;
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr("https://e/0")),CLEARTTY_OK);
        check_equal(memory.calls,calls);
        memory.fail_at=0u; memory.limit=retained+strlen(candidate)+1u; memory.peak=retained;
        check_equal(cleartty_screen_set_hyperlink(&source,vstr_from_cstr(candidate)),CLEARTTY_OK);
        check_equal(memory.peak,retained+strlen(candidate)+1u);
        check_equal(memory.used,baseline+table_bytes+sizeof("https://e/0")+strlen(candidate)+1u);
        check_equal(memory.live,base_live+3u); /* Table and two independently owned URIs. */
        check_equal(cleartty_screen_put(&source,'n'),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&source,0u,0u,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,candidate);
    }
    }
    for (unsigned reflow=0u;reflow<2u;++reflow) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves a live destination across every URI-clone refusal reflow=%u capacity=%u",reflow,capacity) {
        link_table_sample(&source);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&other),&destination,1u,16u,0u),CLEARTTY_OK);
        check_equal(cleartty_screen_set_hyperlink(&destination,vstr_from_cstr("https://e/previous")),CLEARTTY_OK);
        check_equal(cleartty_screen_put(&destination,'p'),CLEARTTY_OK);
        size_t retained=other.used,live=other.live,source_bytes=memory.used;
        uint64_t generation=destination.generation; uint16_t active=destination.active_hyperlink;
        for (size_t point=1u;point<=4u;++point) { /* One table plus three URI payloads. */
            size_t calls=other.calls; other.fail_at=calls+point;
            other.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
            cleartty_status status=reflow!=0u?cleartty_screen_copy_reflowed(&source,&destination):cleartty_screen_copy_resized(&source,&destination);
            check_equal(status,capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_equal(other.calls,calls+point); check_equal(other.used,retained); check_equal(other.live,live);
            check_equal(memory.used,source_bytes); check_equal(destination.generation,generation); check_equal(destination.active_hyperlink,active);
            check_equal(cleartty_screen_copy_hyperlink(&destination,0u,0u,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"https://e/previous");
        }
    }
    }
    }
    it("admits a clone's exact selected peak and refuses one byte less without replacing the destination") {
        link_table_sample(&source);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&other),&destination,1u,16u,0u),CLEARTTY_OK);
        size_t retained=other.used;
        check_equal(cleartty_screen_copy_resized(&source,&destination),CLEARTTY_OK); size_t peak=other.peak;
        cleartty_screen_reset(&destination); check_equal(other.used,retained); other.limit=peak;
        check_equal(cleartty_screen_copy_resized(&source,&destination),CLEARTTY_OK); check_equal(other.peak,peak);
        cleartty_screen_reset(&destination); check_equal(other.used,retained); other.limit=peak-1u;
        uint64_t generation=destination.generation;
        check_equal(cleartty_screen_copy_resized(&source,&destination),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(other.used,retained); check_null(destination.hyperlinks); check_equal(destination.generation,generation);
    }
    for (unsigned reflow=0u;reflow<2u;++reflow) {
    it("keeps independent destination URI bytes after source reset/destruction reflow=%u",reflow) {
        link_table_sample(&source);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&other),&destination,1u,16u,0u),CLEARTTY_OK);
        check_equal(reflow!=0u?cleartty_screen_copy_reflowed(&source,&destination):cleartty_screen_copy_resized(&source,&destination),CLEARTTY_OK);
        cleartty_screen_destroy(&source); check_equal(memory.used,(size_t)0u);
        check_equal(cleartty_screen_copy_hyperlink(&destination,0u,1u,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"file:///\xe4\xb8\xad");
        check_equal(cleartty_screen_put(&destination,'z'),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_hyperlink(&destination,0u,3u,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"https://e/\xf0\x9f\x98\x80");
    }
    }
}
