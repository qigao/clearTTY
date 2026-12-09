#include "../src/common/base64.h"
#include "allocation_fixture.h"
#include <tinytest.h>
#include <threads/threads.h>
#include <string.h>

typedef struct base64_thread_probe {
    allocation_probe memory;
    sync_thread_t thread;
    cleartty_status status;
} base64_thread_probe;
static void base64_thread_run(void *context) {
    base64_thread_probe *probe=context;
    for (unsigned i=0u;i<32u;++i) {
        base64_payload payload={0};
        probe->status=base64_decode(allocation_probe_allocator(&probe->memory),vstr_from_cstr("5Lit8J+YgA=="),7u,&payload);
        if (probe->status==CLEARTTY_OK && !vstr_eq(payload.bytes,vstr_from_cstr("中😀"))) probe->status=CLEARTTY_INVALID_DATA;
        base64_payload_destroy(&payload);
        if (probe->status!=CLEARTTY_OK) return;
    }
}
suite("selected Base64 payload ownership") {
    static allocation_probe memory;
    static base64_payload payload;
    static base64_thread_probe workers[8];
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        for (size_t i=0u;i<8u;++i) if (workers[i].thread!=NULL) {
            check_equal(sync_thread_join(&workers[i].thread),SALTS_OK);
            sync_thread_destroy(&workers[i].thread);
        }
        base64_payload_destroy(&payload);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("decodes independently for concurrent allocator owners") {
        for (size_t i=0u;i<8u;++i) {
            workers[i]=(base64_thread_probe){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};
            check_equal(sync_thread_create(&workers[i].thread,base64_thread_run,&workers[i]),SALTS_OK);
        }
        for (size_t i=0u;i<8u;++i) {
            check_equal(sync_thread_join(&workers[i].thread),SALTS_OK); sync_thread_destroy(&workers[i].thread);
            check_equal(workers[i].status,CLEARTTY_OK); check_equal(workers[i].memory.calls,(size_t)32u);
            check_equal(workers[i].memory.used,(size_t)0u); check_equal(workers[i].memory.live,(size_t)0u);
        }
    }
    it("decodes only the explicit span without a source terminator") {
        const char input[]={'Q','Q','=','=', '!'};
        check_equal(base64_decode(allocation_probe_allocator(&memory),vstr_from_buf(input,4u),1u,&payload),CLEARTTY_OK);
        check_equal(payload.bytes.len,(size_t)1u); check_equal(payload.bytes.data,"A");
        check_equal(payload.storage.bytes.len,(size_t)3u); check_equal(memory.used,(size_t)4u);
        check_true(payload.storage.allocator.context==&memory); check_equal(memory.calls,(size_t)1u);
    }
    it("keeps arbitrary binary NULs while retaining the full admitted capacity") {
        check_equal(base64_decode(allocation_probe_allocator(&memory),vstr_from_cstr("/wAA/w=="),4u,&payload),CLEARTTY_OK);
        const uint8_t expected[]={255u,0u,0u,255u};
        check_equal(payload.bytes.len,sizeof(expected)); check_equal(payload.bytes.data,expected,sizeof(expected));
        check_equal(payload.storage.bytes.len,(size_t)6u); check_equal(memory.used,(size_t)7u);
        check_equal(payload.bytes.data[payload.bytes.len],(char)0);
        check_equal(payload.storage.bytes.data[payload.storage.bytes.len],(char)0);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates actual destination refusal without publishing partial bytes capacity=%u",capacity) {
        memory.fail_at=1u; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(base64_decode(allocation_probe_allocator(&memory),vstr_from_cstr("QQ=="),1u,&payload),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_null(payload.bytes.data); check_null(payload.storage.bytes.data); check_equal(memory.calls,(size_t)1u);
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits the exact capacity plus owner terminator and rejects one byte short short=%u",short_limit) {
        memory.limit=4u-short_limit;
        check_equal(base64_decode(allocation_probe_allocator(&memory),vstr_from_cstr("QQ=="),1u,&payload),short_limit?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        check_equal(memory.used,short_limit?(size_t)0u:(size_t)4u);
    }
    }
    for (unsigned after_decode=0u;after_decode<2u;++after_decode) {
    it("rejects decoded bounds before publication and frees any admitted candidate after_decode=%u",after_decode) {
        const char *encoded=after_decode?"Zm9v":"/wAA/w==";
        check_equal(base64_decode(allocation_probe_allocator(&memory),vstr_from_cstr(encoded),after_decode?2u:3u,&payload),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,after_decode?(size_t)1u:(size_t)0u); check_equal(memory.used,(size_t)0u);
        check_null(payload.storage.bytes.data); check_null(payload.bytes.data);
    }
    }
    it("preserves legacy acceptance of unused nonzero padding bits") {
        check_equal(base64_decode(allocation_probe_allocator(&memory),vstr_from_cstr("QR=="),1u,&payload),CLEARTTY_OK);
        check_equal(payload.bytes.data,"A");
        base64_payload_destroy(&payload);
        check_equal(base64_decode(allocation_probe_allocator(&memory),vstr_from_cstr("YmFyZm9="),5u,&payload),CLEARTTY_OK);
        check_equal(payload.bytes.data,"barfo");
    }
    const char *invalid[]={"", "!", "A===", "QQ=", "QQ==!", "Q Q=", "QQ==\n", "QQ==QR=="};
    for (size_t i=0u;i<sizeof(invalid)/sizeof(*invalid);++i) {
    it("preserves the codec's malformed-input rejection case=%zu",i) {
        check_equal(base64_decode(allocation_probe_allocator(&memory),vstr_from_cstr(invalid[i]),64u,&payload),CLEARTTY_INVALID_DATA);
        check_null(payload.bytes.data); check_null(payload.storage.bytes.data); check_equal(memory.used,(size_t)0u);
    }
    }
    it("retains the copied allocator descriptor and refuses occupied output unchanged") {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(base64_decode(allocator,vstr_from_cstr("QQ=="),1u,&payload),CLEARTTY_OK);
        const char *before=payload.bytes.data;
        allocator=(stl_allocator){0};
        check_equal(base64_decode(allocation_probe_allocator(&memory),vstr_from_cstr("Qg=="),1u,&payload),CLEARTTY_INVALID_STATE);
        check_true(payload.bytes.data==before); check_equal(memory.calls,(size_t)1u);
        base64_payload_destroy(&payload); check_equal(memory.used,(size_t)0u);
        check_null(allocator.allocate);
    }
    it("requires complete allocator and output descriptors") {
        stl_allocator allocator=allocation_probe_allocator(&memory), incomplete_allocator=allocator; incomplete_allocator.deallocate=NULL;
        check_equal(base64_decode(incomplete_allocator,vstr_from_cstr("QQ=="),1u,&payload),CLEARTTY_INVALID_ARGUMENT);
        incomplete_allocator=allocator; incomplete_allocator.allocate=NULL;
        check_equal(base64_decode(incomplete_allocator,vstr_from_cstr("QQ=="),1u,&payload),CLEARTTY_INVALID_ARGUMENT);
        check_equal(base64_decode(allocator,vstr_from_cstr("QQ=="),1u,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(memory.calls,(size_t)0u);
    }
}
