#include <cleartty/terminal.h>
#include <tinytest.h>
#include <core/fmt.h>
#include "allocation_fixture.h"
#include <string.h>

typedef struct keyboard_reply_probe {
    char bytes[256]; size_t length, calls;
    cleartty_status status, nested_enable;
    cleartty_vt_parser *parser;
    bool reenter;
} keyboard_reply_probe;
static cleartty_status keyboard_reply(void *context, const uint8_t *bytes, size_t length) {
    keyboard_reply_probe *probe = context; ++probe->calls;
    if (probe->reenter) probe->nested_enable = cleartty_vt_parser_enable_keyboard(probe->parser);
    if (probe->status != CLEARTTY_OK) return probe->status;
    if (length >= sizeof(probe->bytes)-probe->length) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(probe->bytes+probe->length,bytes,length); probe->length += length;
    probe->bytes[probe->length] = '\0'; return CLEARTTY_OK;
}
static cleartty_status keyboard_feed(cleartty_terminal *terminal, const char *text) {
    for (size_t i = 0u; text[i] != '\0'; ++i) {
        cleartty_status status = cleartty_terminal_feed(terminal,(const uint8_t *)text+i,1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}

suite("Kitty keyboard negotiation and Screen ownership") {
    static cleartty_terminal terminal;
    static cleartty_screen resized;
    static keyboard_reply_probe reply;
    static allocation_probe memory;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX,.failure = STL_OUT_OF_MEMORY};
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory),&terminal,3u,8u,4u),CLEARTTY_OK);
        reply = (keyboard_reply_probe){.parser = &terminal.parser};
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser,&reply,keyboard_reply),CLEARTTY_OK);
        check_equal(cleartty_vt_parser_enable_keyboard(&terminal.parser),CLEARTTY_OK);
    }
    after_each() {
        cleartty_screen_destroy(&resized); cleartty_terminal_destroy(&terminal);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("negotiates exact flags through query nested push pop replace add and remove") {
        check_equal(keyboard_feed(&terminal,"\x1b[?u\x1b[>3u\x1b[?u\x1b[>8u\x1b[?u"
            "\x1b[<u\x1b[?u\x1b[=4;2u\x1b[?u\x1b[=1;3u\x1b[?u\x1b[=9u\x1b[?u\x1b[<99u\x1b[?u"),CLEARTTY_OK);
        check_equal(reply.bytes,"\x1b[?0u\x1b[?3u\x1b[?8u\x1b[?3u\x1b[?7u\x1b[?6u\x1b[?9u\x1b[?0u");
        check_equal(terminal.screen.input_modes.keyboard_flags,(uint8_t)0u);
    }
    it("distinguishes omitted values from explicit zero and bounds huge pops") {
        check_equal(keyboard_feed(&terminal,"\x1b[>5u\x1b[>u\x1b[?u\x1b[<0u\x1b[?u"
            "\x1b[<u\x1b[?u\x1b[=;2u\x1b[?u\x1b[=3;u\x1b[?u\x1b[<4294967295u\x1b[?u"),CLEARTTY_OK);
        check_equal(reply.bytes,"\x1b[?0u\x1b[?0u\x1b[?5u\x1b[?5u\x1b[?3u\x1b[?0u");
    }
    it("keeps independent main and alternate stacks through content-clearing bank changes") {
        check_equal(keyboard_feed(&terminal,"\x1b[>3u\x1b[?1049h\x1b[?u\x1b[>24u\x1b[?u"
            "\x1b[?1049l\x1b[?u\x1b[?1049h\x1b[?u\x1b[<u\x1b[?u\x1b[?1049l\x1b[?u"),CLEARTTY_OK);
        check_equal(reply.bytes,"\x1b[?0u\x1b[?24u\x1b[?3u\x1b[?24u\x1b[?0u\x1b[?3u");
        check_equal(terminal.screen.input_modes.keyboard_flags,(uint8_t)3u);
    }
    it("preserves keyboard state on syntax and soft reset but clears both banks on RIS") {
        check_equal(keyboard_feed(&terminal,"\x1b[>3u\x1b[?1049h\x1b[>8u\x1b[!p\x1b[?u"),CLEARTTY_OK);
        cleartty_vt_parser_reset(&terminal.parser); check_true(terminal.parser.keyboard_available);
        check_equal(keyboard_feed(&terminal,"\x1b[?u\x1b" "c\x1b[?u\x1b[?1049h\x1b[?u"),CLEARTTY_OK);
        check_equal(reply.bytes,"\x1b[?8u\x1b[?8u\x1b[?0u\x1b[?0u");
    }
    static const char *const malformed[] = {
        "\x1b[>1;2u","\x1b[<1;2u","\x1b[=1;2;3u","\x1b[?1u","\x1b[>32u",
        "\x1b[=32u","\x1b[=1;0u","\x1b[=1;4u","\x1b[>1:2u","\x1b[? u",
        "\x1b[>1 u","\x1b[=>3u","\x1b[3>u","\x1b[>4294967296u"
    };
    for (size_t i = 0u; i < sizeof(malformed)/sizeof(*malformed); ++i) {
    it("consumes an unsupported whole command without changing modes variant=%zu",i) {
        check_equal(keyboard_feed(&terminal,"\x1b[>3u"),CLEARTTY_OK);
        check_equal(keyboard_feed(&terminal,malformed[i]),CLEARTTY_OK);
        check_equal(keyboard_feed(&terminal,"\x1b[?u"),CLEARTTY_OK);
        check_equal(reply.bytes,"\x1b[?3u"); check_equal(reply.calls,(size_t)1u);
        check_equal(terminal.screen.input_modes.keyboard_flags,(uint8_t)3u);
    }
    }
    it("evicts oldest protocol state at capacity without allocating and resets at bottom") {
        size_t calls = memory.calls;
        for (unsigned i = 1u; i <= 17u; ++i) {
            char command[16]; int length = fmt(command,sizeof(command),"\x1b[>{}u",i);
            check_true(length > 0 && (size_t)length < sizeof(command));
            check_equal(keyboard_feed(&terminal,command),CLEARTTY_OK);
        }
        check_equal(keyboard_feed(&terminal,"\x1b[<15u\x1b[?u\x1b[<u\x1b[?u"),CLEARTTY_OK);
        check_equal(reply.bytes,"\x1b[?2u\x1b[?0u"); check_equal(memory.calls,calls);
    }
    for (unsigned reflow = 0u; reflow < 2u; ++reflow) {
    it("retains both stacks and cached flags in resized ownership reflow=%u",reflow) {
        check_equal(keyboard_feed(&terminal,"\x1b[>3u\x1b[?1049h\x1b[>24u"),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,3u,6u,4u),CLEARTTY_OK);
        check_equal(reflow ? cleartty_screen_copy_reflowed(&terminal.screen,&resized) :
            cleartty_screen_copy_resized(&terminal.screen,&resized),CLEARTTY_OK);
        check_true(resized.alternate_active); check_equal(resized.input_modes.keyboard_flags,(uint8_t)24u);
        cleartty_screen_buffer_mode(&resized,47u,false); check_equal(resized.input_modes.keyboard_flags,(uint8_t)3u);
        check_equal(terminal.screen.input_modes.keyboard_flags,(uint8_t)24u);
    }
    }
    it("keeps cursor restore and non-keyboard CSI leaders isolated") {
        check_equal(keyboard_feed(&terminal,"\x1b[2;3H\x1b[s\x1b[H\x1b[u\x1b[>1h\x1b[=1m"),CLEARTTY_OK);
        check_equal(terminal.screen.cursor_row,1u); check_equal(terminal.screen.cursor_col,2u);
        check_false(terminal.screen.input_modes.application_cursor);
        check_equal(terminal.screen.current.attrs,(uint16_t)0u); check_equal(reply.calls,(size_t)0u);
    }
    it("propagates query sink refusal once and does not process the failed call suffix") {
        reply.status = CLEARTTY_CAPACITY_EXCEEDED;
        static const char text[] = "\x1b[>3u\x1b[?uX";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)text,sizeof(text)-1u),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(reply.calls,(size_t)1u); check_equal(reply.length,(size_t)0u);
        check_equal(terminal.screen.input_modes.keyboard_flags,(uint8_t)3u);
        check_equal(terminal.screen.cells[0].codepoint,(uint32_t)' ');
    }
    it("requires host transport and preserves capability without allowing downgrade") {
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init(allocation_probe_allocator(&memory),&terminal,3u,8u),CLEARTTY_OK);
        check_equal(cleartty_vt_parser_enable_keyboard(&terminal.parser),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser,&reply,keyboard_reply),CLEARTTY_OK);
        check_equal(keyboard_feed(&terminal,"\x1b[?u\x1b[>3u\x1b[?u\x1b[c"),CLEARTTY_OK);
        check_equal(reply.bytes,"\x1b[?1;0c"); check_equal(terminal.screen.input_modes.keyboard_flags,(uint8_t)0u);
        check_equal(cleartty_vt_parser_enable_keyboard(&terminal.parser),CLEARTTY_OK);
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser,NULL,NULL),CLEARTTY_INVALID_STATE);
        reply.reenter = true; check_equal(keyboard_feed(&terminal,"\x1b[?u"),CLEARTTY_OK);
        check_equal(reply.nested_enable,CLEARTTY_INVALID_STATE);
        check_equal(cleartty_vt_parser_enable_keyboard(NULL),CLEARTTY_INVALID_ARGUMENT);
    }
    it("rejects corrupt authoritative state and stale cache before resize publication") {
        check_equal(keyboard_feed(&terminal,"\x1b[>3u"),CLEARTTY_OK);
        check_equal(cleartty_screen_init(allocation_probe_allocator(&memory),&resized,3u,6u),CLEARTTY_OK);
        terminal.screen.input_modes.keyboard_flags = 1u;
        cleartty_vt_input_modes snapshot = {.keyboard_flags = 99u};
        check_equal(cleartty_screen_input_modes(&terminal.screen,&snapshot),CLEARTTY_INVALID_STATE);
        check_equal(snapshot.keyboard_flags,(uint8_t)99u);
        check_equal(cleartty_screen_copy_resized(&terminal.screen,&resized),CLEARTTY_INVALID_STATE);
        check_equal(resized.input_modes.keyboard_flags,(uint8_t)0u);
        terminal.screen.input_modes.keyboard_flags = 3u; terminal.screen._keyboard[0].count = 17u;
        check_equal(cleartty_screen_input_modes(&terminal.screen,&snapshot),CLEARTTY_INVALID_STATE);
        check_equal(snapshot.keyboard_flags,(uint8_t)99u);
        check_equal(keyboard_feed(&terminal,"\x1b[?u"),CLEARTTY_INVALID_STATE); check_equal(reply.calls,(size_t)0u);
    }
}
