#ifndef CLEARTTY_KEYBOARD_TERMIO_CASES_H
#define CLEARTTY_KEYBOARD_TERMIO_CASES_H
#include "sync_output_fixture.h"
#include <cleartty/keyboard.h>

suite("real ConPTY Kitty keyboard negotiation and input") {
    static cleartty_termio *io;
    after_each() { cleartty_termio_destroy(io); io = NULL; }
    for (unsigned enabled = 0u; enabled < 2u; ++enabled) {
    it("binds host capability before the reader starts and exchanges exact packets enabled=%u",enabled) {
        cleartty_session_options options = {
            .cols = 40u,.rows = 8u,.history_rows = 4u,.cell_width = 8u,.cell_height = 16u,
            .cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE,.colors = cleartty_terminal_colors_defaults(),
            .keyboard_protocol = enabled != 0u
        };
        options.command_line = enabled != 0u ?
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --keyboard-protocol") :
            vstr_from_cstr("\"" CLEARTTY_PTY_CHILD_PATH "\" --keyboard-disabled");
        check_equal(cleartty_termio_launch(cleartty_heap_allocator(),&options,&io),CLEARTTY_OK);
        check_equal(sync_output_wait_title(io,enabled != 0u ? "keyboard-ready" : "keyboard-disabled"),CLEARTTY_OK);
        cleartty_vt_input_modes modes;
        check_equal(cleartty_termio_input_modes(io,&modes),CLEARTTY_OK);
        check_equal(modes.keyboard_flags,enabled != 0u ? (uint8_t)31u : (uint8_t)0u);
        if (enabled != 0u) {
            check_true(modes.application_cursor); check_true(modes.bracketed_paste);
            char packet[128]; cleartty_keyboard_result result;
            cleartty_keyboard_event event = {.key = 'a',.shifted_key = 'A',.base_key = 'a',
                .modifiers = CLEARTTY_KBD_SHIFT,.type = CLEARTTY_KBD_REPEAT,.text_key = true,.text = vstr_from_cstr("A")};
            check_equal(cleartty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),CLEARTTY_OK);
            check_equal(result.route,CLEARTTY_KBD_PACKET);
            check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)packet,result.length),CLEARTTY_OK);
            event.type = CLEARTTY_KBD_RELEASE; event.text = (vstr){0};
            check_equal(cleartty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),CLEARTTY_OK);
            check_equal(result.route,CLEARTTY_KBD_PACKET);
            check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)packet,result.length),CLEARTTY_OK);
            event = (cleartty_keyboard_event){.key = 0u,.type = CLEARTTY_KBD_PRESS,.text_key = true,
                .text = vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80")};
            check_equal(cleartty_keyboard_encode(modes.keyboard_flags,&event,packet,sizeof(packet),&result),CLEARTTY_OK);
            check_equal(result.route,CLEARTTY_KBD_PACKET);
            check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)packet,result.length),CLEARTTY_OK);
            check_equal(sync_output_wait_title(io,"keyboard-events"),CLEARTTY_OK);
            /* A native resize retains application negotiation and both banks. */
            check_equal(cleartty_termio_resize(io,40u,9u),CLEARTTY_OK);
            check_equal(cleartty_termio_input_modes(io,&modes),CLEARTTY_OK); check_equal(modes.keyboard_flags,(uint8_t)31u);
            check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"g",1u),CLEARTTY_OK);
            check_equal(sync_output_wait_title(io,"keyboard-reset"),CLEARTTY_OK);
            check_equal(cleartty_termio_input_modes(io,&modes),CLEARTTY_OK); check_equal(modes.keyboard_flags,(uint8_t)0u);
        }
        check_equal(cleartty_termio_enqueue_input(io,(const uint8_t *)"z",1u),CLEARTTY_OK);
        uint32_t code;
        check_equal(cleartty_pty_wait(io->pty,3000u,&code),CLEARTTY_OK); check_equal(code,0u);
        check_equal(cleartty_termio_stop(io),CLEARTTY_OK);
    }
    }
}
#endif
