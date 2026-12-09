#include <cleartty/terminal.h>
#include <tinytest.h>
#include <string.h>

typedef struct reply_probe {
    char bytes[256];
    size_t length, capacity, calls;
    cleartty_status status, recursive_status, binding_status;
    cleartty_vt_parser *parser;
    bool reenter;
} reply_probe;

static cleartty_status capture_reply(void *context, const uint8_t *bytes, size_t length) {
    reply_probe *probe = context;
    ++probe->calls;
    if (probe->reenter) {
        probe->recursive_status = cleartty_vt_parser_feed(probe->parser, (const uint8_t *)"X", 1u);
        probe->binding_status = cleartty_vt_parser_set_reply(probe->parser, NULL, NULL);
        cleartty_vt_parser_reset(probe->parser); /* Must not reset an active feed. */
    }
    if (probe->status != CLEARTTY_OK) return probe->status;
    if (length > probe->capacity - probe->length) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(probe->bytes + probe->length, bytes, length);
    probe->length += length;
    probe->bytes[probe->length] = '\0';
    return CLEARTTY_OK;
}

static cleartty_status reply_feed(cleartty_terminal *terminal, const char *text) {
    size_t index;
    for (index = 0u; text[index] != '\0'; ++index) {
        cleartty_status status = cleartty_terminal_feed(terminal, (const uint8_t *)text + index, 1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}

suite("VT replies and sink admission") {
    static cleartty_terminal terminal;
    static cleartty_terminal resized;
    static reply_probe probe;
    before_each() {
        check_equal(cleartty_terminal_init_with_history(cleartty_heap_allocator(), &terminal, 5u, 8u, 3u), CLEARTTY_OK);
        probe = (reply_probe){0};
        probe.capacity = sizeof(probe.bytes) - 1u;
        probe.parser = &terminal.parser;
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser, &probe, capture_reply), CLEARTTY_OK);
    }
    after_each() {
        cleartty_terminal_destroy(&resized);
        cleartty_terminal_destroy(&terminal);
    }
    it("reports synchronization mode while continuing live query processing") {
        check_equal(reply_feed(&terminal,"\x1b[?2026$p\x1b[?2026h\x1b[2;3H\x1b[?2026$p\x1b[6n\x1b[?2026l\x1b[?2026$p"),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b[?2026;2$y\x1b[?2026;1$y\x1b[2;3R\x1b[?2026;2$y");
    }
    it("ignores malformed synchronization controls and reports timeout release") {
        check_equal(reply_feed(&terminal,"\x1b[2026h\x1b[?2026:0h\x1b[?2026h"),CLEARTTY_OK);
        uint32_t delay;
        check_equal(cleartty_terminal_advance_time(&terminal,1000u,&delay),CLEARTTY_OK);
        check_equal(reply_feed(&terminal,"\x1b[?2026$p"),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b[?2026;2$y");
    }

    it("answers dynamic colors and palette queries with the request terminator") {
        uint64_t generation = terminal.screen.generation;
        check_equal(reply_feed(&terminal,"\x1b]10;?;?;?\x07\x1b]4;1;?;255;?\x1b\\"),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b]10;rgb:ffff/ffff/ffff\x07\x1b]11;rgb:0000/0000/0000\x07\x1b]12;rgb:ffff/ffff/ffff\x07"
            "\x1b]4;1;rgb:cdcd/3131/3131\x1b\\\x1b]4;255;rgb:eeee/eeee/eeee\x1b\\");
        check_equal(probe.calls,(size_t)2u);
        check_equal(terminal.screen.generation,generation);
    }
    it("parses X11 numeric widths and resolves ordered set-query pairs atomically") {
        check_equal(reply_feed(&terminal,"\x1b]4;1;#abc;1;?;2;rgb:f/80/1234;2;?\x07"),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b]4;1;rgb:a0a0/b0b0/c0c0\x07\x1b]4;2;rgb:ffff/8080/1212\x07");
        check_equal(terminal.screen.dynamic_colors.palette[1],UINT32_C(0xa0b0c0ff));
        check_equal(terminal.screen.dynamic_colors.palette[2],UINT32_C(0xff8012ff));
        check_equal(probe.calls,(size_t)1u);
    }
    it("queries named and intensity colors using one ordered reply packet") {
        check_equal(reply_feed(&terminal,"\x1b]4;1;RebeccaPurple;1;?;2;rgbi:.5/0/1;2;?\x1b\\\x1b]10;green;gray;purple\x07\x1b]10;?;?;?\x07"),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b]4;1;rgb:6666/3333/9999\x1b\\\x1b]4;2;rgb:bcbc/0000/ffff\x1b\\"
            "\x1b]10;rgb:0000/ffff/0000\x07\x1b]11;rgb:bebe/bebe/bebe\x07\x1b]12;rgb:a0a0/2020/f0f0\x07");
        check_equal(probe.calls,(size_t)2u);
    }
    it("rejects malformed names or intensity components before any mutation or query") {
        static const char *bad[] = {"transparent","greenish","gray101","light  goldenrod yellow","\xc3\xa9",
            "rgbi:0/0/0/0","rgbi:0/0","rgbi:0/0/","rgbi:/0/0","rgbi:./0/0","rgbi:+/0/0",
            "rgbi:-.1/0/0","rgbi:-1e-300/0/0","rgbi:1.000000000000001/0/0","rgbi:1.1/0/0",
            "rgbi:1.000000000000000000000000000001/0/0","rgbi:-0.000000000000000000000000000001/0/0",
            "rgbi:0x1p-1/0/0","rgbi:0,5/0/0","rgbi:NaN/0/0","rgbi:Inf/0/0","rgbi:0e+/0/0","rgbi:0.1e/0/0"};
        uint32_t before = terminal.screen.dynamic_colors.palette[1];
        uint64_t generation = terminal.screen.generation;
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            capture(i,"%zu");
            check_equal(reply_feed(&terminal,"\x1b]4;1;green;1;?;2;"),CLEARTTY_OK);
            check_equal(reply_feed(&terminal,bad[i]),CLEARTTY_OK);
            check_equal(reply_feed(&terminal,"\x07"),CLEARTTY_OK);
            check_equal(terminal.screen.dynamic_colors.palette[1],before);
            check_equal(terminal.screen.generation,generation);
            check_equal(probe.length,(size_t)0u);
        }
    }
    it("propagates intensity scale limits before committing earlier operations") {
        static const char *excess[] = {"rgbi:1e301/0/0","rgbi:1e-301/0/0","rgbi:0e999999999/0/0"};
        uint32_t before = terminal.screen.dynamic_colors.palette[1];
        for (size_t i = 0u; i < sizeof(excess)/sizeof(*excess); ++i) {
            check_equal(reply_feed(&terminal,"\x1b]4;1;red;1;?;2;"),CLEARTTY_OK);
            check_equal(reply_feed(&terminal,excess[i]),CLEARTTY_OK);
            check_equal(reply_feed(&terminal,"\x07"),CLEARTTY_CAPACITY_EXCEEDED);
            check_equal(terminal.screen.dynamic_colors.palette[1],before);
            check_equal(probe.length,(size_t)0u);
        }
        check_equal(reply_feed(&terminal,"\x1b]4;1;rgbi:1e-300/0E300/-0e-300;1;?\x07"),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b]4;1;rgb:0000/0000/0000\x07");
        probe.length = 0u;
        check_equal(reply_feed(&terminal,"\x1b]4;1;rgbi:.5000000000000000/0/0;1;?\x07"),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b]4;1;rgb:bcbc/0000/0000\x07");
    }
    it("accepts long decimal intensities while validating every trailing digit") {
        check_equal(reply_feed(&terminal,"\x1b]4;1;rgbi:.500000000000000000000000000001/.123456789012345678901234567890/0;1;?\x07"),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b]4;1;rgb:bcbc/6363/0000\x07");
    }
    it("keeps named-color candidate uncommitted after a refused reply") {
        probe.status = CLEARTTY_CALLBACK_ERROR;
        uint32_t before = terminal.screen.dynamic_colors.foreground;
        check_equal(reply_feed(&terminal,"\x1b]10;LightSkyBlue;?\x07"),CLEARTTY_CALLBACK_ERROR);
        check_equal(terminal.screen.dynamic_colors.foreground,before);
        check_equal(probe.length,(size_t)0u);
    }
    it("rejects an embedded NUL in a color name without accepting its valid prefix") {
        static const char packet[] = "\x1b]4;1;red\0junk;1;?\x07";
        uint32_t before = terminal.screen.dynamic_colors.palette[1];
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)packet,sizeof(packet)-1u),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.palette[1],before);
        check_equal(probe.length,(size_t)0u);
    }
    it("refuses an intensity component beyond128 bytes before side effects") {
        static char packet[160];
        static const char prefix[] = "\x1b]4;1;rgbi:";
        static const char suffix[] = "/0/0;1;?\x07";
        size_t offset = sizeof(prefix)-1u;
        memcpy(packet,prefix,offset); memset(packet+offset,'0',129u); offset += 129u;
        memcpy(packet+offset,suffix,sizeof(suffix));
        uint32_t before = terminal.screen.dynamic_colors.palette[1];
        check_equal(reply_feed(&terminal,packet),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(terminal.screen.dynamic_colors.palette[1],before);
        check_equal(probe.length,(size_t)0u);
        memcpy(packet+sizeof(prefix)-1u+128u,suffix,sizeof(suffix));
        check_equal(reply_feed(&terminal,packet),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b]4;1;rgb:0000/0000/0000\x07");
    }
    it("rejects complete malformed commands without partial mutation or queries") {
        static const char *bad[] = {"4;1;#123456;2", "4;1;?;2;rgb:/0/0", "4;256;#123456", "4;-1;#123456",
            "4;1;#12", "4;1;rgb:00000/0/0", "4;1;rgb:0/0/0/0", "4;1;#123456;", "10;#123456;?;bad",
            "12;#123456;?", "110;?", "104;1;256", "4;1;#12gg56", "4;1;rgb:ff/0", "10;"};
        uint64_t generation = terminal.screen.generation;
        cleartty_dynamic_colors before = terminal.screen.dynamic_colors;
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            capture(i,"%zu");
            check_equal(reply_feed(&terminal,"\x1b]"),CLEARTTY_OK);
            check_equal(reply_feed(&terminal,bad[i]),CLEARTTY_OK);
            check_equal(reply_feed(&terminal,"\x07"),CLEARTTY_OK);
            check_equal(memcmp(before.palette,terminal.screen.dynamic_colors.palette,sizeof(before.palette)),0);
            check_equal(terminal.screen.dynamic_colors.foreground,before.foreground);
            check_equal(probe.length,(size_t)0u);
            check_equal(terminal.screen.generation,generation);
        }
    }
    it("propagates refused reply admission without committing ordered color changes") {
        uint32_t before = terminal.screen.dynamic_colors.palette[1];
        probe.capacity = 1u;
        check_equal(reply_feed(&terminal,"\x1b]4;1;#123456;1;?\x07"),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.length,(size_t)0u);
        check_equal(terminal.screen.dynamic_colors.palette[1],before);
        probe.capacity = sizeof(probe.bytes)-1u;
        check_equal(reply_feed(&terminal,"\x1b]4;1;?\x07"),CLEARTTY_OK);
        check_equal(probe.bytes,"\x1b]4;1;rgb:cdcd/3131/3131\x07");
    }
    it("admits exactly256 color operations and refuses a257th without partial commit") {
        static char command[3600];
        memcpy(command,"\x1b]4",3u);
        size_t used = 3u;
        for (unsigned i = 0u; i < 257u; ++i) {
            memcpy(command+used,";1;#123456",10u); used += 10u;
        }
        command[used] = '\x07'; command[used+1u] = '\0';
        uint32_t before = terminal.screen.dynamic_colors.palette[1];
        check_equal(reply_feed(&terminal,command),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(terminal.screen.dynamic_colors.palette[1],before);
        command[used-10u] = '\x07'; command[used-9u] = '\0';
        check_equal(reply_feed(&terminal,command),CLEARTTY_OK);
        check_equal(terminal.screen.dynamic_colors.palette[1],UINT32_C(0x123456ff));
    }

    it("reports cursor blink mode from the shared cursor style") {
        check_equal(reply_feed(&terminal, "\x1b[?12$p\x1b[5 q\x1b[?12$p\x1b[?12l\x1b[?12$p\x1b[?12h\x1b[?12$p"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[?12;2$y\x1b[?12;1$y\x1b[?12;2$y\x1b[?12;1$y");
        check_equal(terminal.screen.cursor_style, CLEARTTY_CURSOR_BLINK_BAR);
    }

    it("reports selected mouse tracking modes and independent encoding and focus flags") {
        check_equal(reply_feed(&terminal, "\x1b[?1000$p\x1b[?1002;1006;1004h\x1b[?1000$p\x1b[?1002$p"
            "\x1b[?1006$p\x1b[?1005$p\x1b[?1004$p\x1b[?1016$p"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[?1000;2$y\x1b[?1000;2$y\x1b[?1002;1$y\x1b[?1006;1$y"
            "\x1b[?1005;2$y\x1b[?1004;1$y\x1b[?1016;0$y");
    }

    it("answers status and primary device queries without advertising optional features") {
        uint64_t generation = terminal.screen.generation;
        check_equal(reply_feed(&terminal, "\x1b[5n\x1b[c\x1b[0c\x1bZ"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[0n\x1b[?1;0c\x1b[?1;0c\x1b[?1;0c");
        check_equal(probe.calls, (size_t)4u);
        check_equal(terminal.screen.generation, generation);
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
    }

    it("reports one-based live cursor positions and clamps pending wrap to the last cell") {
        check_equal(reply_feed(&terminal, "\x1b[2;3H\x1b[6n\x1b[?6n\x1b[H12345678\x1b[6n"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[2;3R\x1b[?2;3R\x1b[1;8R");
        check_equal(terminal.screen.cursor_col, UINT32_C(8));
    }

    it("uses origin-relative rows and ignores history browsing and cursor visibility") {
        uint64_t generation;
        check_equal(reply_feed(&terminal, "old\r\nA\r\nB\r\nC\r\nD\r\nE\x1b[2;4r\x1b[?6h\x1b[2;5H"), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        generation = terminal.screen.generation;
        check_equal(reply_feed(&terminal, "\x1b[?25l\x1b[6n\x1b[?6n"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[2;5R\x1b[?2;5R");
        check_equal(terminal.screen.generation, generation);
        check_true(terminal.screen.view_offset != 0u);
    }

    it("reports the active alternate cursor and preserves reply binding across RIS") {
        check_equal(reply_feed(&terminal, "main\x1b[?1049h\x1b[4;7H\x1b[6n\x1b" "c\x1b[6n"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[4;7R\x1b[1;1R");
        check_false(terminal.screen.alternate_active);
    }

    it("ignores unsupported queries, echoed responses and malformed CSI as whole sequences") {
        check_equal(reply_feed(&terminal,
            "\x1b[0n\x1b[1n\x1b[?5n\x1b[?1;0c\x1b[1;2R\x1b[>0c\x1b[1c\x1b[5;6n"
            "\x1b[0;0c\x1b[6:0n\x1b[6$n\x1b[42949672960n\x1b]title\x1b[6n\x07"), CLEARTTY_OK);
        check_equal(probe.calls, (size_t)0u);
    }

    it("propagates sink rejection after the query without applying the remaining input") {
        static const uint8_t text[] = "A\x1b[6nB";
        probe.status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_terminal_feed(&terminal, text, sizeof(text) - 1u), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.length, (size_t)0u);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'A');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, (uint32_t)' ');
        check_false(terminal.parser.feeding);
        probe.status = CLEARTTY_OK;
        check_equal(reply_feed(&terminal, "X\x1b[6n"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[1;3R");
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, (uint32_t)'X');
    }

    it("retains accepted replies when a later complete response exceeds sink capacity") {
        probe.capacity = 4u;
        check_equal(reply_feed(&terminal, "\x1b[5n\x1b[6n"), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.bytes, "\x1b[0n");
        check_equal(probe.calls, (size_t)2u);
    }

    it("rejects callback reentry and binding mutation while preserving parser state") {
        probe.reenter = true;
        check_equal(reply_feed(&terminal, "\x1b[6n\x1b[5n"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[1;1R\x1b[0n");
        check_equal(probe.recursive_status, CLEARTTY_INVALID_STATE);
        check_equal(probe.binding_status, CLEARTTY_INVALID_STATE);
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
        check_equal(terminal.parser.reply_context, &probe);
    }

    it("preserves the sink on parser reset and supports explicit headless operation") {
        check_equal(reply_feed(&terminal, "\x1b[6"), CLEARTTY_OK);
        cleartty_vt_parser_reset(&terminal.parser);
        check_equal(reply_feed(&terminal, "\x1b[6n"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[1;1R");
        check_equal(cleartty_vt_parser_set_reply(NULL, &probe, capture_reply), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser, &probe, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser, NULL, NULL), CLEARTTY_OK);
        check_equal(reply_feed(&terminal, "\x1b[5n\x1b[6n\x1b[c"), CLEARTTY_OK);
        check_equal(probe.calls, (size_t)1u);
    }

    it("formats maximum row and column coordinates at the screen bounds") {
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 4096u, 1u), CLEARTTY_OK);
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser, &probe, capture_reply), CLEARTTY_OK);
        check_equal(reply_feed(&terminal, "\x1b[4096;1H\x1b[6n"), CLEARTTY_OK);
        cleartty_terminal_destroy(&terminal);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 1u, 4096u), CLEARTTY_OK);
        check_equal(cleartty_vt_parser_set_reply(&terminal.parser, &probe, capture_reply), CLEARTTY_OK);
        check_equal(reply_feed(&terminal, "\x1b[1;4096H\x1b[?6n"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[4096;1R\x1b[?1;4096R");
    }

    it("reports default ANSI and DEC modes in their distinct namespaces") {
        uint64_t generation = terminal.screen.generation;
        check_equal(reply_feed(&terminal,
            "\x1b[4$p\x1b[?1$p\x1b[?6$p\x1b[?7$p\x1b[?25$p\x1b[?47$p"
            "\x1b[?66$p\x1b[?1047$p\x1b[?1049$p\x1b[?2004$p\x1b[7$p\x1b[?4$p"), CLEARTTY_OK);
        check_equal(probe.bytes,
            "\x1b[4;2$y\x1b[?1;2$y\x1b[?6;2$y\x1b[?7;1$y\x1b[?25;1$y\x1b[?47;2$y"
            "\x1b[?66;2$y\x1b[?1047;2$y\x1b[?1049;2$y\x1b[?2004;2$y\x1b[7;0$y\x1b[?4;0$y");
        check_equal(probe.calls, (size_t)12u);
        check_equal(terminal.screen.generation, generation);
        check_equal(terminal.screen.cursor_col, UINT32_C(0));
    }

    it("reports live set and reset modes including keypad escape aliases") {
        check_equal(reply_feed(&terminal,
            "\x1b[4h\x1b[?1;6;2004h\x1b[?7;25l\x1b="
            "\x1b[4$p\x1b[?1$p\x1b[?6$p\x1b[?7$p\x1b[?25$p\x1b[?66$p\x1b[?2004$p"
            "\x1b[4l\x1b[?1;6;2004l\x1b[?7;25h\x1b>"
            "\x1b[4$p\x1b[?1$p\x1b[?6$p\x1b[?7$p\x1b[?25$p\x1b[?66$p\x1b[?2004$p"), CLEARTTY_OK);
        check_equal(probe.bytes,
            "\x1b[4;1$y\x1b[?1;1$y\x1b[?6;1$y\x1b[?7;2$y\x1b[?25;2$y\x1b[?66;1$y\x1b[?2004;1$y"
            "\x1b[4;2$y\x1b[?1;2$y\x1b[?6;2$y\x1b[?7;1$y\x1b[?25;1$y\x1b[?66;2$y\x1b[?2004;2$y");
    }

    it("all alternate mode aliases report the active buffer without switching it") {
        uint64_t generation;
        check_equal(reply_feed(&terminal, "main\x1b[?47h\x1b[Halt"), CLEARTTY_OK);
        generation = terminal.screen.generation;
        check_equal(reply_feed(&terminal, "\x1b[?47$p\x1b[?1047$p\x1b[?1049$p"), CLEARTTY_OK);
        check_equal(terminal.screen.generation, generation);
        check_true(terminal.screen.alternate_active);
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'a');
        check_equal(reply_feed(&terminal, "\x1b[?1047l\x1b[?47$p\x1b[?1047$p\x1b[?1049$p"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[?47;1$y\x1b[?1047;1$y\x1b[?1049;1$y"
            "\x1b[?47;2$y\x1b[?1047;2$y\x1b[?1049;2$y");
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'m');
    }

    it("unknown modes including maximum uint32 and save-cursor action report unrecognized") {
        check_equal(reply_feed(&terminal, "\x1b[?1001h\x1b[?1048h"
            "\x1b[0$p\x1b[?0$p\x1b[20$p\x1b[?1001$p\x1b[?1048$p"
            "\x1b[4294967295$p\x1b[?4294967295$p"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[0;0$y\x1b[?0;0$y\x1b[20;0$y\x1b[?1001;0$y\x1b[?1048;0$y"
            "\x1b[4294967295;0$y\x1b[?4294967295;0$y");
    }

    it("queries reflect soft reset, hard reset and restored cursor modes") {
        check_equal(reply_feed(&terminal,
            "\x1b[?6h\x1b[?7l\x1b" "7\x1b[?2004h\x1b[!p"
            "\x1b[?6$p\x1b[?7$p\x1b[?2004$p\x1b" "8\x1b[?6$p\x1b[?7$p"
            "\x1b[?6h\x1b[?7l\x1b" "7\x1b[?6l\x1b[?7h\x1b" "8\x1b[?6$p\x1b[?7$p"
            "\x1b" "c\x1b[?2004$p"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[?6;2$y\x1b[?7;1$y\x1b[?2004;1$y"
            "\x1b[?6;2$y\x1b[?7;1$y\x1b[?6;1$y\x1b[?7;2$y\x1b[?2004;2$y");
    }

    it("resize queries use copied screen state without a second mode cache") {
        check_equal(reply_feed(&terminal, "\x1b[4h\x1b[?1;66;2004h\x1b[?1049h\x1b[?7;25l"), CLEARTTY_OK);
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &resized, 3u, 12u), CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen, &resized.screen), CLEARTTY_OK);
        check_equal(cleartty_vt_parser_set_reply(&resized.parser, &probe, capture_reply), CLEARTTY_OK);
        check_equal(reply_feed(&resized,
            "\x1b[4$p\x1b[?1$p\x1b[?66$p\x1b[?2004$p\x1b[?1049$p\x1b[?7$p\x1b[?25$p"), CLEARTTY_OK);
        check_equal(probe.bytes,
            "\x1b[4;1$y\x1b[?1;1$y\x1b[?66;1$y\x1b[?2004;1$y\x1b[?1049;1$y\x1b[?7;2$y\x1b[?25;2$y");
    }

    it("mode queries preserve browsed history, hidden cursor, pending wrap and clean rows") {
        uint64_t generation;
        uint32_t row, offset;
        check_equal(reply_feed(&terminal, "old\r\nA\r\nB\r\nC\r\nD\r\nE\x1b[H12345678\x1b[?25l"), CLEARTTY_OK);
        check_true(cleartty_screen_scroll_view(&terminal.screen, INT64_MAX));
        for (row = 0u; row < terminal.screen.rows; ++row)
            cleartty_screen_clear_row_dirty(&terminal.screen, row);
        generation = terminal.screen.generation;
        offset = terminal.screen.view_offset;
        check_equal(reply_feed(&terminal, "\x1b[?25$p\x1b[?7$p"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[?25;2$y\x1b[?7;1$y");
        check_equal(terminal.screen.generation, generation);
        check_equal(terminal.screen.view_offset, offset);
        check_equal(terminal.screen.cursor_col, UINT32_C(8));
        for (row = 0u; row < terminal.screen.rows; ++row)
            check_false(cleartty_screen_row_dirty(&terminal.screen, row));
    }

    it("malformed or echoed mode reports do not reply, reset or fall through to other controls") {
        check_equal(reply_feed(&terminal,
            "\x1b[?1h\x1b[2;3H\x1b[$p\x1b[?$p\x1b[;4$p\x1b[?1;7$p\x1b[4:$p"
            "\x1b[?1:0$p\x1b[?4294967296$p\x1b[?1$$p\x1b[?1$!p\x1b[!$p"
            "\x1b[?1$0p\x1b[>1$p\x1b[?1$h\x1b[4$l\x1b[?1$A\x1b[?1;1$y"), CLEARTTY_OK);
        check_equal(probe.calls, (size_t)0u);
        check_true(terminal.screen.input_modes.application_cursor);
        check_false(terminal.screen.insert_mode);
        check_equal(terminal.screen.cursor_row, UINT32_C(1));
        check_equal(terminal.screen.cursor_col, UINT32_C(2));
    }

    it("C0 and DEL preserve a query intermediate while CAN, SUB, ESC and parser reset cancel it") {
        check_equal(reply_feed(&terminal, "\x1b[?7$\x7fp\x1b[?1$\rp\x1b[?7$\x18"
            "\x1b[?7$\x1a\x1b[?7$\x1b[6n\x1b[?7$"), CLEARTTY_OK);
        cleartty_vt_parser_reset(&terminal.parser);
        check_equal(reply_feed(&terminal, "\x1b[?25$p"), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[?7;1$y\x1b[?1;2$y\x1b[1;1R\x1b[?25;1$y");
    }

    it("mode reply admission is whole and failure preserves the committed prefix") {
        static const uint8_t first[] = "A\x1b[?2004$pB";
        static const uint8_t second[] = "\x1b[?2004$pC";
        probe.capacity = sizeof("\x1b[?2004;2$y") - 2u;
        check_equal(cleartty_terminal_feed(&terminal, first, sizeof(first) - 1u), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.length, (size_t)0u);
        check_equal(terminal.screen.cursor_col, UINT32_C(1));
        probe.capacity += 1u;
        check_equal(cleartty_terminal_feed(&terminal, second, sizeof(second) - 1u), CLEARTTY_OK);
        check_equal(probe.bytes, "\x1b[?2004;2$y");
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'A');
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 1u)->codepoint, (uint32_t)'C');
    }
}
