#ifndef CLEARTTY_TEST_REGEX_TERMIO_CASES_H
#define CLEARTTY_TEST_REGEX_TERMIO_CASES_H

suite("native regex capture transport") {
    static cleartty_termio io;
    static allocation_probe memory;
    static cleartty_regex_capture_request capture_request;
    static cleartty_regex_current_request current_request;
    const uint32_t pattern[] = {'(','H','[','0','-','9',']',')'};
    before_each() {
        memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        io = (cleartty_termio){.screen_namespace=7u,.lifecycle={.value=TERMIO_RUNNING}};
        io.allocator = allocation_probe_allocator(&memory); check_equal(mtx_init(&io.terminal_lock, mtx_recursive), thrd_success);
        check_equal(cleartty_terminal_init_with_history(io.allocator,&io.terminal,3u,8u,4u),CLEARTTY_OK);
        capture_request = (cleartty_regex_capture_request){.pattern=pattern,.length=8u,.limits={8u,65536u,4096u,1024u*1024u}};
        current_request = (cleartty_regex_current_request){.state={.current=true,.match={.capture_count=42u}}};
    }
    after_each() {
        cleartty_regex_snapshot_destroy(capture_request.snapshot);
        cleartty_terminal_destroy(&io.terminal); mtx_destroy(&io.terminal_lock);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("captures the locked viewport including browsed history with original selected storage") {
        const char output[] = "H0\r\nH1\r\nH2\r\nH3\r\nH4";
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)output,sizeof(output)-1u),CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&io.terminal.screen,1));
        uint64_t generation = io.terminal.screen.generation; size_t bytes = memory.used;
        io.selected.selection = (cleartty_selection){0u,0u,0u,1u,true,false};
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_OK);
        check_equal(capture_request.namespace_id,UINT64_C(7)); check_greater(memory.used,bytes);
        check_equal(cleartty_regex_snapshot_count(capture_request.snapshot),(size_t)3u);
        const cleartty_regex_target *target;
        check_equal(cleartty_regex_snapshot_at(capture_request.snapshot,0u,&target),CLEARTTY_OK);
        check_true(vstr_eq(target->text[1],vstr_from_cstr("H1")));
        check_equal(cleartty_regex_snapshot_at(capture_request.snapshot,2u,&target),CLEARTTY_OK);
        check_true(vstr_eq(target->text[1],vstr_from_cstr("H3")));
        check_equal(io.terminal.screen.generation,generation); check_true(io.selected.selection.active);
    }
    it("revalidates without allocation and rejects another Screen namespace before row comparison") {
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)"H1",2u),CLEARTTY_OK);
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_OK);
        current_request.snapshot = capture_request.snapshot; current_request.namespace_id = capture_request.namespace_id;
        size_t calls = memory.calls; memory.fail_at = calls+1u;
        check_equal(cleartty_termio_regex_current(&io,&current_request),CLEARTTY_OK); check_true(current_request.state.current);
        ++io.screen_namespace;
        check_equal(cleartty_termio_regex_current(&io,&current_request),CLEARTTY_OK); check_false(current_request.state.current);
        check_equal(current_request.state.match.capture_count,(size_t)0u); check_equal(memory.calls,calls);
    }
    it("preserves carrier outputs and rolls back the native selected capture on error") {
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)"H1",2u),CLEARTTY_OK);
        size_t bytes = memory.used; memory.fail_at = memory.calls+1u;
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_OUT_OF_MEMORY);
        check_null(capture_request.snapshot); check_equal(capture_request.namespace_id,UINT64_C(0)); check_equal(memory.used,bytes);
        memory.fail_at = 0u; capture_request.limits.work = 1u;
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(capture_request.snapshot); check_equal(capture_request.namespace_id,UINT64_C(0)); check_equal(memory.used,bytes);
        capture_request.limits.work = 65536u;
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_OK);
        current_request.snapshot = capture_request.snapshot; current_request.namespace_id = capture_request.namespace_id;
        io.terminal.screen.history_count = 5u;
        check_equal(cleartty_termio_regex_current(&io,&current_request),CLEARTTY_INVALID_STATE);
        io.terminal.screen.history_count = 0u;
        check_true(current_request.state.current); check_equal(current_request.state.match.capture_count,(size_t)42u);
    }
    it("rejects stopped IO nonempty captures invalid indices and missing namespace") {
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)"H1",2u),CLEARTTY_OK);
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_OK);
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_INVALID_STATE);
        current_request.snapshot = capture_request.snapshot; current_request.namespace_id = capture_request.namespace_id;
        current_request.index = 1u;
        check_equal(cleartty_termio_regex_current(&io,&current_request),CLEARTTY_INVALID_ARGUMENT);
        current_request.index = 0u; current_request.namespace_id = 0u;
        check_equal(cleartty_termio_regex_current(&io,&current_request),CLEARTTY_INVALID_ARGUMENT);
        current_request.namespace_id = capture_request.namespace_id; state_exchange(&io.lifecycle, TERMIO_STOPPED);
        check_equal(cleartty_termio_regex_current(&io,&current_request),CLEARTTY_INVALID_STATE);
        check_equal(current_request.state.match.capture_count,(size_t)42u);
        cleartty_regex_snapshot_destroy(capture_request.snapshot); capture_request.snapshot = NULL; capture_request.namespace_id = 0u;
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_termio_regex_capture(NULL,&capture_request),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_regex_current(&io,NULL),CLEARTTY_INVALID_ARGUMENT);
    }
    it("rejects namespace exhaustion before allocating a replacement or issuing native PTY resize") {
        size_t calls = memory.calls, bytes = memory.used; io.screen_namespace = UINT64_MAX;
        /* No PTY exists in this isolated native owner: reaching its adapter is
         * invalid. Exhaustion must reject before that externally visible step. */
        check_equal(cleartty_termio_resize(&io,9u,4u),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(io.screen_namespace,UINT64_MAX); check_equal(memory.calls,calls); check_equal(memory.used,bytes);
        io.screen_namespace = 0u;
        check_equal(cleartty_termio_resize(&io,9u,4u),CLEARTTY_INVALID_STATE); check_equal(memory.calls,calls);
    }
    it("propagates reader errors without allocating or publishing while admitting normal EOF text") {
        check_equal(cleartty_terminal_feed(&io.terminal,(const uint8_t *)"H1",2u),CLEARTTY_OK);
        size_t calls = memory.calls; io.reader_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_IO_ERROR);
        check_null(capture_request.snapshot); check_equal(capture_request.namespace_id,UINT64_C(0)); check_equal(memory.calls,calls);
        io.reader_status = CLEARTTY_CLOSED;
        check_equal(cleartty_termio_regex_capture(&io,&capture_request),CLEARTTY_OK);
        current_request.snapshot = capture_request.snapshot; current_request.namespace_id = capture_request.namespace_id;
        io.reader_status = CLEARTTY_INVALID_DATA;
        check_equal(cleartty_termio_regex_current(&io,&current_request),CLEARTTY_INVALID_DATA);
        check_equal(current_request.state.match.capture_count,(size_t)42u);
        io.reader_status = CLEARTTY_CLOSED;
        check_equal(cleartty_termio_regex_current(&io,&current_request),CLEARTTY_OK); check_true(current_request.state.current);
    }
}
#endif
