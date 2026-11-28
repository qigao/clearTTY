#include <core/fmt.h>
/* Included after the real native implementation. Workers are stopped/joined
 * before fault injection; only the fixture's sole controller then drives the
 * installed parser sink, FIFO and GUI port. Real worker/ConPTY coverage lives
 * in app_session_test, not in these deterministic ownership checks. */
typedef struct osc52_io_probe {
    unsigned reads,writes;
    size_t maximum;
    const char *value;
    tstr written;
    gty_status status;
    bool partial,null_success,read_written,foreign;
} osc52_io_probe;
static allocation_probe osc52_foreign={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
static gty_status osc52_io_read(void *self,stl_allocator allocator,size_t maximum,gty_owned_bytes *out) {
    osc52_io_probe *p = self; ++p->reads; p->maximum = maximum;
    if ((p->status == GTY_OK && !p->null_success) || p->partial) {
        /* Deliberately wrong provider provenance for consumer admission tests. */
        stl_allocator chosen=p->foreign?allocation_probe_allocator(&osc52_foreign):allocator;
        gty_status status=gty_owned_bytes_copy(chosen,vstr_from_cstr(p->read_written ? p->written : p->value),GTY_INPUT_MAX_TEXT_BYTES,out);
        if (status!=GTY_OK) return status;
    }
    return p->status;
}
static gty_status osc52_io_write(void *self, vstr text) {
    osc52_io_probe *p = self; ++p->writes; tstr_free(p->written); p->written = tstr_from_v(text);
    return p->written == NULL ? GTY_OUT_OF_MEMORY : p->status;
}
CMETA_IMPLEMENTS(gty_clipboard_port,osc52_io,0u,.read=osc52_io_read,.write=osc52_io_write);
/* These tests retain the real ConPTY/reader/writer/parser and inject only the
 * platform clipboard port. Separate app tests require the actual OS clipboard. */
suite("native ConPTY OSC52 exchange") {
    static gty_termio *io;
    static tstr command;
    static osc52_io_probe p;
    static gty_clipboard_port port;
    before_each() { p = (osc52_io_probe){.value="sentinel"}; port = gty_clipboard_port_bind(&p,&osc52_io_vtable); }
    after_each() { gty_termio_destroy(io); io = NULL; tstr_free(command); command = NULL; tstr_free(p.written); p.written = NULL; }
    it("never logs clipboard query bytes when a real child's expected reply mismatches") {
        p.value = "PRIVATE-CLIPBOARD-DATA";
        command = tstr_format("\"{}\" --osc52-mode 1 c2VudGluZWw=",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_session_options options = {.cols=40u,.rows=4u,.command_line=tstr_to_v(command),.history_rows=4u,
            .cell_width=8u,.cell_height=16u,.cursor_style=GTY_CURSOR_STEADY_BLOCK,
            .colors=gty_terminal_colors_defaults(),.clipboard_permissions=GTY_OSC52_READ};
        check_equal(gty_termio_launch(gty_heap_allocator(),&options,&io),GTY_OK);
        bool sent = false; gty_status exited = GTY_TIMEOUT; uint32_t code = UINT32_MAX;
        ULONGLONG deadline = GetTickCount64()+4000u;
        do {
            check_equal(gty_termio_service_clipboard(io,&port),GTY_OK);
            char title[64]; size_t length; uint64_t generation;
            check_equal(gty_termio_copy_title(io,title,sizeof(title),&length,&generation),GTY_OK);
            if (!sent && strcmp(title,"osc52-ready") == 0) { check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"g",1u),GTY_OK); sent = true; }
            exited = gty_termio_poll_exit(io,&code); if (exited != GTY_TIMEOUT) break;
            Sleep(10u);
        } while (GetTickCount64() < deadline);
        check_equal(exited,GTY_OK); check_equal(code,185u); check_equal(p.reads,1u); check_equal(p.writes,0u);
        char output[2048]; size_t length;
        check_equal(gty_termio_copy_for_clipboard(io,output,sizeof(output),&length),GTY_OK);
        const char *marker = strstr(output,"input-mismatch"); check_not_null(marker); check_equal(marker,"input-mismatch");
    }
    for (unsigned permissions = 0u; permissions < 4u; ++permissions) {
    it("exchanges exact protocol bytes with a real child through the selected clipboard port permissions=%u",permissions) {
        bool read = (permissions & GTY_OSC52_READ) != 0u,write = (permissions & GTY_OSC52_WRITE) != 0u;
        p.read_written = write;
        command = tstr_format("\"{}\" --osc52-mode {} {}",CLEARTTY_PTY_CHILD_PATH,read ? "1" : "0",write ? "5Lit5paHDQo=" : "c2VudGluZWw=");
        check_not_null(command);
        gty_session_options options = {.cols=40u,.rows=4u,.command_line=tstr_to_v(command),.history_rows=4u,
            .cell_width=8u,.cell_height=16u,.cursor_style=GTY_CURSOR_STEADY_BLOCK,
            .colors=gty_terminal_colors_defaults(),.clipboard_permissions=permissions};
        check_equal(gty_termio_launch(gty_heap_allocator(),&options,&io),GTY_OK);
        bool sent = false,checked = false; ULONGLONG deadline = GetTickCount64()+4000u;
        do {
            check_equal(gty_termio_service_clipboard(io,&port),GTY_OK);
            char title[64]; size_t length; uint64_t generation;
            check_equal(gty_termio_copy_title(io,title,sizeof(title),&length,&generation),GTY_OK);
            if (!sent && strcmp(title,"osc52-ready") == 0) {
                check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"g",1u),GTY_OK); sent = true;
            }
            if (strcmp(title,"osc52-checked") == 0) { checked = true; break; }
            Sleep(10u);
        } while (GetTickCount64() < deadline);
        if (!checked) {
            char output[2048]; size_t length;
            if (gty_termio_copy_for_clipboard(io,output,sizeof(output),&length) == GTY_OK) info("OSC52 child output: %s",output);
        }
        check_true(checked); check_equal(gty_termio_service_clipboard(io,&port),GTY_OK);
        check_equal(p.reads,read ? 1u : 0u); check_equal(p.writes,write ? 1u : 0u);
        if (write) check_equal(p.written,"中文\r\n");
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"z",1u),GTY_OK);
        gty_status status; uint32_t code = UINT32_MAX; deadline = GetTickCount64()+3000u;
        do { status = gty_termio_poll_exit(io,&code); if (status != GTY_TIMEOUT) break; Sleep(10u); } while (GetTickCount64() < deadline);
        check_equal(status,GTY_OK); check_equal(code,0u);
    }
    }
}
static gty_status osc52_io_feed(gty_termio *io, const char *text) {
    return gty_terminal_feed(&io->terminal,(const uint8_t *)text,strlen(text));
}
suite("native bounded OSC52 ownership") {
    static gty_termio *io;
    static allocation_probe memory;
    static osc52_io_probe p;
    static gty_clipboard_port port;
    static tstr text;
    static gty_owned_bytes frame;
    before_each() {
        memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        p = (osc52_io_probe){.value="中文\r\n"}; port = gty_clipboard_port_bind(&p,&osc52_io_vtable);
        check_equal(gty_termio_create_with_history(allocation_probe_allocator(&memory),8u,3u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\""),4u,&io),GTY_OK);
        check_equal(gty_termio_stop(io),GTY_OK);
        /* A quiescent private fixture marks service enabled without restarting
         * joined workers. The queue/input ring are still the actual owners. */
        io->lifecycle = GTY_TERMIO_RUNNING; io->reader_status = GTY_OK;
        check_equal(gty_vt_parser_set_clipboard(&io->terminal.parser,GTY_OSC52_READ|GTY_OSC52_WRITE,io,gty_termio_clipboard),GTY_OK);
    }
    after_each() {
        if (io != NULL) { io->lifecycle = GTY_TERMIO_STOPPED; gty_termio_destroy(io); io = NULL; }
        tstr_free(p.written); p.written = NULL; tstr_free(text); gty_owned_bytes_destroy(&frame); text = NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("copies parser storage before publication and sends query bytes without paste framing") {
        size_t retained = memory.used;
        check_equal(osc52_io_feed(io,"\x1b]52;c;5Lit5paH\x07\x1b]52;s;?\x1b\\"),GTY_OK);
        check_equal(p.reads,0u); check_equal(p.writes,0u);
        memset(io->terminal.parser.osc_bytes,0xcc,sizeof(io->terminal.parser.osc_bytes));
        io->terminal.screen.input_modes.bracketed_paste = true;
        check_equal(gty_termio_service_clipboard(io,&port),GTY_OK);
        check_equal(p.writes,1u); check_equal(p.reads,0u); check_equal(p.written,"中文");
        check_equal(gty_termio_service_clipboard(io,&port),GTY_OK);
        check_equal(p.reads,1u); check_equal(p.maximum,(size_t)GTY_OSC52_MAX_TEXT_BYTES);
        size_t count; uint8_t *bytes = ring_spsc_read_acquire(io->input_ring,&count);
        const char expected[] = "\x1b]52;s;5Lit5paHDQo=\x1b\\";
        check_equal(count,sizeof(expected)-1u); check_equal(bytes,expected,count);
        ring_spsc_read_release(io->input_ring,count);
        check_equal(memory.used,retained); check_equal(io->clipboard_bytes,(size_t)0u);
        check_equal(gty_termio_service_clipboard(io,&port),GTY_OK); check_equal(p.reads,1u);
    }
    it("bounds the pointer FIFO to31 requests and reuses slots without coalescing") {
        for (unsigned i = 0u; i < 31u; ++i) check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_OK);
        size_t retained = memory.used;
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_CAPACITY_EXCEEDED); check_equal(memory.used,retained);
        for (unsigned i = 0u; i < 31u; ++i) {
            check_equal(gty_termio_service_clipboard(io,&port),GTY_OK); check_equal(p.reads,i+1u);
            if (i == 0u) check_equal(osc52_io_feed(io,"\x1b]52;c;\x07"),GTY_OK);
        }
        check_equal(p.writes,0u); check_equal(gty_termio_service_clipboard(io,&port),GTY_OK);
        check_equal(p.writes,1u); check_equal(p.written,""); check_equal(io->clipboard_bytes,(size_t)0u);
    }
    it("rejects the queued byte budget after decoding without allocating or publishing a second request") {
        text = tstr_new_len(NULL,GTY_OSC52_MAX_TEXT_BYTES); check_not_null(text); memset(text,'A',tstr_len(text));
        check_equal(gty_osc52_reply(gty_heap_allocator(),'c',tstr_to_v(text),&frame),GTY_OK);
        check_equal(osc52_io_feed(io,frame.bytes.data),GTY_OK); size_t calls = memory.calls,retained = memory.used;
        check_equal(io->clipboard_bytes,sizeof(gty_termio_clipboard_message)+tstr_len(text));
        check_equal(osc52_io_feed(io,frame.bytes.data),GTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,calls+1u); check_equal(memory.used,retained);
        check_equal(gty_termio_service_clipboard(io,&port),GTY_OK); check_equal(tstr_len(p.written),tstr_len(text));
        check_equal(osc52_io_feed(io,frame.bytes.data),GTY_OK);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (size_t point=1u;point<=2u;++point) {
    it("propagates selected decode or request allocation failure without publishing capacity=%u point=%zu",capacity,point) {
        size_t retained = memory.used; memory.fail_at = memory.calls+point;
        memory.failure = capacity ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(osc52_io_feed(io,"\x1b]52;c;QQ==\x07"),capacity ? GTY_CAPACITY_EXCEEDED : GTY_OUT_OF_MEMORY);
        check_equal(memory.calls,memory.fail_at); check_equal(memory.used,retained); check_equal(io->clipboard_bytes,(size_t)0u);
        check_equal(gty_termio_service_clipboard(io,&port),GTY_OK); check_equal(p.writes,0u);
    }
    }
    }
    for (unsigned exact = 0u; exact < 2u; ++exact) {
    it("admits the exact overlapping decode and request peak and refuses peak minus one exact=%u",exact) {
        size_t retained=memory.used, request_bytes=sizeof(gty_termio_clipboard_message)+1u;
        /* QQ== uses three output-capacity bytes plus the owner terminator,
         * still live while the FIFO copies its one decoded text byte. */
        size_t peak=retained+4u+request_bytes;
        memory.peak=retained; memory.limit=peak-(exact ? 0u : 1u);
        check_equal(osc52_io_feed(io,"\x1b]52;c;QQ==\x07"),exact ? GTY_OK : GTY_CAPACITY_EXCEEDED);
        check_equal(memory.used,exact ? retained+request_bytes : retained);
        if (exact) check_equal(memory.peak,peak);
        check_equal(gty_termio_service_clipboard(io,&port),GTY_OK); check_equal(p.writes,exact ? 1u : 0u);
        check_equal(memory.used,retained);
    }
    }
    const gty_status failures[] = {GTY_OUT_OF_MEMORY,GTY_CAPACITY_EXCEEDED,GTY_INVALID_DATA,GTY_TIMEOUT,GTY_DEPENDENCY_ERROR};
    for (size_t i = 0u; i < sizeof(failures)/sizeof(*failures); ++i) {
    it("releases partial native query output and latches failure without retry case=%zu",i) {
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_OK);
        p.partial = true; p.status = failures[i];
        check_equal(gty_termio_service_clipboard(io,&port),failures[i]); check_equal(p.reads,1u);
        check_equal(io->clipboard_bytes,(size_t)0u); check_equal(ring_spsc_read_available(io->input_ring),(size_t)0u);
        check_equal(gty_termio_service_clipboard(io,&port),failures[i]); check_equal(p.reads,1u);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=2u;++point) {
    it("cleans selected clipboard result and complete reply refusal capacity=%u point=%zu",capacity,point) {
        size_t baseline=memory.used;
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_OK);
        memory.fail_at=memory.calls+point; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        gty_status expected=capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY;
        check_equal(gty_termio_service_clipboard(io,&port),expected);
        check_equal(p.reads,1u); check_equal(memory.used,baseline); check_equal(io->clipboard_bytes,(size_t)0u);
        check_equal(ring_spsc_read_available(io->input_ring),(size_t)0u);
        check_equal(gty_termio_service_clipboard(io,&port),expected); check_equal(p.reads,1u);
    }
    }
    }
    for (unsigned failed=0u;failed<2u;++failed) {
    it("releases actual foreign provider owner and refuses successful wrong domain failed=%u",failed) {
        size_t baseline=memory.used;
        p.foreign=true; p.partial=failed!=0u; p.status=failed!=0u?GTY_TIMEOUT:GTY_OK;
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_OK);
        check_equal(gty_termio_service_clipboard(io,&port),failed!=0u?GTY_TIMEOUT:GTY_INVALID_DATA);
        check_equal(osc52_foreign.used,(size_t)0u); check_equal(osc52_foreign.live,(size_t)0u);
        check_equal(memory.used,baseline); check_equal(ring_spsc_read_available(io->input_ring),(size_t)0u);
    }
    }
    it("rejects an oversized provider result and frees its selected extent") {
        text=tstr_new_len(NULL,GTY_OSC52_MAX_TEXT_BYTES+1u); check_not_null(text);
        memset(text,'A',tstr_len(text)); p.value=text; size_t baseline=memory.used;
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_OK);
        check_equal(gty_termio_service_clipboard(io,&port),GTY_CAPACITY_EXCEEDED);
        check_equal(memory.used,baseline); check_equal(ring_spsc_read_available(io->input_ring),(size_t)0u);
    }
    it("rejects successful NULL native output and never publishes a reply prefix") {
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_OK); p.null_success = true;
        check_equal(gty_termio_service_clipboard(io,&port),GTY_INVALID_DATA);
        check_equal(ring_spsc_read_available(io->input_ring),(size_t)0u); check_equal(io->clipboard_bytes,(size_t)0u);
    }
    for (unsigned oversized = 0u; oversized < 2u; ++oversized) {
    it("validates native query text before encoding or publishing oversized=%u",oversized) {
        if (oversized) {
            text = tstr_new_len(NULL,GTY_OSC52_MAX_TEXT_BYTES+1u); check_not_null(text); memset(text,'A',tstr_len(text));
            p.value = text;
        } else p.value = "\xc0\xaf";
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_OK);
        check_equal(gty_termio_service_clipboard(io,&port),oversized ? GTY_CAPACITY_EXCEEDED : GTY_INVALID_DATA);
        check_equal(p.reads,1u); check_equal(io->clipboard_bytes,(size_t)0u);
        check_equal(ring_spsc_read_available(io->input_ring),(size_t)0u);
    }
    }
    it("keeps a full GUI input ring intact when an entire query reply is refused") {
        uint8_t *bytes = ring_spsc_write_acquire(io->input_ring,GTY_TERMIO_INPUT_MAX_BYTES); check_not_null(bytes);
        memset(bytes,'X',GTY_TERMIO_INPUT_MAX_BYTES); ring_spsc_write_release(io->input_ring,GTY_TERMIO_INPUT_MAX_BYTES);
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_OK);
        check_equal(gty_termio_service_clipboard(io,&port),GTY_CAPACITY_EXCEEDED); check_equal(p.reads,1u);
        check_equal(ring_spsc_read_available(io->input_ring),(size_t)GTY_TERMIO_INPUT_MAX_BYTES);
        size_t count; bytes = ring_spsc_read_acquire(io->input_ring,&count);
        for (size_t i = 0u; i < count; ++i) check_equal(bytes[i],(uint8_t)'X');
    }
    it("rejects an incompatible synchronous-input owner before accessing native clipboard text") {
        io->input_mode = 1;
        check_equal(osc52_io_feed(io,"\x1b]52;c;?\x07"),GTY_OK);
        check_equal(gty_termio_service_clipboard(io,&port),GTY_INVALID_STATE);
        check_equal(p.reads,0u); check_equal(p.writes,0u); check_equal(io->clipboard_bytes,(size_t)0u);
        check_equal(ring_spsc_read_available(io->input_ring),(size_t)0u);
    }
    it("cancels queued native access after EOF and frees pending records after joined shutdown") {
        check_equal(osc52_io_feed(io,"\x1b]52;c;QQ==\x07\x1b]52;c;?\x07"),GTY_OK);
        io->reader_status = GTY_CLOSED;
        check_equal(gty_termio_service_clipboard(io,&port),GTY_OK); check_equal(p.writes,0u); check_equal(p.reads,0u);
        check_greater(io->clipboard_bytes,(size_t)0u); io->lifecycle = GTY_TERMIO_STOPPED;
        check_equal(gty_termio_service_clipboard(io,&port),GTY_INVALID_STATE);
        gty_termio_destroy(io); io = NULL; check_equal(memory.used,(size_t)0u);
        check_equal(p.reads,0u); check_equal(p.writes,0u);
    }
}
