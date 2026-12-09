#include <cleartty/render.h>
#include <cleartty/terminal.h>
#include <cleartty/text_navigation.h>
#include <tinytest.h>

#include <string.h>

suite("render-state data plane") {
    static cleartty_terminal snapshot_terminal;
    static cleartty_render_state old_snapshot, new_snapshot;
    after_each() {
        cleartty_render_state_destroy(&new_snapshot);
        cleartty_render_state_destroy(&old_snapshot);
        cleartty_terminal_destroy(&snapshot_terminal);
    }

    it("projects an independent whole-owner browse cursor while preserving the hidden native cursor") {
        size_t copied;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&snapshot_terminal,3u,8u),CLEARTTY_OK);
        const char *text = "A\xe4\xb8\xad" "B\r\nfoo\x1b[?25l\x1b[6 q";
        check_equal(cleartty_terminal_feed(&snapshot_terminal,(const uint8_t *)text,strlen(text)),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&old_snapshot,3u,8u),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&snapshot_terminal.screen,true),CLEARTTY_OK);
        cleartty_text_point point = {0u,2u};
        check_equal(cleartty_screen_browse_seek(&snapshot_terminal.screen,point),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old_snapshot,&snapshot_terminal.screen,&copied),CLEARTTY_OK);
        check_true(old_snapshot.cursor_visible); check_equal(old_snapshot.cursor_style,CLEARTTY_CURSOR_STEADY_BLOCK);
        check_equal(old_snapshot.cursor_row,0u); check_equal(old_snapshot.cursor_col,1u);
        check_equal(cleartty_render_state_cell(&old_snapshot,0u,1u)->width,(uint8_t)2u);
        check_equal(snapshot_terminal.screen.cursor_row,1u); check_equal(snapshot_terminal.screen.cursor_col,3u);
        check_false(snapshot_terminal.screen.cursor_visible); check_equal(snapshot_terminal.screen.cursor_style,CLEARTTY_CURSOR_STEADY_BAR);
        check_equal(cleartty_screen_browse_set(&snapshot_terminal.screen,false),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old_snapshot,&snapshot_terminal.screen,&copied),CLEARTTY_OK);
        check_false(old_snapshot.cursor_visible); check_equal(old_snapshot.cursor_style,CLEARTTY_CURSOR_STEADY_BAR);
        check_equal(old_snapshot.cursor_row,1u); check_equal(old_snapshot.cursor_col,3u);
    }

    it("projects retained history points and hides a browse cursor outside a separately scrolled viewport") {
        size_t copied;
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(),&snapshot_terminal,2u,4u,3u),CLEARTTY_OK);
        const char *text = "a\r\nb\r\nc\r\nd\r\ne";
        check_equal(cleartty_terminal_feed(&snapshot_terminal,(const uint8_t *)text,strlen(text)),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&old_snapshot,2u,4u),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_set(&snapshot_terminal.screen,true),CLEARTTY_OK);
        check_equal(cleartty_screen_browse_move(&snapshot_terminal.screen,CLEARTTY_TEXT_HISTORY_FIRST,1u),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old_snapshot,&snapshot_terminal.screen,&copied),CLEARTTY_OK);
        check_true(old_snapshot.cursor_visible); check_equal(old_snapshot.cursor_row,0u);
        check_equal(cleartty_render_state_cell(&old_snapshot,0u,0u)->codepoint,(uint32_t)'a');
        check_true(cleartty_screen_scroll_view(&snapshot_terminal.screen,-3));
        check_equal(cleartty_render_state_sync(&old_snapshot,&snapshot_terminal.screen,&copied),CLEARTTY_OK); check_false(old_snapshot.cursor_visible);
        check_equal(cleartty_screen_browse_move(&snapshot_terminal.screen,CLEARTTY_TEXT_RIGHT,1u),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old_snapshot,&snapshot_terminal.screen,&copied),CLEARTTY_OK); check_true(old_snapshot.cursor_visible);
        check_equal(old_snapshot.cursor_row,0u); check_equal(old_snapshot.cursor_col,1u);
    }

    it("rejects invalid browse state without replacing a retained snapshot or consuming damage") {
        size_t copied;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&snapshot_terminal,2u,4u),CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&old_snapshot,2u,4u),CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old_snapshot,&snapshot_terminal.screen,&copied),CLEARTTY_OK);
        uint64_t generation = old_snapshot.source_generation;
        check_equal(cleartty_screen_browse_set(&snapshot_terminal.screen,true),CLEARTTY_OK);
        snapshot_terminal.screen._browse.point.row = 2u; copied = 23u;
        check_equal(cleartty_render_state_sync(&old_snapshot,&snapshot_terminal.screen,&copied),CLEARTTY_INVALID_STATE);
        check_equal(copied,(size_t)23u); check_equal(old_snapshot.source_generation,generation);
        check_true(cleartty_screen_row_dirty(&snapshot_terminal.screen,0u));
    }

    it("initializes a new consumer from a source whose damage was already consumed") {
        size_t copied;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &snapshot_terminal, 2u, 4u), CLEARTTY_OK);
        cleartty_screen_put(&snapshot_terminal.screen, 'A');
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &old_snapshot, 2u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&old_snapshot, &snapshot_terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)2u);
        check_false(cleartty_screen_row_dirty(&snapshot_terminal.screen, 0u));
        check_false(cleartty_screen_row_dirty(&snapshot_terminal.screen, 1u));
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &new_snapshot, 2u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&new_snapshot, &snapshot_terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)2u);
        check_equal(cleartty_render_state_cell(&new_snapshot, 0u, 0u)->codepoint, (uint32_t)'A');
        check_equal(cleartty_render_state_cell(&new_snapshot, 1u, 3u)->codepoint, (uint32_t)' ');
        check_equal(new_snapshot.dirty, CLEARTTY_DIRTY_FULL);
        cleartty_render_state_mark_clean(&new_snapshot);
        check_equal(cleartty_render_state_sync(&new_snapshot, &snapshot_terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)0u);
        check_equal(new_snapshot.dirty, CLEARTTY_DIRTY_NONE);
    }

    it("copies only dirty rows after the initial snapshot") {
        cleartty_terminal terminal;
        cleartty_render_state state;
        size_t copied = 0u;
        const char *update = "\x1b[2;2HX";
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 3u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 3u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)3u);
        check_equal(state.dirty, CLEARTTY_DIRTY_FULL);
        cleartty_render_state_mark_clean(&state);
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)update, strlen(update)), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)1u);
        check_false(cleartty_render_state_row_dirty(&state, 0u));
        check_true(cleartty_render_state_row_dirty(&state, 1u));
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(copied, (size_t)0u);
        check_equal(state.dirty, CLEARTTY_DIRTY_PARTIAL);
        check_true(cleartty_render_state_row_dirty(&state, 1u));
        cleartty_render_state_destroy(&state);
        cleartty_terminal_destroy(&terminal);
    }

    it("builds bounded 32-byte text instances and reports capacity") {
        cleartty_terminal terminal;
        cleartty_render_state state;
        cleartty_cell_text instances[2];
        size_t copied = 0u;
        size_t count = 0u;
        const char *text = "AB";
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 1u, 4u), CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)text, strlen(text)), CLEARTTY_OK);
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(), &state, 1u, 4u), CLEARTTY_OK);
        check_equal(cleartty_render_state_sync(&state, &terminal.screen, &copied), CLEARTTY_OK);
        check_equal(cleartty_cell_builder_build_row(&state, 0u, instances, 1u, &count), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(count, (size_t)2u);
        check_equal(cleartty_cell_builder_build_row(&state, 0u, instances, 2u, &count), CLEARTTY_OK);
        check_equal(count, (size_t)2u);
        check_equal(instances[1].grid_x, (uint16_t)1u);
        cleartty_render_state_destroy(&state);
        cleartty_terminal_destroy(&terminal);
    }

    it("submits one pass with the three baseline draw steps") {
        cleartty_recording_backend recording;
        cleartty_render_backend backend;
        cleartty_pass pass;
        cleartty_recording_backend_init(&recording);
        backend = cleartty_recording_backend_view(&recording);
        check_equal(cleartty_frame_build(&pass, UINT32_C(0x112233ff), 7u), CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend, &pass), CLEARTTY_OK);
        check_equal(recording.frames_started, (size_t)1u);
        check_equal(recording.frames_presented, (size_t)1u);
        check_equal(recording.pass_count, (size_t)1u);
        check_equal(recording.passes[0].step_count, UINT32_C(3));
        check_equal(recording.passes[0].steps[2].count, UINT32_C(7));
    }
}
