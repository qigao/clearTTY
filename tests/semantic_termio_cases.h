#ifndef CLEARTTY_TEST_SEMANTIC_TERMIO_CASES_H
#define CLEARTTY_TEST_SEMANTIC_TERMIO_CASES_H

/* Exercise the actual locked native owner without a PTY thread racing fault
 * injection. Real transport and Session/action routing live in app_startup_test. */
static cleartty_status semantic_test_feed(cleartty_termio *io) {
    static const uint8_t text[] =
        "\x1b]133;A\x07$ \x1b]133;B\x07one\r\n\x1b]133;C\x07out-one\x1b]133;D;0\x07\r\n"
        "\x1b]133;A\x07$ \x1b]133;B\x07two\r\n\x1b]133;C\x07out-two\x1b]133;D;1\x07\r\n"
        "\x1b]133;A\x07$ \x1b]133;B\x07three\r\n\x1b]133;C\x07out-three\x1b]133;D;0\x07\r\n"
        "\x1b]133;A\x07$ \x1b]133;B\x07";
    return cleartty_terminal_feed(&io->terminal,text,sizeof(text)-1u);
}
suite("native OSC133 semantic actions") {
    static cleartty_termio io;
    static allocation_probe memory;
    static char output[128];
    static size_t length;
    before_each() {
        io = (cleartty_termio){0}; memory = (allocation_probe){.limit = SIZE_MAX,.failure = STL_OUT_OF_MEMORY};
        check_equal(mtx_init(&io.terminal_lock, mtx_recursive), thrd_success);
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory),&io.terminal,4u,12u,4u),CLEARTTY_OK);
        io.damage_event = CreateEventW(NULL,FALSE,FALSE,NULL); check_not_null(io.damage_event);
        state_exchange(&io.lifecycle, TERMIO_RUNNING);
    }
    after_each() {
        if (io.damage_event != NULL) check_true(CloseHandle(io.damage_event) != 0);
        cleartty_terminal_destroy(&io.terminal); mtx_destroy(&io.terminal_lock);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("keeps an absent query inert and does not wake or allocate") {
        bool changed = true; size_t calls = memory.calls;
        check_equal(cleartty_termio_shell_action(&io,false,true,&changed),CLEARTTY_OK); check_false(changed);
        check_equal(cleartty_termio_shell_action(&io,true,false,&changed),CLEARTTY_OK); check_false(changed);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_TIMEOUT); check_equal(memory.calls,calls);
    }
    it("navigates prompt rows in both directions and clamps at the live viewport") {
        check_equal(semantic_test_feed(&io),CLEARTTY_OK);
        bool changed = false;
        check_equal(cleartty_termio_shell_action(&io,false,true,&changed),CLEARTTY_OK); check_true(changed);
        check_equal(io.terminal.screen.view_offset,1u);
        check_equal(WaitForSingleObject(io.damage_event,0u),(DWORD)WAIT_OBJECT_0);
        check_equal(cleartty_termio_shell_action(&io,false,false,&changed),CLEARTTY_OK); check_true(changed);
        check_equal(io.terminal.screen.view_offset,0u);
        check_equal(cleartty_termio_shell_action(&io,false,false,&changed),CLEARTTY_OK); check_false(changed);
    }
    it("retains whole logical output selections and continues without wrapping") {
        check_equal(semantic_test_feed(&io),CLEARTTY_OK); size_t calls = memory.calls; bool changed;
        check_equal(cleartty_termio_shell_action(&io,true,true,&changed),CLEARTTY_OK); check_true(changed);
        check_equal(cleartty_termio_copy_for_clipboard(&io,output,sizeof(output),&length),CLEARTTY_OK); check_equal(output,"out-three");
        check_equal(io.selected.selection_row_count,1u);
        check_equal(cleartty_termio_shell_action(&io,true,true,&changed),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,output,sizeof(output),&length),CLEARTTY_OK); check_equal(output,"out-two");
        check_equal(cleartty_termio_shell_action(&io,true,false,&changed),CLEARTTY_OK);
        check_equal(cleartty_termio_copy_for_clipboard(&io,output,sizeof(output),&length),CLEARTTY_OK); check_equal(output,"out-three");
        cleartty_selection before = io.selected.selection;
        check_equal(cleartty_termio_shell_action(&io,true,false,&changed),CLEARTTY_OK); check_false(changed);
        check_equal(io.selected.selection.first_row,before.first_row); check_equal(io.selected.selection.last_col,before.last_col);
        check_equal(memory.calls,calls);
    }
    it("starts forward output selection at the current viewport edge") {
        check_equal(semantic_test_feed(&io),CLEARTTY_OK); bool changed;
        check_equal(cleartty_termio_shell_action(&io,true,false,&changed),CLEARTTY_OK); check_true(changed);
        check_equal(cleartty_termio_copy_for_clipboard(&io,output,sizeof(output),&length),CLEARTTY_OK); check_equal(output,"out-two");
    }
    it("propagates a wake failure after commit without publishing changed or retrying") {
        check_equal(semantic_test_feed(&io),CLEARTTY_OK); check_true(CloseHandle(io.damage_event) != 0); io.damage_event = NULL;
        bool changed = false;
        check_equal(cleartty_termio_shell_action(&io,true,true,&changed),CLEARTTY_DEPENDENCY_ERROR); check_false(changed);
        check_true(io.selected.selection.active);
        check_equal(cleartty_termio_copy_for_clipboard(&io,output,sizeof(output),&length),CLEARTTY_OK); check_equal(output,"out-three");
    }
    it("rejects lifecycle arguments and corrupt metadata before selection publication") {
        bool changed = true;
        check_equal(cleartty_termio_shell_action(NULL,true,true,&changed),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_termio_shell_action(&io,true,true,NULL),CLEARTTY_INVALID_ARGUMENT);
        state_exchange(&io.lifecycle, TERMIO_STOPPED);
        check_equal(cleartty_termio_shell_action(&io,true,true,&changed),CLEARTTY_INVALID_STATE); check_true(changed);
        state_exchange(&io.lifecycle, TERMIO_RUNNING); io.terminal.screen.semantic_marks[0] = 0x80u;
        check_equal(cleartty_termio_shell_action(&io,true,true,&changed),CLEARTTY_INVALID_STATE); check_true(changed);
        check_false(io.selected.selection.active);
    }
}
#endif
