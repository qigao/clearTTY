#include <cleartty/terminal.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <string.h>

#define OSC_A "\x1b]133;A\x07"
#define OSC_B "\x1b]133;B\x07"
#define OSC_C "\x1b]133;C\x07"
#define OSC_D "\x1b]133;D;0\x07"

static cleartty_status feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal,(const uint8_t *)text,strlen(text));
}
static cleartty_search_origin origin(uint32_t row, uint32_t col, bool exclusive) {
    return (cleartty_search_origin){row,col,exclusive};
}
static uint8_t mark_at(const cleartty_screen *screen, uint32_t row, uint32_t col) {
    if (!screen->alternate_active && row < screen->history_count)
        return screen->history_semantic_marks[
            (size_t)((screen->history_start+row)%screen->history_capacity)*(screen->cols+1u)+col];
    return screen->semantic_marks[(size_t)(row-(screen->alternate_active ? 0u : screen->history_count))*(screen->cols+1u)+col];
}

suite("OSC133 bounded semantic boundaries") {
    static allocation_probe memory;
    static cleartty_terminal terminal;
    static cleartty_screen resized;
    static cleartty_selection selected;
    static cleartty_semantic_position position;
    static char text[128];
    static size_t length;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX,.failure = STL_OUT_OF_MEMORY};
        terminal = (cleartty_terminal){0}; resized = (cleartty_screen){0};
        selected = (cleartty_selection){0}; position = (cleartty_semantic_position){0};
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory),&terminal,4u,12u,4u),CLEARTTY_OK);
    }
    after_each() {
        cleartty_screen_destroy(&resized); cleartty_terminal_destroy(&terminal);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("records split BEL and ST commands without allocation or cell damage") {
        const char *sequence = OSC_A "$ " OSC_B "x\r\n" "\x1b]133;C\x1b\\" "ok" OSC_D;
        size_t calls = memory.calls;
        for (size_t i = 0u; i < strlen(sequence); ++i)
            check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)sequence+i,1u),CLEARTTY_OK);
        check_equal(memory.calls,calls);
        check_equal(mark_at(&terminal.screen,0u,0u),(uint8_t)CLEARTTY_SEMANTIC_PROMPT);
        check_equal(mark_at(&terminal.screen,0u,2u),(uint8_t)CLEARTTY_SEMANTIC_INPUT);
        check_equal(mark_at(&terminal.screen,1u,0u),(uint8_t)CLEARTTY_SEMANTIC_OUTPUT);
        check_equal(mark_at(&terminal.screen,1u,2u),(uint8_t)CLEARTTY_SEMANTIC_END);
        check_equal(terminal.screen.shell_state[0].phase,CLEARTTY_SHELL_NONE);
        check_true(terminal.screen.shell_state[0].exit_known);
        check_equal(terminal.screen.shell_state[0].exit_status,INT64_C(0));
    }
    static const char *const bad[] = {"", "E", "A;", "A;k=i", "B;0", "C;0", "D;", "D;-", "D;1;2",
        "D;9223372036854775808", "D;-9223372036854775809", "D; 1", "D;0x1"};
    for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("consumes unsupported or malformed commands unchanged: %s",bad[i]) {
        check_equal(feed(&terminal,OSC_A),CLEARTTY_OK);
        uint64_t generation = terminal.screen.generation;
        check_equal(feed(&terminal,"\x1b]133;"),CLEARTTY_OK); check_equal(feed(&terminal,bad[i]),CLEARTTY_OK);
        check_equal(feed(&terminal,"\x1b\\"),CLEARTTY_OK);
        check_equal(terminal.screen.shell_state[0].phase,CLEARTTY_SHELL_PROMPT);
        check_equal(terminal.screen.generation,generation);
        check_equal(mark_at(&terminal.screen,0u,0u),(uint8_t)CLEARTTY_SEMANTIC_PROMPT);
    }
    }
    it("bounds signed exit status and distinguishes absent status") {
        check_equal(feed(&terminal,"\x1b]133;D;-9223372036854775808\x07"),CLEARTTY_OK);
        check_equal(terminal.screen.shell_state[0].exit_status,INT64_MIN);
        check_equal(feed(&terminal,"\x1b]133;D;9223372036854775807\x07"),CLEARTTY_OK);
        check_equal(terminal.screen.shell_state[0].exit_status,INT64_MAX);
        check_equal(feed(&terminal,OSC_A),CLEARTTY_OK); check_true(terminal.screen.shell_state[0].exit_known);
        check_equal(feed(&terminal,"\x1b]133;D\x07"),CLEARTTY_OK);
        check_false(terminal.screen.shell_state[0].exit_known);
        check_equal(terminal.screen.shell_state[0].exit_status,INT64_C(0));
    }
    it("supports strict directional inline prompt navigation without wrap") {
        check_equal(feed(&terminal,OSC_A ">" OSC_B "a" OSC_C "xx" OSC_D OSC_A ">" OSC_B "b" OSC_C "yy" OSC_D),CLEARTTY_OK);
        check_equal(cleartty_screen_prompt(&terminal.screen,origin(0u,0u,false),false,&position),CLEARTTY_OK);
        check_true(position.found); check_equal(position.row,0u); check_equal(position.col,4u);
        check_equal(cleartty_screen_prompt(&terminal.screen,origin(0u,4u,false),true,&position),CLEARTTY_OK);
        check_true(position.found); check_equal(position.col,0u);
        check_equal(cleartty_screen_prompt(&terminal.screen,origin(0u,0u,false),true,&position),CLEARTTY_OK);
        check_false(position.found);
    }
    it("selects exact inline output independently of prompts and command input") {
        check_equal(feed(&terminal,OSC_A ">" OSC_B "a" OSC_C "xx" OSC_D OSC_A ">" OSC_B "b" OSC_C "yy" OSC_D),CLEARTTY_OK);
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(0u,12u,false),true,&selected),CLEARTTY_OK);
        check_true(selected.active); check_equal(selected.first_col,6u); check_equal(selected.last_col,7u);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen,&selected,text,sizeof(text),&length),CLEARTTY_OK);
        check_equal(text,"yy");
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(0u,6u,true),true,&selected),CLEARTTY_OK);
        check_equal(selected.first_col,2u); check_equal(selected.last_col,3u);
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(0u,2u,true),false,&selected),CLEARTTY_OK);
        check_equal(selected.first_col,6u);
    }
    it("keeps empty prompts and coincident boundaries but skips empty output") {
        check_equal(feed(&terminal,OSC_A OSC_B OSC_C OSC_D),CLEARTTY_OK);
        check_equal(mark_at(&terminal.screen,0u,0u),(uint8_t)CLEARTTY_SEMANTIC_MASK);
        check_equal(cleartty_screen_prompt(&terminal.screen,origin(0u,1u,false),true,&position),CLEARTTY_OK);
        check_true(position.found); check_equal(position.col,0u);
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(0u,1u,false),true,&selected),CLEARTTY_OK);
        check_false(selected.active);
    }
    it("uses only explicit C and D or the active output cursor") {
        check_equal(feed(&terminal,OSC_A ">" OSC_B "input\r\nresult" OSC_D),CLEARTTY_OK);
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(3u,12u,false),true,&selected),CLEARTTY_OK);
        check_false(selected.active);
        check_equal(feed(&terminal,"\r\n" OSC_C "live"),CLEARTTY_OK);
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(3u,12u,false),true,&selected),CLEARTTY_OK);
        check_true(selected.active);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen,&selected,text,sizeof(text),&length),CLEARTTY_OK);
        check_equal(text,"live");
    }
    it("terminates output at the next explicit prompt even without D") {
        check_equal(feed(&terminal,OSC_C "one" OSC_A ">"),CLEARTTY_OK);
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(0u,12u,false),true,&selected),CLEARTTY_OK);
        check_true(selected.active); check_equal(selected.first_col,0u); check_equal(selected.last_col,2u);
    }
    it("expands boundaries inside a wide glyph to its complete owner") {
        check_equal(feed(&terminal,"\xe4\xb8\xad\x1b[1;2H" OSC_C "\x1b[1;3H" OSC_D),CLEARTTY_OK);
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(0u,12u,false),true,&selected),CLEARTTY_OK);
        check_true(selected.active); check_equal(selected.first_col,0u); check_equal(selected.last_col,1u);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen,&selected,text,sizeof(text),&length),CLEARTTY_OK);
        check_equal(text,"\xe4\xb8\xad");
    }
    it("keeps banks and phase independent and preserves metadata on soft and parser reset") {
        check_equal(feed(&terminal,OSC_A "$" OSC_B "\x1b[?47h" OSC_C "alt" OSC_D "\x1b[?47l\x1b[!p"),CLEARTTY_OK);
        cleartty_vt_parser_reset(&terminal.parser);
        check_equal(terminal.screen.shell_state[0].phase,CLEARTTY_SHELL_INPUT);
        check_equal(terminal.screen.shell_state[1].phase,CLEARTTY_SHELL_NONE);
        check_equal(mark_at(&terminal.screen,0u,0u),(uint8_t)CLEARTTY_SEMANTIC_PROMPT);
        check_equal(feed(&terminal,"\x1b[?47h"),CLEARTTY_OK);
        check_equal(mark_at(&terminal.screen,0u,1u),(uint8_t)CLEARTTY_SEMANTIC_OUTPUT);
        check_equal(feed(&terminal,"\x1b" "c"),CLEARTTY_OK);
        check_false(terminal.screen.alternate_active);
        check_equal(mark_at(&terminal.screen,0u,0u),(uint8_t)0u);
        check_equal(terminal.screen.shell_state[0].phase,CLEARTTY_SHELL_NONE);
        check_equal(terminal.screen.shell_state[1].phase,CLEARTTY_SHELL_NONE);
    }
    it("retires annotations with evicted history and preserves surviving chronological rows") {
        for (unsigned i = 0u; i < 10u; ++i) check_equal(feed(&terminal,OSC_A "$" OSC_B "x\r\n" OSC_C "ok" OSC_D "\r\n"),CLEARTTY_OK);
        check_equal(terminal.screen.history_count,4u);
        check_equal(cleartty_screen_prompt(&terminal.screen,origin(0u,12u,false),false,&position),CLEARTTY_OK);
        check_true(position.found); check_less(position.row,8u);
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(7u,12u,false),true,&selected),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_logical_lines(&terminal.screen,&selected,text,sizeof(text),&length),CLEARTTY_OK);
        check_equal(text,"ok");
        cleartty_screen_clear_history(&terminal.screen); check_equal(terminal.screen.history_count,0u);
    }
    it("preserves a new prompt at partial erase leading boundary and clears full rows") {
        check_equal(feed(&terminal,OSC_A "123" OSC_B "abc\r" OSC_A "\x1b[K$"),CLEARTTY_OK);
        check_equal(mark_at(&terminal.screen,0u,0u),(uint8_t)CLEARTTY_SEMANTIC_PROMPT);
        check_equal(mark_at(&terminal.screen,0u,3u),(uint8_t)0u);
        check_equal(feed(&terminal,"\x1b[2K"),CLEARTTY_OK);
        check_equal(mark_at(&terminal.screen,0u,0u),(uint8_t)0u);
    }
    it("shifts inserted and deleted column boundaries without orphaning clipped marks") {
        check_equal(feed(&terminal,OSC_A "ab" OSC_B "cd" OSC_C "ef" OSC_D "\x1b[1;2H\x1b[2@"),CLEARTTY_OK);
        check_equal(mark_at(&terminal.screen,0u,4u),(uint8_t)CLEARTTY_SEMANTIC_INPUT);
        check_equal(mark_at(&terminal.screen,0u,6u),(uint8_t)CLEARTTY_SEMANTIC_OUTPUT);
        check_equal(feed(&terminal,"\x1b[2P"),CLEARTTY_OK);
        check_equal(mark_at(&terminal.screen,0u,2u),(uint8_t)CLEARTTY_SEMANTIC_INPUT);
        check_equal(mark_at(&terminal.screen,0u,4u),(uint8_t)CLEARTTY_SEMANTIC_OUTPUT);
    }
    it("moves boundaries with insert/delete lines and clears new scroll rows") {
        check_equal(feed(&terminal,OSC_A "$\r\n" OSC_C "ok" OSC_D "\x1b[1;1H\x1b[L"),CLEARTTY_OK);
        check_equal(mark_at(&terminal.screen,0u,0u),(uint8_t)0u);
        check_equal(mark_at(&terminal.screen,1u,0u),(uint8_t)CLEARTTY_SEMANTIC_PROMPT);
        check_equal(feed(&terminal,"\x1b[M"),CLEARTTY_OK);
        check_equal(mark_at(&terminal.screen,0u,0u),(uint8_t)CLEARTTY_SEMANTIC_PROMPT);
        check_equal(mark_at(&terminal.screen,3u,0u),(uint8_t)0u);
    }
    for (unsigned width = 2u; width <= 17u; ++width) {
    it("reflows inline output and zero-width trailing marks at width%u",width) {
        check_equal(feed(&terminal,OSC_A ">" OSC_B "x" OSC_C "abcde" OSC_D),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,8u,width,8u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_command_output(&resized,origin(resized.history_count+7u,width,false),true,&selected),CLEARTTY_OK);
        check_true(selected.active);
        check_equal(cleartty_screen_copy_logical_lines(&resized,&selected,text,sizeof(text),&length),CLEARTTY_OK);
        check_equal(text,"abcde");
        check_true(resized.shell_state[0].exit_known);
    }
    }
    it("retains markers in otherwise empty rows and beyond trimmed trailing blanks") {
        check_equal(feed(&terminal,"\x1b[3;10H" OSC_A "\x1b[1;1H"),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,8u,6u,8u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_prompt(&resized,origin(7u,6u,false),true,&position),CLEARTTY_OK);
        check_true(position.found); check_equal(position.row,3u); check_equal(position.col,3u);
    }
    it("retains a marker at column zero of an otherwise empty hard row") {
        check_equal(feed(&terminal,"\x1b[3;1H" OSC_A "\x1b[1;1H"),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,8u,6u,8u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_prompt(&resized,origin(7u,6u,false),true,&position),CLEARTTY_OK);
        check_true(position.found); check_equal(position.row,2u); check_equal(position.col,0u);
    }
    it("keeps primary history markers while reflowing with an alternate grid active") {
        check_equal(feed(&terminal,OSC_A ">" OSC_B "x" OSC_C "abcde" OSC_D "\x1b[?47h\x1b[H" OSC_A "alt"),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,8u,4u,8u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_true(resized.alternate_active); check_equal(mark_at(&resized,0u,0u),(uint8_t)CLEARTTY_SEMANTIC_PROMPT);
        cleartty_screen_buffer_mode(&resized,47u,false);
        check_equal(cleartty_screen_command_output(&resized,origin(resized.history_count+7u,4u,false),true,&selected),CLEARTTY_OK);
        check_true(selected.active);
        check_equal(cleartty_screen_copy_logical_lines(&resized,&selected,text,sizeof(text),&length),CLEARTTY_OK);
        check_equal(text,"abcde");
    }
    it("preserves complete row boundaries when only height changes") {
        check_equal(feed(&terminal,OSC_A ">x\r\n" OSC_C "ok" OSC_D "\r\n" OSC_A "$"),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,2u,12u,4u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_command_output(&resized,origin(resized.history_count+1u,12u,false),true,&selected),CLEARTTY_OK);
        check_true(selected.active);
        check_equal(cleartty_screen_copy_logical_lines(&resized,&selected,text,sizeof(text),&length),CLEARTTY_OK); check_equal(text,"ok");
    }
    it("retains deferred-wrap markers and clips plain resize boundaries") {
        check_equal(feed(&terminal,"123456789012" OSC_A),CLEARTTY_OK);
        check_equal(mark_at(&terminal.screen,0u,12u),(uint8_t)CLEARTTY_SEMANTIC_PROMPT);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,4u,6u,4u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_prompt(&resized,origin(3u,6u,false),true,&position),CLEARTTY_OK);
        check_false(position.found);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK);
        check_equal(cleartty_screen_prompt(&resized,origin(3u,6u,false),true,&position),CLEARTTY_OK);
        check_true(position.found); check_equal(position.col,6u);
    }
    it("leaves query outputs and resize destination intact on invalid input or metadata") {
        position = (cleartty_semantic_position){23u,42u,true};
        check_equal(cleartty_screen_prompt(&terminal.screen,origin(4u,0u,false),true,&position),CLEARTTY_INVALID_ARGUMENT);
        check_equal(position.row,23u); check_equal(position.col,42u);
        check_equal(cleartty_screen_prompt(NULL,origin(0u,0u,false),true,&position),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_screen_command_output(&terminal.screen,origin(0u,0u,false),true,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,3u,6u,4u),CLEARTTY_OK);
        uint64_t generation = resized.generation;
        terminal.screen.semantic_marks[0] = 0x80u;
        check_equal(cleartty_screen_prompt(&terminal.screen,origin(0u,0u,false),true,&position),CLEARTTY_INVALID_STATE);
        check_equal(position.row,23u);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_INVALID_STATE);
        check_equal(resized.generation,generation);
    }
}
