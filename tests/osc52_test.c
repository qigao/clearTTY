#include <cleartty/terminal.h>
#include <tinytest.h>
#include <core/base64.h>
#include <core/fmt.h>
#include <string.h>
#include "allocation_fixture.h"

typedef struct osc52_selected_fixture {
    allocation_probe memory;
    cleartty_terminal terminal;
    size_t baseline,calls,callback_bytes;
    bool selected;
    cleartty_status result;
} osc52_selected_fixture;
static cleartty_status osc52_selected_receive(void *context,const cleartty_osc52_request *request) {
    osc52_selected_fixture *f=context; ++f->calls;
    f->callback_bytes=f->memory.used-f->baseline;
    if (request->text.len!=0u) {
        for (size_t i=0u;i<ALLOCATION_TEST_BLOCKS;++i)
            if (f->memory.blocks[i].data==request->text.data && f->memory.blocks[i].bytes==7u)
                f->selected=vstr_eq(request->text,vstr_from_cstr("中文"));
    }
    return f->result;
}

typedef struct osc52_fixture {
    unsigned calls;
    cleartty_status status;
    char selection;
    bool query,reenter;
    tstr text;
    cleartty_vt_parser *parser;
} osc52_fixture;
static cleartty_status osc52_receive(void *context, const cleartty_osc52_request *request) {
    osc52_fixture *f = context; ++f->calls; f->selection = request->selection; f->query = request->query;
    tstr_free(f->text); f->text = tstr_from_v(request->text);
    if (f->text == NULL) return CLEARTTY_OUT_OF_MEMORY;
    if (f->reenter) {
        check_equal(cleartty_vt_parser_set_clipboard(f->parser,0u,NULL,NULL),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_vt_parser_feed(f->parser,(const uint8_t *)"X",1u),CLEARTTY_INVALID_STATE);
    }
    return f->status;
}
static cleartty_status osc52_feed(cleartty_terminal *terminal, vstr bytes, size_t chunk) {
    for (size_t offset = 0u; offset < bytes.len;) {
        size_t count = bytes.len-offset; if (count > chunk) count = chunk;
        cleartty_status status = cleartty_terminal_feed(terminal,(const uint8_t *)bytes.data+offset,count);
        if (status != CLEARTTY_OK) return status;
        offset += count;
    }
    return CLEARTTY_OK;
}
suite("bounded OSC52 protocol") {
    static cleartty_terminal terminal;
    static osc52_fixture f;
    static tstr text,frame,encoded;
    static cleartty_owned_bytes reply;
    before_each() {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,2u,8u),CLEARTTY_OK);
        f = (osc52_fixture){.parser=&terminal.parser};
        check_equal(cleartty_vt_parser_set_clipboard(&terminal.parser,CLEARTTY_OSC52_READ|CLEARTTY_OSC52_WRITE,&f,osc52_receive),CLEARTTY_OK);
    }
    after_each() { cleartty_owned_bytes_destroy(&reply); tstr_free(text); tstr_free(frame); tstr_free(encoded); text = frame = encoded = NULL;
        tstr_free(f.text); cleartty_terminal_destroy(&terminal); }
    for (unsigned permission = 0u; permission < 4u; ++permission) for (unsigned query = 0u; query < 2u; ++query) {
    it("gates native read and write independently before callback permission=%u query=%u",permission,query) {
        check_equal(cleartty_vt_parser_set_clipboard(&terminal.parser,permission,&f,osc52_receive),CLEARTTY_OK);
        const char *input = query ? "\x1b]52;c;?\x07" : "\x1b]52;c;5Lit5paH\x1b\\";
        check_equal(osc52_feed(&terminal,vstr_from_cstr(input),1u),CLEARTTY_OK);
        bool allowed = (permission & (query ? CLEARTTY_OSC52_READ : CLEARTTY_OSC52_WRITE)) != 0u;
        check_equal(f.calls,allowed ? 1u : 0u);
        if (allowed) { check_equal(f.selection,'c'); check_equal(f.query,query != 0u); check_equal(f.text,query ? "" : "中文"); }
    }
    }
    const char *selectors[] = {"","c","s","pq01234567","p0cs","7sc","ccss","x","ccccccccccccc"};
    const char selected[] = {'s','c','s',0,'c','s','c',0,0};
    for (size_t i = 0u; i < sizeof(selectors)/sizeof(*selectors); ++i) {
    it("selects the first supported requested target without aliasing primary or cut buffers case=%zu",i) {
        frame = tstr_format("\x1b]52;{};?\x1b\\",selectors[i]); check_not_null(frame);
        check_equal(osc52_feed(&terminal,tstr_to_v(frame),3u),CLEARTTY_OK);
        check_equal(f.calls,selected[i] == 0 ? 0u : 1u);
        if (f.calls) check_equal(f.selection,selected[i]);
    }
    }
    const char *clears[] = {"","!","A===","bad;data"};
    for (size_t i = 0u; i < sizeof(clears)/sizeof(*clears); ++i) {
    it("implements empty and non-Base64 selection clear as defined by OSC52 case=%zu",i) {
        frame = tstr_format("\x1b]52;c;{}\x07",clears[i]); check_not_null(frame);
        check_equal(osc52_feed(&terminal,tstr_to_v(frame),7u),CLEARTTY_OK);
        check_equal(f.calls,1u); check_false(f.query); check_equal(f.text,"");
    }
    }
    const char *invalid[] = {"\x1b]52;c;wK8=\x07","\x1b]52;c;AA==\x07","\x1b]52;c;7aCA\x07",
        "\x1b]52;c\x07","\x1b]52;c;QQ==\x1bX\x1b\\","\x1b]52;c;QQ==\x18"};
    for (size_t i = 0u; i < sizeof(invalid)/sizeof(*invalid); ++i) {
    it("has no native effect for invalid text syntax cancellation or escaped staging case=%zu",i) {
        check_equal(osc52_feed(&terminal,vstr_from_cstr(invalid[i]),1u),CLEARTTY_OK); check_equal(f.calls,0u);
    }
    }
    it("preserves bindings and permissions through reset and rejects callback reentry") {
        f.reenter = true;
        cleartty_vt_parser_reset(&terminal.parser);
        check_equal(osc52_feed(&terminal,vstr_from_cstr("\x1b]52;s;QQ==\x07\x1b" "c\x1b]52;c;?\x07"),1u),CLEARTTY_OK);
        check_equal(f.calls,2u); check_true(f.query);
        check_equal(cleartty_vt_parser_set_clipboard(&terminal.parser,4u,&f,osc52_receive),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_vt_parser_set_clipboard(&terminal.parser,0u,&f,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_vt_parser_set_clipboard(NULL,0u,NULL,NULL),CLEARTTY_INVALID_ARGUMENT);
    }
    const cleartty_status failures[] = {CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED,CLEARTTY_INVALID_DATA,CLEARTTY_DEPENDENCY_ERROR,CLEARTTY_TIMEOUT};
    for (size_t i = 0u; i < sizeof(failures)/sizeof(*failures); ++i) {
    it("propagates the original sink failure and does not consume or retry the remaining batch case=%zu",i) {
        f.status = failures[i]; const char input[] = "\x1b]52;c;QQ==\x07Z";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)input,sizeof(input)-1u),failures[i]);
        check_equal(f.calls,1u); check_equal(terminal.screen.cursor_col,0u);
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)"Y",1u),CLEARTTY_OK);
        check_equal(terminal.screen.cells[0].codepoint,(uint32_t)'Y');
    }
    }
    it("requires an enabled sink but consumes denied commands without a sink") {
        check_equal(cleartty_vt_parser_set_clipboard(&terminal.parser,0u,NULL,NULL),CLEARTTY_OK);
        check_equal(osc52_feed(&terminal,vstr_from_cstr("\x1b]52;c;?\x07"),1u),CLEARTTY_OK);
        check_equal(cleartty_vt_parser_set_clipboard(&terminal.parser,CLEARTTY_OSC52_READ,NULL,NULL),CLEARTTY_OK);
        check_equal(osc52_feed(&terminal,vstr_from_cstr("\x1b]52;c;?\x07"),1u),CLEARTTY_DEPENDENCY_ERROR);
    }
    it("round trips the exact UTF8 bound without clipping or retaining parser staging") {
        text = tstr_new_len(NULL,CLEARTTY_OSC52_MAX_TEXT_BYTES); check_not_null(text); memset(text,'A',tstr_len(text));
        check_equal(cleartty_osc52_reply(cleartty_heap_allocator(),'s',tstr_to_v(text),&reply),CLEARTTY_OK);
        check_equal(osc52_feed(&terminal,reply.bytes,17u),CLEARTTY_OK);
        check_equal(f.calls,1u); check_equal(tstr_len(f.text),(size_t)CLEARTTY_OSC52_MAX_TEXT_BYTES);
        check_equal(f.text,text,tstr_len(text)); cleartty_vt_parser_reset(&terminal.parser);
        check_equal(f.text,text,tstr_len(text));
    }
    it("rejects one decoded byte beyond the text limit while the encoded stage still fits") {
        text = tstr_new_len(NULL,CLEARTTY_OSC52_MAX_TEXT_BYTES+1u); check_not_null(text); memset(text,'A',tstr_len(text));
        encoded = tstr_new_len(NULL,CLEARTTY_OSC52_MAX_ENCODED_BYTES); check_not_null(encoded);
        check_equal(tn_base64_encode_buf_ex((const uint8_t *)text,tstr_len(text),encoded,tstr_len(encoded)+1u),TN_BASE64_OK);
        frame = tstr_format("\x1b]52;c;{}\x07",encoded); check_not_null(frame);
        check_equal(osc52_feed(&terminal,tstr_to_v(frame),19u),CLEARTTY_CAPACITY_EXCEEDED); check_equal(f.calls,0u);
    }
    it("consumes an overfull OSC stage whole and resumes plain text after its terminator") {
        text = tstr_new_len(NULL,CLEARTTY_VT_MAX_OSC_BYTES+1u); check_not_null(text); memset(text,'A',tstr_len(text));
        frame = tstr_format("\x1b]52;c;{}\x1b\\Z",text); check_not_null(frame);
        check_equal(osc52_feed(&terminal,tstr_to_v(frame),13u),CLEARTTY_OK); check_equal(f.calls,0u);
        check_equal(terminal.screen.cells[0].codepoint,(uint32_t)'Z');
    }
    it("encodes an empty and Unicode reply without newline or control conversion") {
        check_equal(cleartty_osc52_reply(cleartty_heap_allocator(),'c',vstr_from_buf(NULL,0u),&reply),CLEARTTY_OK); check_equal(reply.bytes.data,"\x1b]52;c;\x1b\\");
        cleartty_owned_bytes_destroy(&reply);
        check_equal(cleartty_osc52_reply(cleartty_heap_allocator(),'c',vstr_from_cstr("中文\r\n\x1b"),&reply),CLEARTTY_OK);
        check_equal(osc52_feed(&terminal,reply.bytes,1u),CLEARTTY_OK); check_equal(f.text,"中文\r\n\x1b");
        const char *before=reply.bytes.data; check_equal(cleartty_osc52_reply(cleartty_heap_allocator(),'c',vstr_from_cstr("a"),&reply),CLEARTTY_INVALID_STATE); check_true(reply.bytes.data == before);
        cleartty_owned_bytes_destroy(&reply);
        check_equal(cleartty_osc52_reply(cleartty_heap_allocator(),'p',vstr_from_cstr("a"),&reply),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_osc52_reply(cleartty_heap_allocator(),'c',vstr_from_cstr("\xc0\xaf"),&reply),CLEARTTY_INVALID_DATA);
        const char nul[] = {'a',0,'b'};
        check_equal(cleartty_osc52_reply(cleartty_heap_allocator(),'c',vstr_from_buf(nul,sizeof(nul)),&reply),CLEARTTY_INVALID_DATA); check_null(reply.bytes.data);
    }
}

suite("selected OSC52 reply storage") {
    static allocation_probe memory;
    static cleartty_owned_bytes reply;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() { cleartty_owned_bytes_destroy(&reply); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u); }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates whole reply allocation refusal capacity=%u",capacity) {
        memory.fail_at=1u; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(cleartty_osc52_reply(allocation_probe_allocator(&memory),'c',vstr_from_cstr("Chinese 中文"),&reply),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_null(reply.bytes.data); check_equal(memory.calls,(size_t)1u);
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("admits an exact single framed Base64 reply including terminator short=%u",short_limit) {
        memory.limit=14u-short_limit;
        check_equal(cleartty_osc52_reply(allocation_probe_allocator(&memory),'s',vstr_from_cstr("A"),&reply),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        if (short_limit==0u) {
            check_equal(reply.bytes.data,"\x1b]52;s;QQ==\x1b\\"); check_equal(reply.bytes.len,(size_t)13u);
            check_equal(memory.calls,(size_t)1u); check_equal(memory.used,(size_t)14u); check_true(reply.allocator.context==&memory);
        } else check_null(reply.bytes.data);
    }
    }
    it("rejects missing allocator and oversize text before admission") {
        stl_allocator absent={0}; char oversized[CLEARTTY_OSC52_MAX_TEXT_BYTES+1u]={0};
        check_equal(cleartty_osc52_reply(absent,'c',vstr_from_cstr("A"),&reply),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_osc52_reply(allocation_probe_allocator(&memory),'c',vstr_from_buf(oversized,sizeof(oversized)),&reply),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)0u); check_null(reply.bytes.data);
    }
}

suite("selected OSC52 decode storage") {
    static osc52_selected_fixture f;
    before_each() {
        f=(osc52_selected_fixture){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};
        check_equal(cleartty_terminal_init(allocation_probe_allocator(&f.memory),&f.terminal,2u,8u),CLEARTTY_OK);
        check_equal(cleartty_vt_parser_set_clipboard(&f.terminal.parser,CLEARTTY_OSC52_READ|CLEARTTY_OSC52_WRITE,&f,osc52_selected_receive),CLEARTTY_OK);
        f.baseline=f.memory.used; f.memory.calls=0u;
    }
    after_each() {
        check_equal(f.memory.used,f.baseline);
        cleartty_terminal_destroy(&f.terminal); check_equal(f.memory.used,(size_t)0u); check_equal(f.memory.live,(size_t)0u);
    }
    it("keeps the actual Screen-selected decoded bytes charged through the clipboard callback") {
        check_equal(osc52_feed(&f.terminal,vstr_from_cstr("\x1b]52;c;5Lit5paH\x07"),1u),CLEARTTY_OK);
        check_equal(f.calls,(size_t)1u); check_true(f.selected);
        check_equal(f.callback_bytes,(size_t)7u); check_equal(f.memory.calls,(size_t)1u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates decode admission refusal before any native effect capacity=%u",capacity) {
        f.memory.fail_at=1u; f.memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(osc52_feed(&f.terminal,vstr_from_cstr("\x1b]52;c;5Lit5paH\x07Z"),1u),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(f.calls,(size_t)0u); check_equal(f.memory.calls,(size_t)1u);
        check_equal(f.terminal.screen.cells[0].codepoint,(uint32_t)' ');
    }
    }
    const cleartty_status errors[]={CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED,CLEARTTY_INVALID_DATA};
    for (size_t i=0u;i<sizeof(errors)/sizeof(*errors);++i) {
    it("releases borrowed text after propagating the exact sink refusal case=%zu",i) {
        f.result=errors[i];
        check_equal(osc52_feed(&f.terminal,vstr_from_cstr("\x1b]52;c;5Lit5paH\x07"),1u),errors[i]);
        check_equal(f.calls,(size_t)1u); check_true(f.selected); check_equal(f.callback_bytes,(size_t)7u);
    }
    }
    for (unsigned operation=0u;operation<3u;++operation) {
    it("does not allocate decoded storage for denied query or empty-clear requests operation=%u",operation) {
        if (operation==0u) check_equal(cleartty_vt_parser_set_clipboard(&f.terminal.parser,0u,&f,osc52_selected_receive),CLEARTTY_OK);
        const char *request=operation==1u?"\x1b]52;c;?\x07":operation==2u?"\x1b]52;c;\x07":"\x1b]52;c;QQ==\x07";
        check_equal(osc52_feed(&f.terminal,vstr_from_cstr(request),1u),CLEARTTY_OK);
        check_equal(f.memory.calls,(size_t)0u); check_equal(f.calls,operation==0u?(size_t)0u:(size_t)1u);
        check_equal(f.callback_bytes,(size_t)0u);
    }
    }
    it("retires malformed decoding scratch before the protocol-defined clear callback") {
        check_equal(osc52_feed(&f.terminal,vstr_from_cstr("\x1b]52;c;A===\x07"),1u),CLEARTTY_OK);
        check_equal(f.calls,(size_t)1u); check_equal(f.callback_bytes,(size_t)0u); check_equal(f.memory.calls,(size_t)1u);
    }
    for (unsigned nul=0u;nul<2u;++nul) {
    it("consumes decoded NUL or invalid UTF8 without a callback or retained candidate nul=%u",nul) {
        const char *request=nul?"\x1b]52;c;QQBC\x07":"\x1b]52;c;/w==\x07";
        check_equal(osc52_feed(&f.terminal,vstr_from_cstr(request),1u),CLEARTTY_OK);
        check_equal(f.calls,(size_t)0u); check_equal(f.memory.calls,(size_t)1u);
    }
    }
}
