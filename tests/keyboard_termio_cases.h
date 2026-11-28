#ifndef CLEARTTY_KEYBOARD_TERMIO_CASES_H
#define CLEARTTY_KEYBOARD_TERMIO_CASES_H
#include "sync_output_fixture.h"
#include <cleartty/keyboard.h>

suite("real ConPTY Kitty keyboard negotiation and input") {
    static gty_termio *io;
    after_each() { gty_termio_destroy(io); io = NULL; }
    for (unsigned enabled = 0u; enabled < 2u; ++enabled) {
    it("binds host capability before the reader starts and exchanges exact packets enabled=%u",enabled) {
        gty_session_options options = {
            .cols = 40u,.rows = 8u,.history_rows = 4u,.cell_width = 8u,.cell_height = 16u,
            .cursor_style = GTY_CURSOR_DEFAULT_STYLE,.colors = gty_terminal_colors_defaults(),
            .keyboard_protocol = enabled != 0u
        };
        options.command_line = enabled != 0u ?
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --keyboard-protocol") :
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --keyboard-disabled");
        check_equal(gty_termio_launch(gty_heap_allocator(),&options,&io),GTY_OK);
        check_equal(sync_output_wait_title(io,enabled != 0u ? "keyboard-ready" : "keyboard-disabled"),GTY_OK);
        gty_vt_input_modes modes;
        check_equal(gty_termio_input_modes(io,&modes),GTY_OK);
        check_equal(modes.keyboard_flags,enabled != 0u ? (uint8_t)31u : (uint8_t)0u);
        if (enabled != 0u) {
            check_true(modes.application_cursor); check_true(modes.bracketed_paste);
            char packet[128]; gty_keyboard_result result;
            gty_keyboard_event event = {.key = 'a',.shifted_key = 'A',.base_key = 'a',
                .modifiers = GTY_KBD_SHIFT,.type = GTY_KBD_REPEAT,.text_key = true,.text = vstr_from_cstr("A")};
            check_equal(gty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),GTY_OK);
            check_equal(result.route,GTY_KBD_PACKET);
            check_equal(gty_termio_enqueue_input(io,(const uint8_t *)packet,result.length),GTY_OK);
            event.type = GTY_KBD_RELEASE; event.text = (vstr){0};
            check_equal(gty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),GTY_OK);
            check_equal(result.route,GTY_KBD_PACKET);
            check_equal(gty_termio_enqueue_input(io,(const uint8_t *)packet,result.length),GTY_OK);
            event = (gty_keyboard_event){.key = 0u,.type = GTY_KBD_PRESS,.text_key = true,
                .text = vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80")};
            check_equal(gty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),GTY_OK);
            check_equal(result.route,GTY_KBD_PACKET);
            check_equal(gty_termio_enqueue_input(io,(const uint8_t *)packet,result.length),GTY_OK);
            check_equal(sync_output_wait_title(io,"keyboard-events"),GTY_OK);
            /* A native resize retains application negotiation and both banks. */
            check_equal(gty_termio_resize(io,40u,9u),GTY_OK);
            check_equal(gty_termio_input_modes(io,&modes),GTY_OK); check_equal(modes.keyboard_flags,(uint8_t)31u);
            check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"g",1u),GTY_OK);
            check_equal(sync_output_wait_title(io,"keyboard-reset"),GTY_OK);
            check_equal(gty_termio_input_modes(io,&modes),GTY_OK); check_equal(modes.keyboard_flags,(uint8_t)0u);
        }
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"z",1u),GTY_OK);
        uint32_t code;
        check_equal(gty_pty_wait(io->pty,3000u,&code),GTY_OK); check_equal(code,0u);
        check_equal(gty_termio_stop(io),GTY_OK);
    }
    }
}
#endif
