#ifndef CLEARTTY_TEST_SYNC_OUTPUT_TERMIO_CASES_H
#define CLEARTTY_TEST_SYNC_OUTPUT_TERMIO_CASES_H
#include "sync_output_fixture.h"

static gty_status sync_output_refuse_reply(void *context, const uint8_t *bytes, size_t length) {
    (void)bytes; (void)length;
    InterlockedIncrement((volatile LONG *)context);
    return GTY_IO_ERROR;
}

suite("real ConPTY synchronized output") {
    static gty_termio *io;
    static gty_render_state state;
    before_each() {
        check_equal(gty_termio_create_with_metrics(gty_heap_allocator(),40u,8u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --synchronized-output"),4u,8u,16u,&io),GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(),&state,8u,40u),GTY_OK);
        check_equal(sync_output_wait_title(io,"sync-initial"),GTY_OK);
        size_t copied; check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'O');
        gty_render_state_mark_clean(&state);
    }
    after_each() {
        gty_termio_destroy(io); io = NULL; gty_render_state_destroy(&state);
    }
    for (unsigned release = 0u; release < 6u; ++release) {
    it("retains the published frame until explicit timeout EOF stop resize or control release variant=%u",release) {
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"g",1u),GTY_OK);
        check_equal(sync_output_wait_title(io,"sync-held"),GTY_OK);
        size_t copied;
        check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
        check_equal(copied,(size_t)0u); check_equal(state.cells[0].codepoint,(uint32_t)'O');
        check_true(state.frame_delay_ms > 0u && state.frame_delay_ms <= 1000u);
        if (release == 0u) {
            check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"e",1u),GTY_OK);
            check_equal(sync_output_wait_title(io,"sync-ended"),GTY_OK);
        } else if (release == 1u) {
            for (unsigned attempt = 0u; attempt < 3u; ++attempt) {
                check_true(state.frame_delay_ms > 0u && state.frame_delay_ms <= 1000u);
                gty_status waited = gty_termio_wait_damage(io,state.frame_delay_ms+50u);
                check_true(waited == GTY_OK || waited == GTY_TIMEOUT);
                check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
                if (state.cells[0].codepoint == 'N') break;
            }
        } else if (release == 2u) {
            check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"x",1u),GTY_OK);
            uint32_t exit_code;
            check_equal(gty_pty_wait(io->pty,3000u,&exit_code),GTY_OK);
            check_equal(exit_code,0u);
            /* ConPTY owns the output pipe after its child exits. Closing the
             * console produces real EOF while the reader remains running. */
            check_equal(gty_pty_close(io->pty),GTY_OK);
            check_equal(WaitForSingleObject(io->reader_thread,3000u),(DWORD)WAIT_OBJECT_0);
            check_equal(gty_termio_last_status(io),GTY_CLOSED);
            check_false(gty_screen_synchronized_output(&io->terminal.screen));
        } else if (release == 3u) {
            check_equal(gty_termio_stop(io),GTY_OK);
            check_null(io->reader_thread); check_null(io->writer_thread);
        } else if (release == 4u) {
            check_equal(gty_termio_resize(io,40u,9u),GTY_OK);
            gty_render_state_destroy(&state);
            check_equal(gty_render_state_init(gty_heap_allocator(),&state,9u,40u),GTY_OK);
        }
        else check_equal(gty_termio_end_synchronized_output(io),GTY_OK);
        check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'N'); check_equal(state.frame_delay_ms,UINT32_MAX);
        if (release != 2u && release != 3u) {
            if (release != 0u) {
                check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"q",1u),GTY_OK);
                check_equal(sync_output_wait_title(io,"sync-query-ok"),GTY_OK);
            }
            check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"z",1u),GTY_OK);
        }
    }
    }
    it("releases held output on parser sink failure and retains the error without retry") {
        volatile LONG replies = 0;
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"g",1u),GTY_OK);
        check_equal(sync_output_wait_title(io,"sync-held"),GTY_OK);
        EnterCriticalSection(&io->terminal_lock);
        gty_status bound = gty_vt_parser_set_reply(&io->terminal.parser,(void *)&replies,sync_output_refuse_reply);
        LeaveCriticalSection(&io->terminal_lock);
        check_equal(bound,GTY_OK);
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"q",1u),GTY_OK);
        ULONGLONG until = GetTickCount64()+3000u;
        gty_status status;
        do {
            status = gty_termio_last_status(io);
            if (status != GTY_OK) break;
            Sleep(2u);
        } while (GetTickCount64() < until);
        check_equal(status,GTY_IO_ERROR);
        EnterCriticalSection(&io->terminal_lock);
        bool held = gty_screen_synchronized_output(&io->terminal.screen);
        LeaveCriticalSection(&io->terminal_lock);
        check_false(held);
        size_t copied;
        check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'N');
        check_equal(gty_termio_last_status(io),GTY_IO_ERROR);
        check_equal(InterlockedCompareExchange(&replies,0,0),(LONG)1);
        /* The callback context lives until the real reader has joined. */
        check_equal(gty_termio_stop(io),GTY_OK);
    }
    it("does not overlay current composition on held cells and restores it on release") {
        const uint8_t attrs[] = {0u}; size_t copied;
        check_equal(gty_termio_preedit(io,vstr_from_cstr("X"),attrs,1u,1u),GTY_OK);
        check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK); check_true(state.has_preedit);
        gty_cell before[320]; memcpy(before,state.cells,sizeof(before));
        gty_render_state_mark_clean(&state);
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"g",1u),GTY_OK);
        check_equal(sync_output_wait_title(io,"sync-held"),GTY_OK);
        check_equal(gty_termio_preedit(io,vstr_from_cstr("Y"),attrs,1u,1u),GTY_OK);
        check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
        check_equal(copied,(size_t)0u); check_true(state.has_preedit);
        check_equal(memcmp(before,state.cells,sizeof(before)),0);
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"e",1u),GTY_OK);
        check_equal(sync_output_wait_title(io,"sync-ended"),GTY_OK);
        check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'N'); check_equal(state.cells[3].codepoint,(uint32_t)'Y');
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"z",1u),GTY_OK);
    }
    it("preserves first or identical metrics but releases replacement metrics") {
        gty_termio_destroy(io); io = NULL; gty_render_state_destroy(&state);
        check_equal(gty_termio_create_with_history(gty_heap_allocator(),40u,8u,
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --synchronized-output"),4u,&io),GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(),&state,8u,40u),GTY_OK);
        check_equal(sync_output_wait_title(io,"sync-initial"),GTY_OK);
        size_t copied; check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
        gty_render_state_mark_clean(&state);
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"g",1u),GTY_OK);
        check_equal(sync_output_wait_title(io,"sync-held"),GTY_OK);
        check_equal(gty_termio_set_cell_metrics(io,8u,16u),GTY_OK);
        check_equal(gty_termio_set_cell_metrics(io,8u,16u),GTY_OK);
        check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'O');
        check_equal(gty_termio_set_cell_metrics(io,9u,16u),GTY_OK);
        check_equal(gty_termio_sync_render_state(io,&state,&copied),GTY_OK);
        check_equal(state.cells[0].codepoint,(uint32_t)'N');
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"q",1u),GTY_OK);
        check_equal(sync_output_wait_title(io,"sync-query-ok"),GTY_OK);
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"z",1u),GTY_OK);
    }
}
#endif
