#include <cleartty/terminal.h>
#include <tinytest.h>
#include <string.h>

typedef struct title_probe {
    char bytes[CLEARTTY_VT_MAX_TITLE_BYTES + 1];
    size_t length, calls;
    cleartty_status status, recursive_status, binding_status;
    cleartty_vt_parser *parser;
    bool reenter;
} title_probe;

static cleartty_status capture_title(void *context, const uint8_t *bytes, size_t length) {
    title_probe *probe = context;
    ++probe->calls;
    if (probe->reenter) {
        probe->recursive_status = cleartty_vt_parser_feed(probe->parser, (const uint8_t *)"Y", 1u);
        probe->binding_status = cleartty_vt_parser_set_title(probe->parser, NULL, NULL);
        cleartty_vt_parser_reset(probe->parser);
    }
    if (probe->status != CLEARTTY_OK) return probe->status;
    if (length >= sizeof(probe->bytes)) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(probe->bytes, bytes, length);
    probe->bytes[length] = '\0'; probe->length = length;
    return CLEARTTY_OK;
}

static cleartty_status title_feed(cleartty_terminal *terminal, const char *text) {
    size_t index;
    for (index = 0u; text[index] != '\0'; ++index) {
        cleartty_status status = cleartty_terminal_feed(terminal, (const uint8_t *)text + index, 1u);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}

suite("VT OSC titles") {
    static cleartty_terminal terminal;
    static title_probe probe;
    before_each() {
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(), &terminal, 2u, 8u), CLEARTTY_OK);
        probe = (title_probe){0}; probe.parser = &terminal.parser;
        check_equal(cleartty_vt_parser_set_title(probe.parser, &probe, capture_title), CLEARTTY_OK);
    }
    after_each() { cleartty_terminal_destroy(&terminal); }

    it("accepts fragmented OSC 0 and 2 with BEL and ST including Chinese and empty titles") {
        uint64_t generation = terminal.screen.generation;
        cleartty_screen_clear_row_dirty(&terminal.screen, 0u);
        cleartty_screen_clear_row_dirty(&terminal.screen, 1u);
        check_equal(title_feed(&terminal, "\x1b]0;first\x07"), CLEARTTY_OK);
        check_equal(probe.bytes, "first");
        check_equal(title_feed(&terminal, "\x1b]2;\xe4\xb8\xad\xe6\x96\x87\xf0\x9f\x98\x80\x1b\\"), CLEARTTY_OK);
        check_equal(probe.bytes, "\xe4\xb8\xad\xe6\x96\x87\xf0\x9f\x98\x80");
        check_equal(probe.length, (size_t)10u);
        check_equal(title_feed(&terminal, "\x1b]2;\x07"), CLEARTTY_OK);
        check_equal(probe.bytes, ""); check_equal(probe.calls, (size_t)3u);
        check_equal(terminal.screen.generation, generation);
        check_false(cleartty_screen_row_dirty(&terminal.screen, 0u));
        check_false(cleartty_screen_row_dirty(&terminal.screen, 1u));
    }
    it("discards unsupported commands malformed UTF-8 controls and cancelled titles whole") {
        static const char *invalid[] = {
            "\x1b]1;icon\x07", "\x1b]22;unsupported\x07", "\x1b]2missing separator\x07",
            "\x1b]2;bad\xc0\xaf\x07", "\x1b]2;bad\xed\xa0\x80\x07",
            "\x1b]2;bad\xf4\x90\x80\x80\x07", "\x1b]2;bad\xe4\xb8\x07",
            "\x1b]2;bad\nline\x07", "\x1b]2;bad\xc2\x9b\x07",
            "\x1b]2;cancel\x18", "\x1b]2;cancel\x1a",
            "\x1b]2;bad\x1bXignored\x1b\\", "\x1b]2;bad\x1b\x07",
            "\x1bP2;not OSC\x1b\\"
        };
        size_t index;
        for (index = 0u; index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
            check_equal(title_feed(&terminal, invalid[index]), CLEARTTY_OK);
            check_equal(probe.calls, (size_t)0u);
            check_equal(terminal.parser.state, CLEARTTY_VT_GROUND);
        }
        check_equal(title_feed(&terminal, "\x1b]2;valid\x07X"), CLEARTTY_OK);
        check_equal(probe.bytes, "valid");
        check_equal(cleartty_screen_cell(&terminal.screen, 0u, 0u)->codepoint, (uint32_t)'X');
    }
    it("accepts the exact title budget and discards an overlong title without truncation") {
        char protocol[CLEARTTY_VT_MAX_TITLE_BYTES + 7];
        memcpy(protocol, "\x1b]2;", 4u);
        memset(protocol + 4u, 'x', CLEARTTY_VT_MAX_TITLE_BYTES + 1u);
        protocol[CLEARTTY_VT_MAX_TITLE_BYTES + 5u] = '\x07';
        protocol[CLEARTTY_VT_MAX_TITLE_BYTES + 6u] = '\0';
        check_equal(title_feed(&terminal, protocol), CLEARTTY_OK);
        check_equal(probe.calls, (size_t)0u);
        protocol[CLEARTTY_VT_MAX_TITLE_BYTES + 4u] = '\x07';
        protocol[CLEARTTY_VT_MAX_TITLE_BYTES + 5u] = '\0';
        check_equal(title_feed(&terminal, protocol), CLEARTTY_OK);
        check_equal(probe.length, (size_t)CLEARTTY_VT_MAX_TITLE_BYTES);
        check_equal(probe.calls, (size_t)1u);
        check_equal(probe.bytes[CLEARTTY_VT_MAX_TITLE_BYTES - 1u], 'x');
    }
    it("preserves binding across parser and screen resets and forbids callback reentry") {
        probe.reenter = true;
        check_equal(title_feed(&terminal, "\x1b]2;one\x07"), CLEARTTY_OK);
        check_equal(probe.recursive_status, CLEARTTY_INVALID_STATE);
        check_equal(probe.binding_status, CLEARTTY_INVALID_STATE);
        cleartty_vt_parser_reset(&terminal.parser);
        check_equal(title_feed(&terminal, "\x1b" "c\x1b[!p\x1b]0;two\x1b\\"), CLEARTTY_OK);
        check_equal(probe.bytes, "two"); check_equal(probe.calls, (size_t)2u);
        check_equal(cleartty_vt_parser_set_title(NULL, NULL, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_vt_parser_set_title(&terminal.parser, &probe, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_vt_parser_set_title(&terminal.parser, NULL, NULL), CLEARTTY_OK);
        check_equal(title_feed(&terminal, "\x1b]2;headless\x07"), CLEARTTY_OK);
        check_equal(probe.calls, (size_t)2u);
    }
    it("propagates sink failure at the terminator without processing its input suffix") {
        static const char sequence[] = "A\x1b]2;rejected\x1b\\B";
        probe.status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_terminal_feed(&terminal, (const uint8_t *)sequence, sizeof(sequence) - 1u),
            CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.calls, (size_t)1u);
        check_equal(terminal.screen.cursor_col, UINT32_C(1));
        check_equal(terminal.parser.state, CLEARTTY_VT_GROUND);
        probe.status = CLEARTTY_OK;
        check_equal(title_feed(&terminal, "\x1b]2;accepted\x07"), CLEARTTY_OK);
        check_equal(probe.bytes, "accepted");
    }
}
