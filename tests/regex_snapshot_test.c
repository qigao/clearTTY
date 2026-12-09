#include <cleartty/regex_snapshot.h>
#include <cleartty/terminal.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <string.h>

static cleartty_status take_snapshot(cleartty_terminal *terminal, allocation_probe *memory, const char *expression,
    uint32_t first, uint32_t last, cleartty_regex_snapshot_limits limits, cleartty_regex_snapshot **out) {
    uint32_t pattern[CLEARTTY_SEARCH_MAX_CODEPOINTS]; size_t length = 0u;
    vstr source = vstr_from_cstr(expression);
    while (source.len != 0u) {
        if (length == CLEARTTY_SEARCH_MAX_CODEPOINTS) return CLEARTTY_CAPACITY_EXCEEDED;
        if (!vstr_utf8_next(&source,&pattern[length++])) return CLEARTTY_INVALID_DATA;
    }
    return cleartty_screen_regex_snapshot(allocation_probe_allocator(memory),&terminal->screen,
        pattern,length,first,last,limits,out);
}
static cleartty_status feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal,(const uint8_t *)text,strlen(text));
}

suite("owned bounded regex capture snapshots") {
    static allocation_probe memory;
    static cleartty_terminal terminal;
    static cleartty_regex_snapshot *snapshot;
    static cleartty_regex_snapshot_limits limits;
    static cleartty_regex_target_state state;
    static const cleartty_regex_target *target;
    before_each() {
        memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        terminal = (cleartty_terminal){0}; snapshot = NULL; target = NULL;
        limits = (cleartty_regex_snapshot_limits){8u,65536u,4096u,1024u*1024u};
        state = (cleartty_regex_target_state){.current=true,.match={.capture_count=23u}};
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory),&terminal,3u,8u,3u),CLEARTTY_OK);
    }
    after_each() {
        cleartty_regex_snapshot_destroy(snapshot); cleartty_terminal_destroy(&terminal);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("owns whole and subgroup UTF8 after the original pattern and Screen are gone") {
        check_equal(feed(&terminal,"a.c:12"),CLEARTTY_OK);
        check_equal(take_snapshot(&terminal,&memory,"([^:]+):([0-9]+)",0u,2u,limits,&snapshot),CLEARTTY_OK);
        check_equal(cleartty_regex_snapshot_count(snapshot),(size_t)1u);
        check_equal(cleartty_regex_snapshot_at(snapshot,0u,&target),CLEARTTY_OK);
        check_true(vstr_eq(target->text[0],vstr_from_cstr("a.c:12")));
        check_true(vstr_eq(target->text[1],vstr_from_cstr("a.c")));
        check_true(vstr_eq(target->text[2],vstr_from_cstr("12")));
        cleartty_terminal_destroy(&terminal);
        check_true(vstr_eq(target->text[0],vstr_from_cstr("a.c:12")));
        check_equal(target->text[1].data[target->text[1].len],'\0');
    }
    it("retains complete combining CJK and ZWJ owners without soft-wrap padding") {
        check_equal(feed(&terminal,"abcdefg\xe4\xb8\xad" "e\xcc\x81\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb"),CLEARTTY_OK);
        check_equal(take_snapshot(&terminal,&memory,"g(.+)",1u,1u,limits,&snapshot),CLEARTTY_OK);
        check_equal(cleartty_regex_snapshot_at(snapshot,0u,&target),CLEARTTY_OK);
        check_true(vstr_eq(target->text[1],vstr_from_cstr("\xe4\xb8\xad" "e\xcc\x81\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb")));
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK);
        check_true(state.current); check_equal(state.match.captures[0].first.row,0u);
    }
    it("maps unchanged rows into retained history without allocating or mutating Screen") {
        check_equal(feed(&terminal,"skip\r\ntarget\r\nmore"),CLEARTTY_OK);
        check_equal(take_snapshot(&terminal,&memory,"(target)",0u,2u,limits,&snapshot),CLEARTTY_OK);
        check_equal(feed(&terminal,"\r\nnext\r\nlast"),CLEARTTY_OK);
        size_t calls = memory.calls, bytes = memory.used; uint64_t generation = terminal.screen.generation;
        memory.fail_at = calls+1u;
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK);
        check_true(state.current); check_equal(state.match.captures[0].first.row,1u);
        check_equal(memory.calls,calls); check_equal(memory.used,bytes); check_equal(terminal.screen.generation,generation);
        check_equal(feed(&terminal,"\r\na\r\nb"),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK);
        check_true(state.current); check_equal(state.match.captures[0].first.row,0u);
        check_equal(cleartty_regex_snapshot_at(snapshot,0u,&target),CLEARTTY_OK); check_equal(target->match.captures[0].first.row,1u);
        check_equal(feed(&terminal,"\r\nc"),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK); check_false(state.current);
    }
    it("rejects overwritten targets without substituting identical text elsewhere") {
        check_equal(feed(&terminal,"target\r\ntarget"),CLEARTTY_OK);
        check_equal(take_snapshot(&terminal,&memory,"target",0u,2u,limits,&snapshot),CLEARTTY_OK);
        check_equal(feed(&terminal,"\x1b[1;1HX"),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK);
        check_false(state.current); check_equal(state.match.capture_count,(size_t)0u);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,1u,&state),CLEARTTY_OK); check_true(state.current);
        check_equal(cleartty_regex_snapshot_at(snapshot,0u,&target),CLEARTTY_OK); check_true(vstr_eq(target->text[0],vstr_from_cstr("target")));
    }
    it("invalidates the complete soft-line context even if matched bytes are unchanged") {
        check_equal(feed(&terminal,"BEGINabcdefghijEND"),CLEARTTY_OK);
        check_equal(take_snapshot(&terminal,&memory,"^BEGIN([a-z]+)END$",1u,1u,limits,&snapshot),CLEARTTY_OK);
        check_equal(feed(&terminal,"\x1b[3;1HX"),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK); check_false(state.current);
    }
    it("checks a newly soft-linked predecessor outside the saved line versions") {
        check_equal(feed(&terminal,"first\r\ntarget"),CLEARTTY_OK);
        check_equal(take_snapshot(&terminal,&memory,"^target$",1u,1u,limits,&snapshot),CLEARTTY_OK);
        check_equal(feed(&terminal,"\x1b[1;8HXZ"),CLEARTTY_OK);
        /* Restore only the target bytes; its old content version is necessarily
         * stale. The boundary case below isolates predecessor wrap semantics. */
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK); check_false(state.current);
    }
    it("does not accept an unchanged line after its previously hard predecessor joins it") {
        check_equal(feed(&terminal,"first\r\ntarget"),CLEARTTY_OK);
        check_equal(take_snapshot(&terminal,&memory,"^target$",1u,1u,limits,&snapshot),CLEARTTY_OK);
        terminal.screen.row_states[0].wrap_at = 8u;
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK); check_false(state.current);
    }
    it("rejects appended soft context beyond the original domain end") {
        check_equal(feed(&terminal,"\x1b[3;1Htarget"),CLEARTTY_OK);
        terminal.screen.row_states[2].wrap_at = 8u;
        check_equal(take_snapshot(&terminal,&memory,"target",2u,2u,limits,&snapshot),CLEARTTY_OK);
        check_equal(feed(&terminal,"\r\n"),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK); check_false(state.current);
    }
    it("treats inactive bank RIS and evicted versions as stale") {
        check_equal(feed(&terminal,"target"),CLEARTTY_OK);
        check_equal(take_snapshot(&terminal,&memory,"target",0u,2u,limits,&snapshot),CLEARTTY_OK);
        check_equal(feed(&terminal,"\x1b[?1049halt"),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK); check_false(state.current);
        check_equal(feed(&terminal,"\x1b[?1049l"),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK); check_true(state.current);
        check_equal(feed(&terminal,"\x1b" "c"),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_OK); check_false(state.current);
    }
    it("publishes an independent empty owner with zero result and text quotas") {
        limits.matches = 0u; limits.text_bytes = 0u;
        check_equal(take_snapshot(&terminal,&memory,"x",0u,2u,limits,&snapshot),CLEARTTY_OK);
        check_equal(cleartty_regex_snapshot_count(snapshot),(size_t)0u);
        check_equal(cleartty_regex_snapshot_at(snapshot,0u,&target),CLEARTTY_INVALID_ARGUMENT); check_null(target);
    }
    it("charges every capture terminator and accepts exactly the aggregate text quota") {
        check_equal(feed(&terminal,"x"),CLEARTTY_OK); limits.text_bytes = 3u;
        size_t bytes = memory.used;
        check_equal(take_snapshot(&terminal,&memory,"(x)",0u,2u,limits,&snapshot),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(snapshot); check_equal(memory.used,bytes);
        limits.text_bytes = 4u;
        check_equal(take_snapshot(&terminal,&memory,"(x)",0u,2u,limits,&snapshot),CLEARTTY_OK);
    }
    it("charges exact selected metadata context and text bytes against the storage quota") {
        check_equal(feed(&terminal,"x"),CLEARTTY_OK); size_t baseline = memory.used;
        check_equal(take_snapshot(&terminal,&memory,"(x)",0u,2u,limits,&snapshot),CLEARTTY_OK);
        size_t exact = memory.used-baseline; cleartty_regex_snapshot_destroy(snapshot); snapshot = NULL;
        limits.storage_bytes = exact-1u;
        check_equal(take_snapshot(&terminal,&memory,"(x)",0u,2u,limits,&snapshot),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(snapshot); check_equal(memory.used,baseline);
        limits.storage_bytes = exact;
        check_equal(take_snapshot(&terminal,&memory,"(x)",0u,2u,limits,&snapshot),CLEARTTY_OK);
        check_equal(memory.used-baseline,exact);
    }
    it("destroys earlier results on result work and pattern failure") {
        check_equal(feed(&terminal,"x x"),CLEARTTY_OK); size_t baseline = memory.used;
        limits.matches = 1u;
        check_equal(take_snapshot(&terminal,&memory,"x",0u,2u,limits,&snapshot),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(snapshot); check_equal(memory.used,baseline);
        limits.matches = 8u; limits.work = 1u;
        check_equal(take_snapshot(&terminal,&memory,"x",0u,2u,limits,&snapshot),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(snapshot); check_equal(memory.used,baseline);
        limits.work = 65536u;
        check_equal(take_snapshot(&terminal,&memory,"(",0u,2u,limits,&snapshot),CLEARTTY_INVALID_DATA);
        check_null(snapshot); check_equal(memory.used,baseline);
    }
    it("propagates selected allocator errors at every construction allocation with complete rollback") {
        check_equal(feed(&terminal,"x x"),CLEARTTY_OK); size_t baseline = memory.used, live = memory.live, start = memory.calls;
        check_equal(take_snapshot(&terminal,&memory,"(x)",0u,2u,limits,&snapshot),CLEARTTY_OK);
        size_t allocations = memory.calls-start; check_greater(allocations,(size_t)4u);
        cleartty_regex_snapshot_destroy(snapshot); snapshot = NULL;
        const stl_status failures[] = {STL_OUT_OF_MEMORY,STL_CAPACITY_EXCEEDED,STL_INVALID_ARGUMENT,STL_NOT_FOUND};
        const cleartty_status expected[] = {CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED,CLEARTTY_INVALID_ARGUMENT,CLEARTTY_DEPENDENCY_ERROR};
        for (size_t error = 0u; error < 4u; ++error) {
            memory.failure = failures[error];
            for (size_t i = 1u; i <= allocations; ++i) {
                memory.fail_at = memory.calls+i;
                check_equal(take_snapshot(&terminal,&memory,"(x)",0u,2u,limits,&snapshot),expected[error]);
                check_null(snapshot); check_equal(memory.used,baseline); check_equal(memory.live,live);
            }
        }
        memory.fail_at = 0u;
    }
    it("fails when context row versions are exhausted rather than publishing unaddressable candidates") {
        check_equal(feed(&terminal,"BEGINabcdefghijEND"),CLEARTTY_OK); size_t baseline = memory.used;
        terminal.screen.row_tokens[2] = 0u;
        check_equal(take_snapshot(&terminal,&memory,"abcdef",0u,2u,limits,&snapshot),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(snapshot); check_equal(memory.used,baseline);
    }
    it("preserves existing owners and query outputs on invalid arguments or Screen state") {
        check_equal(feed(&terminal,"x"),CLEARTTY_OK);
        check_equal(take_snapshot(&terminal,&memory,"x",0u,2u,limits,&snapshot),CLEARTTY_OK);
        cleartty_regex_snapshot *original = snapshot; size_t calls = memory.calls;
        check_equal(take_snapshot(&terminal,&memory,"x",0u,2u,limits,&snapshot),CLEARTTY_INVALID_ARGUMENT);
        check_true(snapshot == original); check_equal(memory.calls,calls);
        check_equal(cleartty_regex_snapshot_at(snapshot,1u,&target),CLEARTTY_INVALID_ARGUMENT); check_null(target);
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,1u,&state),CLEARTTY_INVALID_ARGUMENT);
        check_true(state.current); check_equal(state.match.capture_count,(size_t)23u);
        terminal.screen.history_count = 4u;
        check_equal(cleartty_screen_regex_snapshot_current(&terminal.screen,snapshot,0u,&state),CLEARTTY_INVALID_STATE);
        terminal.screen.history_count = 0u;
        check_equal(state.match.capture_count,(size_t)23u);
    }
}
