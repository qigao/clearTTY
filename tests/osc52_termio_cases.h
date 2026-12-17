#include <core/fmt.h>
#include "sync_output_fixture.h"
/* Included after the real native implementation. Workers are stopped/joined
 * before fault injection; only the fixture's sole controller then drives the
 * installed parser sink, FIFO and GUI port. Real worker/ConPTY coverage lives
 * in app_session_test, not in these deterministic ownership checks. */
typedef struct osc52_io_probe {
    unsigned reads,writes;
    size_t maximum;
    const char *value;
    tstr written;
    cleartty_status status;
    bool partial,null_success,read_written,foreign;
} osc52_io_probe;
static allocation_probe osc52_foreign={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
static cleartty_status osc52_io_read(void *self,stl_allocator allocator,size_t maximum,cleartty_owned_bytes *out) {
    osc52_io_probe *p = self; ++p->reads; p->maximum = maximum;
    if ((p->status == CLEARTTY_OK && !p->null_success) || p->partial) {
        /* Deliberately wrong provider provenance for consumer admission tests. */
        stl_allocator chosen=p->foreign?allocation_probe_allocator(&osc52_foreign):allocator;
        cleartty_status status=cleartty_owned_bytes_copy(chosen,vstr_from_cstr(p->read_written ? p->written : p->value),CLEARTTY_INPUT_MAX_TEXT_BYTES,out);
        if (status!=CLEARTTY_OK) return status;
    }
    return p->status;
}
static cleartty_status osc52_io_write(void *self, vstr text) {
    osc52_io_probe *p = self; ++p->writes; tstr_free(p->written); p->written = tstr_from_v(text);
    return p->written == NULL ? CLEARTTY_OUT_OF_MEMORY : p->status;
}
CMETA_IMPLEMENTS(cleartty_clipboard_port,osc52_io,0u,.read=osc52_io_read,.write=osc52_io_write);

static void osc52_exchange_with_child(cleartty_termio *io, const cleartty_clipboard_port *port, bool read) {
    check_equal(sync_output_wait_title(io,"osc52-ready"),CLEARTTY_OK);
    check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"g",1u),CLEARTTY_OK);
    check_equal(sync_output_wait_title(io,"osc52-pending"),CLEARTTY_OK);
    check_equal(cleartty_termio_service_clipboard(io,port),CLEARTTY_OK);
    if (read) {
        check_equal(termio_fixture_feed_output(io,"\x1b]52;c;?\x07"),CLEARTTY_OK);
        check_equal(cleartty_termio_service_clipboard(io,port),CLEARTTY_OK);
    }
    /* The sentinel follows the reply in the same input queue. It lets the
     * child report a filtered reply without waiting for missing bytes. */
    check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"z",1u),CLEARTTY_OK);
}
/* The real ConPTY carries clipboard writes and the child's input. Feed the
 * read request at the parser boundary because the system host can consume it. */
suite("native ConPTY OSC52 exchange") {
    static cleartty_termio *io;
    static tstr command;
    static osc52_io_probe p;
    static cleartty_clipboard_port port;
    before_each() { p = (osc52_io_probe){.value="sentinel"}; port = osc52_io_as_cleartty_clipboard_port(&p); }
    after_each() { cleartty_termio_destroy(io); io = NULL; tstr_free(command); command = NULL; tstr_free(p.written); p.written = NULL; }
    it("never logs clipboard query bytes when a real child's expected reply mismatches") {
        p.value = "PRIVATE-CLIPBOARD-DATA";
        command = tstr_format("\"{}\" --osc52-mode 1 c2VudGluZWw=",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        cleartty_session_options options = {.cols=40u,.rows=4u,.command_line=tstr_to_v(command),.history_rows=4u,
            .cell_width=8u,.cell_height=16u,.cursor_style=CLEARTTY_CURSOR_STEADY_BLOCK,
            .colors=cleartty_terminal_colors_defaults(),.clipboard_permissions=CLEARTTY_OSC52_READ};
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(),&options,&io),CLEARTTY_OK);
        osc52_exchange_with_child(io,&port,true);
        uint32_t code;
        check_equal(cleartty_pty_wait(io->pty,3000u,&code),CLEARTTY_OK);
        check_true(code == 185u || code == 188u);
        check_equal(p.reads,1u); check_equal(p.writes,0u);
        char output[2048]; size_t length;
        check_equal(cleartty_termio_copy_for_clipboard(io,output,sizeof(output),&length),CLEARTTY_OK);
        check_null(strstr(output,"PRIVATE-CLIPBOARD-DATA"));
        if (code == 185u) {
            const char *marker = strstr(output,"input-mismatch");
            check_not_null(marker); check_equal(marker,"input-mismatch");
        }
    }
    for (unsigned permissions = 0u; permissions < 4u; ++permissions) {
    it("exchanges exact protocol bytes with a real child through the selected clipboard port permissions=%u",permissions) {
        bool read = (permissions & CLEARTTY_OSC52_READ) != 0u,write = (permissions & CLEARTTY_OSC52_WRITE) != 0u;
        p.read_written = write;
        command = tstr_format("\"{}\" --osc52-mode {} {}",CLEARTTY_PTY_CHILD_PATH,read ? "1" : "0",write ? "5Lit5paHDQo=" : "c2VudGluZWw=");
        check_not_null(command);
        cleartty_session_options options = {.cols=40u,.rows=4u,.command_line=tstr_to_v(command),.history_rows=4u,
            .cell_width=8u,.cell_height=16u,.cursor_style=CLEARTTY_CURSOR_STEADY_BLOCK,
            .colors=cleartty_terminal_colors_defaults(),.clipboard_permissions=permissions};
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(),&options,&io),CLEARTTY_OK);
        osc52_exchange_with_child(io,&port,read);
        check_equal(p.reads,read ? 1u : 0u); check_equal(p.writes,write ? 1u : 0u);
        if (write) check_equal(p.written,"中文\r\n");
        uint32_t code;
        check_equal(cleartty_pty_wait(io->pty,3000u,&code),CLEARTTY_OK);
        check_true(code == 0u || (read && code == 188u));
    }
    }
}
static cleartty_status osc52_io_feed(cleartty_termio *io, const char *text) {
    return cleartty_terminal_feed(&io->terminal,(const uint8_t *)text,strlen(text));
}
suite("native bounded OSC52 ownership") {
    static cleartty_termio *io;
    static allocation_probe memory;
    static osc52_io_probe p;
    static cleartty_clipboard_port port;
    static tstr text;
    static cleartty_owned_bytes frame;
    before_each() {
        memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        p = (osc52_io_probe){.value="中文\r\n"}; port = osc52_io_as_cleartty_clipboard_port(&p);
        check_equal(cleartty_termio_create_with_history(allocation_probe_allocator(&memory),8u,3u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""),4u,&io),CLEARTTY_OK);
        check_equal(cleartty_termio_stop(io),CLEARTTY_OK);
        /* A quiescent private fixture marks service enabled without restarting
         * joined workers. The queue/input ring are still the actual owners. */
        state_exchange(&io->lifecycle, TERMIO_RUNNING); io->reader_status = CLEARTTY_OK;
        check_equal(cleartty_vt_parser_set_clipboard(&io->terminal.parser,CLEARTTY_OSC52_READ|CLEARTTY_OSC52_WRITE,io,termio_clipboard),CLEARTTY_OK);
    }
    after_each() {
        if (io != NULL) { state_exchange(&io->lifecycle, TERMIO_STOPPED); cleartty_termio_destroy(io); io = NULL; }
        tstr_free(p.written); p.written = NULL; tstr_free(text); cleartty_owned_bytes_destroy(&frame); text = NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("copies parser storage before publication and sends query bytes without paste framing") {
        size_t retained = memory.used;
        check_equal(osc52_io_feed(io,"\x1b]52;c;5Lit5paH\x07\x1b]52;s;?\x1b\\"),CLEARTTY_OK);
        check_equal(p.reads,0u); check_equal(p.writes,0u);
        memset(io->terminal.parser.osc_bytes,0xcc,sizeof(io->terminal.parser.osc_bytes));
        io->terminal.screen.input_modes.bracketed_paste = true;
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_OK);
        check_equal(p.writes,1u); check_equal(p.reads,0u); check_equal(p.written,"中文");
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_OK);
        check_equal(p.reads,1u); check_equal(p.maximum,(size_t)CLEARTTY_OSC52_MAX_TEXT_BYTES);
        size_t count; uint8_t *bytes = spsc_ring_read_acquire(io->input_ring,&count);
        const char expected[] = "\x1b]52;s;5Lit5paHDQo=\x1b\\";
        check_equal(count,sizeof(expected)-1u); check_equal(bytes,expected,count);
        spsc_ring_read_release(io->input_ring,count);
        check_equal(memory.used,retained); check_equal(io->clipboard.bytes,(size_t)0u);
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_OK); check_equal(p.reads,1u);
    }
    it("bounds the pointer FIFO to31 requests and reuses slots without coalescing") {
        for (unsigned i = 0u; i < 31u; ++i) check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_OK);
        size_t retained = memory.used;
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_CAPACITY_EXCEEDED); check_equal(memory.used,retained);
        for (unsigned i = 0u; i < 31u; ++i) {
            check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_OK); check_equal(p.reads,i+1u);
            if (i == 0u) check_equal(osc52_io_feed(io,"\x1b]52;c;\x07"),CLEARTTY_OK);
        }
        check_equal(p.writes,0u); check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_OK);
        check_equal(p.writes,1u); check_equal(p.written,""); check_equal(io->clipboard.bytes,(size_t)0u);
    }
    it("rejects the queued byte budget after decoding without allocating or publishing a second request") {
        text = tstr_new_len(NULL,CLEARTTY_OSC52_MAX_TEXT_BYTES); check_not_null(text); memset(text,'A',tstr_len(text));
        check_equal(cleartty_osc52_reply(cleartty_heap_allocator(),'c',tstr_to_v(text),&frame),CLEARTTY_OK);
        check_equal(osc52_io_feed(io,frame.bytes.data),CLEARTTY_OK); size_t calls = memory.calls,retained = memory.used;
        check_equal(io->clipboard.bytes,sizeof(clipboard_exchange_message)+tstr_len(text));
        check_equal(osc52_io_feed(io,frame.bytes.data),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,calls+1u); check_equal(memory.used,retained);
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_OK); check_equal(tstr_len(p.written),tstr_len(text));
        check_equal(osc52_io_feed(io,frame.bytes.data),CLEARTTY_OK);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (size_t point=1u;point<=2u;++point) {
    it("propagates selected decode or request allocation failure without publishing capacity=%u point=%zu",capacity,point) {
        size_t retained = memory.used; memory.fail_at = memory.calls+point;
        memory.failure = capacity ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(osc52_io_feed(io,"\x1b]52;c;QQ==\x07"),capacity ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls,memory.fail_at); check_equal(memory.used,retained); check_equal(io->clipboard.bytes,(size_t)0u);
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_OK); check_equal(p.writes,0u);
    }
    }
    }
    for (unsigned exact = 0u; exact < 2u; ++exact) {
    it("admits the exact overlapping decode and request peak and refuses peak minus one exact=%u",exact) {
        size_t retained=memory.used, request_bytes=sizeof(clipboard_exchange_message)+1u;
        /* QQ== uses three output-capacity bytes plus the owner terminator,
         * still live while the FIFO copies its one decoded text byte. */
        size_t peak=retained+4u+request_bytes;
        memory.peak=retained; memory.limit=peak-(exact ? 0u : 1u);
        check_equal(osc52_io_feed(io,"\x1b]52;c;QQ==\x07"),exact ? CLEARTTY_OK : CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.used,exact ? retained+request_bytes : retained);
        if (exact) check_equal(memory.peak,peak);
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_OK); check_equal(p.writes,exact ? 1u : 0u);
        check_equal(memory.used,retained);
    }
    }
    const cleartty_status failures[] = {CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED,CLEARTTY_INVALID_DATA,CLEARTTY_TIMEOUT,CLEARTTY_DEPENDENCY_ERROR};
    for (size_t i = 0u; i < sizeof(failures)/sizeof(*failures); ++i) {
    it("releases partial native query output and latches failure without retry case=%zu",i) {
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_OK);
        p.partial = true; p.status = failures[i];
        check_equal(cleartty_termio_service_clipboard(io,&port),failures[i]); check_equal(p.reads,1u);
        check_equal(io->clipboard.bytes,(size_t)0u); check_equal(spsc_ring_read_available(io->input_ring),(size_t)0u);
        check_equal(cleartty_termio_service_clipboard(io,&port),failures[i]); check_equal(p.reads,1u);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=2u;++point) {
    it("cleans selected clipboard result and complete reply refusal capacity=%u point=%zu",capacity,point) {
        size_t baseline=memory.used;
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_OK);
        memory.fail_at=memory.calls+point; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        cleartty_status expected=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
        check_equal(cleartty_termio_service_clipboard(io,&port),expected);
        check_equal(p.reads,1u); check_equal(memory.used,baseline); check_equal(io->clipboard.bytes,(size_t)0u);
        check_equal(spsc_ring_read_available(io->input_ring),(size_t)0u);
        check_equal(cleartty_termio_service_clipboard(io,&port),expected); check_equal(p.reads,1u);
    }
    }
    }
    for (unsigned failed=0u;failed<2u;++failed) {
    it("releases actual foreign provider owner and refuses successful wrong domain failed=%u",failed) {
        size_t baseline=memory.used;
        p.foreign=true; p.partial=failed!=0u; p.status=failed!=0u?CLEARTTY_TIMEOUT:CLEARTTY_OK;
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_OK);
        check_equal(cleartty_termio_service_clipboard(io,&port),failed!=0u?CLEARTTY_TIMEOUT:CLEARTTY_INVALID_DATA);
        check_equal(osc52_foreign.used,(size_t)0u); check_equal(osc52_foreign.live,(size_t)0u);
        check_equal(memory.used,baseline); check_equal(spsc_ring_read_available(io->input_ring),(size_t)0u);
    }
    }
    it("rejects an oversized provider result and frees its selected extent") {
        text=tstr_new_len(NULL,CLEARTTY_OSC52_MAX_TEXT_BYTES+1u); check_not_null(text);
        memset(text,'A',tstr_len(text)); p.value=text; size_t baseline=memory.used;
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_OK);
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.used,baseline); check_equal(spsc_ring_read_available(io->input_ring),(size_t)0u);
    }
    it("rejects successful NULL native output and never publishes a reply prefix") {
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_OK); p.null_success = true;
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_INVALID_DATA);
        check_equal(spsc_ring_read_available(io->input_ring),(size_t)0u); check_equal(io->clipboard.bytes,(size_t)0u);
    }
    for (unsigned oversized = 0u; oversized < 2u; ++oversized) {
    it("validates native query text before encoding or publishing oversized=%u",oversized) {
        if (oversized) {
            text = tstr_new_len(NULL,CLEARTTY_OSC52_MAX_TEXT_BYTES+1u); check_not_null(text); memset(text,'A',tstr_len(text));
            p.value = text;
        } else p.value = "\xc0\xaf";
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_OK);
        check_equal(cleartty_termio_service_clipboard(io,&port),oversized ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA);
        check_equal(p.reads,1u); check_equal(io->clipboard.bytes,(size_t)0u);
        check_equal(spsc_ring_read_available(io->input_ring),(size_t)0u);
    }
    }
    it("keeps a full GUI input ring intact when an entire query reply is refused") {
        uint8_t *bytes = spsc_ring_write_acquire(io->input_ring,TERMIO_INPUT_MAX_BYTES); check_not_null(bytes);
        memset(bytes,'X',TERMIO_INPUT_MAX_BYTES); spsc_ring_write_release(io->input_ring,TERMIO_INPUT_MAX_BYTES);
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_OK);
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_CAPACITY_EXCEEDED); check_equal(p.reads,1u);
        check_equal(spsc_ring_read_available(io->input_ring),(size_t)TERMIO_INPUT_MAX_BYTES);
        size_t count; bytes = spsc_ring_read_acquire(io->input_ring,&count);
        for (size_t i = 0u; i < count; ++i) check_equal(bytes[i],(uint8_t)'X');
    }
    it("rejects an incompatible synchronous-input owner before accessing native clipboard text") {
        state_exchange(&io->input_mode, 1);
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),CLEARTTY_OK);
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_INVALID_STATE);
        check_equal(p.reads,0u); check_equal(p.writes,0u); check_equal(io->clipboard.bytes,(size_t)0u);
        check_equal(spsc_ring_read_available(io->input_ring),(size_t)0u);
    }
    it("cancels queued native access after EOF and frees pending records after joined shutdown") {
        check_equal(osc52_io_feed(io,"\x1b]52;c;QQ==\x07\x1b]52;c;?\x07"),CLEARTTY_OK);
        io->reader_status = CLEARTTY_CLOSED;
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_OK); check_equal(p.writes,0u); check_equal(p.reads,0u);
        check_greater(io->clipboard.bytes,(size_t)0u); state_exchange(&io->lifecycle, TERMIO_STOPPED);
        check_equal(cleartty_termio_service_clipboard(io,&port),CLEARTTY_INVALID_STATE);
        cleartty_termio_destroy(io); io = NULL; check_equal(memory.used,(size_t)0u);
        check_equal(p.reads,0u); check_equal(p.writes,0u);
    }
}
