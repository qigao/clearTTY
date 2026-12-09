#include <cleartty/regex_matches.h>
#include <cleartty/terminal.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <string.h>

typedef struct regex_probe {
    const cleartty_screen *screen;
    cleartty_regex_match matches[16];
    char text[16][CLEARTTY_REGEX_MAX_CAPTURES+1][128];
    size_t calls, fail_at;
    cleartty_status failure;
} regex_probe;
static cleartty_status collect_match(void *context, const cleartty_regex_match *match) {
    regex_probe *probe = context;
    if (probe->calls == 16u) return CLEARTTY_CAPACITY_EXCEEDED;
    size_t index = probe->calls++; probe->matches[index] = *match;
    if (probe->calls == probe->fail_at) return probe->failure;
    for (size_t group = 0u; group <= match->capture_count; ++group) {
        const cleartty_regex_capture *capture = &match->captures[group];
        if (!capture->matched) continue;
        cleartty_selection selection = {capture->first.row,capture->first.col,capture->last.row,capture->last.col,true,false};
        size_t length;
        cleartty_status status = cleartty_screen_copy_logical_lines(probe->screen,&selection,probe->text[index][group],128u,&length);
        if (status != CLEARTTY_OK) return status;
    }
    return CLEARTTY_OK;
}
static cleartty_status decode_pattern(const char *source, uint32_t *pattern, size_t *out) {
    vstr text = vstr_from_cstr(source); size_t count = 0u;
    while (text.len != 0u) {
        if (count == CLEARTTY_SEARCH_MAX_CODEPOINTS) return CLEARTTY_CAPACITY_EXCEEDED;
        if (!vstr_utf8_next(&text,&pattern[count++])) return CLEARTTY_INVALID_DATA;
    }
    *out = count; return CLEARTTY_OK;
}
static cleartty_status enumerate(regex_probe *probe, const char *source, uint32_t first, uint32_t last,
    size_t maximum, size_t work, cleartty_regex_scan *out) {
    uint32_t pattern[CLEARTTY_SEARCH_MAX_CODEPOINTS]; size_t length;
    cleartty_status status = decode_pattern(source,pattern,&length);
    if (status != CLEARTTY_OK) return status;
    return cleartty_screen_regex_matches(probe->screen,pattern,length,first,last,maximum,work,collect_match,probe,out);
}
static cleartty_status validate(const char *source, size_t *out) {
    uint32_t pattern[CLEARTTY_SEARCH_MAX_CODEPOINTS]; size_t length;
    cleartty_status status = decode_pattern(source,pattern,&length);
    return status == CLEARTTY_OK ? cleartty_regex_pattern_validate(cleartty_heap_allocator(),pattern,length,out) : status;
}
static cleartty_status feed(cleartty_terminal *terminal, const char *text) {
    return cleartty_terminal_feed(terminal,(const uint8_t *)text,strlen(text));
}

suite("bounded streaming regex capture enumeration") {
    static allocation_probe memory;
    static cleartty_terminal terminal;
    static cleartty_screen resized;
    static regex_probe probe;
    static cleartty_regex_scan result;
    before_each() {
        memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        terminal = (cleartty_terminal){0}; resized = (cleartty_screen){0};
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory),&terminal,4u,8u,6u),CLEARTTY_OK);
        probe = (regex_probe){.screen=&terminal.screen}; result = (cleartty_regex_scan){23u,42u};
    }
    after_each() {
        cleartty_screen_destroy(&resized); cleartty_terminal_destroy(&terminal);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("enumerates path line and column captures in reading order without a text-sized allocation") {
        check_equal(feed(&terminal,"a.c:12:3 b.h:7:9"),CLEARTTY_OK);
        size_t calls = memory.calls; uint64_t generation = terminal.screen.generation;
        check_equal(enumerate(&probe,"([^ :]+):([0-9]+):([0-9]+)",0u,3u,16u,65536u,&result),CLEARTTY_OK);
        check_equal(result.matches,(size_t)2u); check_equal(probe.calls,(size_t)2u);
        check_equal(probe.matches[0].capture_count,(size_t)3u);
        check_equal(probe.text[0][0],"a.c:12:3"); check_equal(probe.text[0][1],"a.c"); check_equal(probe.text[0][2],"12"); check_equal(probe.text[0][3],"3");
        check_equal(probe.text[1][0],"b.h:7:9"); check_equal(probe.text[1][1],"b.h");
        check_equal(probe.matches[1].captures[0].first.row,1u); check_equal(probe.matches[1].captures[0].first.col,1u);
        check_greater(memory.calls,calls); check_equal(terminal.screen.generation,generation);
    }
    for (unsigned mode=0u;mode<3u;++mode) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("releases every selected engine allocation and preserves failed outputs mode=%u capacity=%u",mode,capacity) {
        check_equal(feed(&terminal,"abc"),CLEARTTY_OK);
        uint32_t pattern[]={'(','a','b','c',')'};
        size_t count=23u,base=memory.calls,bytes=memory.used;
        cleartty_search_match match={.row=42u};
        cleartty_search_origin origin={0};
        cleartty_status status=mode==0u?cleartty_regex_pattern_validate(allocation_probe_allocator(&memory),pattern,5u,&count):
            mode==1u?cleartty_screen_find_regex(&terminal.screen,pattern,5u,origin,false,&match):
            cleartty_screen_regex_matches(&terminal.screen,pattern,5u,0u,0u,16u,65536u,collect_match,&probe,&result);
        check_equal(status,CLEARTTY_OK); size_t calls=memory.calls-base;
        check_greater(calls,(size_t)1u); check_equal(memory.used,bytes);
        uint64_t generation=terminal.screen.generation;
        for(size_t point=1u;point<=calls;++point) {
            memory.calls=base;memory.fail_at=base+point;
            memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
            probe.calls=0u;count=23u;match=(cleartty_search_match){.row=42u};result=(cleartty_regex_scan){23u,42u};
            status=mode==0u?cleartty_regex_pattern_validate(allocation_probe_allocator(&memory),pattern,5u,&count):
                mode==1u?cleartty_screen_find_regex(&terminal.screen,pattern,5u,origin,false,&match):
                cleartty_screen_regex_matches(&terminal.screen,pattern,5u,0u,0u,16u,65536u,collect_match,&probe,&result);
            check_equal(status,capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_equal(memory.calls,base+point);check_equal(memory.used,bytes);
            check_equal(count,(size_t)23u);check_equal(match.row,42u);
            check_equal(result.matches,(size_t)23u);check_equal(result.work_used,(size_t)42u);
            check_equal(terminal.screen.generation,generation);
        }
    }
    }
    }
    for(unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("charges the actual compilation and matcher peak short=%u",short_limit) {
        check_equal(feed(&terminal,"abc"),CLEARTTY_OK);size_t bytes=memory.used;memory.peak=bytes;
        check_equal(enumerate(&probe,"(abc)",0u,0u,16u,65536u,&result),CLEARTTY_OK);
        size_t peak=memory.peak;check_greater(peak,bytes);memory.limit=peak-short_limit;
        probe.calls=0u;result=(cleartty_regex_scan){23u,42u};
        check_equal(enumerate(&probe,"(abc)",0u,0u,16u,65536u,&result),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        check_equal(memory.used,bytes);
        if(short_limit!=0u)check_equal(result.matches,(size_t)23u);
    }
    }
    it("expands a middle visible row to its complete soft-linked line for anchors and offscreen groups") {
        check_equal(feed(&terminal,"BEGINabcdefghijEND"),CLEARTTY_OK);
        check_equal(enumerate(&probe,"^BEGIN([a-z]+)END$",1u,1u,16u,65536u,&result),CLEARTTY_OK);
        check_equal(result.matches,(size_t)1u); check_equal(probe.text[0][0],"BEGINabcdefghijEND"); check_equal(probe.text[0][1],"abcdefghij");
        check_equal(probe.matches[0].captures[0].first.row,0u); check_equal(probe.matches[0].captures[0].last.row,2u);
        check_equal(probe.matches[0].captures[1].first.col,5u); check_equal(probe.matches[0].captures[1].last.row,1u); check_equal(probe.matches[0].captures[1].last.col,6u);
    }
    it("does not emit offscreen sibling matches from an expanded logical line") {
        check_equal(feed(&terminal,"a.c:12:3 b.h:7:9"),CLEARTTY_OK);
        check_equal(enumerate(&probe,"([^ :]+):([0-9]+):([0-9]+)",1u,1u,16u,65536u,&result),CLEARTTY_OK);
        check_equal(result.matches,(size_t)1u); check_equal(probe.text[0][1],"b.h");
    }
    it("preserves hard line boundaries and leaves an empty result successful") {
        check_equal(feed(&terminal,"BEGINabc\r\ndefEND"),CLEARTTY_OK);
        check_equal(enumerate(&probe,"^BEGIN.*END$",0u,3u,0u,65536u,&result),CLEARTTY_OK);
        check_equal(result.matches,(size_t)0u); check_equal(probe.calls,(size_t)0u);
    }
    it("excludes wide-wrap padding while retaining complete CJK capture endpoints") {
        check_equal(feed(&terminal,"abcdefg\xe4\xb8\xad" "X"),CLEARTTY_OK);
        check_equal(enumerate(&probe,"g(\xe4\xb8\xad)X",0u,1u,16u,65536u,&result),CLEARTTY_OK);
        check_equal(probe.text[0][0],"g\xe4\xb8\xad" "X"); check_equal(probe.text[0][1],"\xe4\xb8\xad");
        check_equal(probe.matches[0].captures[1].first.col,0u); check_equal(probe.matches[0].captures[1].last.col,1u);
    }
    it("projects partial scalar and UTF16 matches onto complete graphemes without duplicate owners") {
        check_equal(feed(&terminal,"e\xcc\x81\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb" "Q"),CLEARTTY_OK);
        check_equal(enumerate(&probe,"(.)",0u,0u,16u,65536u,&result),CLEARTTY_OK);
        check_equal(result.matches,(size_t)3u);
        check_equal(probe.text[0][1],"e\xcc\x81"); check_equal(probe.text[1][1],"\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb"); check_equal(probe.text[2][1],"Q");
        check_equal(probe.matches[1].captures[0].first.col,1u); check_equal(probe.matches[1].captures[0].last.col,2u);
    }
    it("distinguishes optional and empty captures from participating whole-owner captures") {
        check_equal(feed(&terminal,"x 12"),CLEARTTY_OK);
        check_equal(enumerate(&probe,"(([a-z]+))|([0-9]+)",0u,0u,16u,65536u,&result),CLEARTTY_OK);
        check_equal(result.matches,(size_t)2u); check_true(probe.matches[0].captures[1].matched); check_true(probe.matches[0].captures[2].matched); check_false(probe.matches[0].captures[3].matched);
        check_false(probe.matches[1].captures[1].matched); check_true(probe.matches[1].captures[3].matched); check_equal(probe.text[1][3],"12");
        probe.calls = 0u;
        check_equal(enumerate(&probe,"()x",0u,0u,16u,65536u,&result),CLEARTTY_OK); check_equal(result.matches,(size_t)1u); check_false(probe.matches[0].captures[1].matched);
    }
    const char *empty_patterns[] = {"^","$","()","a*"};
    for (size_t i = 0u; i < 4u; ++i) {
    it("makes bounded whole-owner progress without emitting empty whole matches pattern%zu",i) {
        check_equal(feed(&terminal,"\xe4\xb8\xad" "bb"),CLEARTTY_OK);
        check_equal(enumerate(&probe,empty_patterns[i],0u,3u,0u,65536u,&result),CLEARTTY_OK);
        check_equal(result.matches,(size_t)0u); check_equal(probe.calls,(size_t)0u); check_less(result.work_used,(size_t)1024u);
    }
    }
    it("admits exact work and rejects work minus one without publishing a partial successful count") {
        check_equal(feed(&terminal,"abc ab"),CLEARTTY_OK);
        check_equal(enumerate(&probe,"(ab)",0u,3u,16u,65536u,&result),CLEARTTY_OK);
        size_t exact = result.work_used; check_greater(exact,(size_t)1u); probe.calls = 0u;
        check_equal(enumerate(&probe,"(ab)",0u,3u,16u,exact,&result),CLEARTTY_OK); check_equal(result.work_used,exact);
        probe.calls = 0u; result = (cleartty_regex_scan){23u,42u};
        check_equal(enumerate(&probe,"(ab)",0u,3u,16u,exact-1u,&result),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(result.matches,(size_t)23u); check_equal(result.work_used,(size_t)42u);
    }
    it("rejects result overflow instead of presenting a truncated successful list") {
        check_equal(feed(&terminal,"xxx"),CLEARTTY_OK);
        check_equal(enumerate(&probe,"x",0u,0u,2u,65536u,&result),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.calls,(size_t)2u); check_equal(result.matches,(size_t)23u);
        probe.calls = 0u;
        check_equal(enumerate(&probe,"x",0u,0u,0u,65536u,&result),CLEARTTY_CAPACITY_EXCEEDED); check_equal(probe.calls,(size_t)0u);
    }
    it("propagates the visitor's original failure without rolling back or repeating callbacks") {
        check_equal(feed(&terminal,"xxx"),CLEARTTY_OK); probe.fail_at = 2u; probe.failure = CLEARTTY_CLOSED;
        check_equal(enumerate(&probe,"x",0u,0u,16u,65536u,&result),CLEARTTY_CLOSED);
        check_equal(probe.calls,(size_t)2u); check_equal(result.matches,(size_t)23u); check_equal(result.work_used,(size_t)42u);
    }
    it("uses chronological retained rows and excludes the inactive primary bank") {
        check_equal(feed(&terminal,"H0\r\nH1\r\nH2\r\nH3\r\nH4\r\nH5"),CLEARTTY_OK);
        check_equal(enumerate(&probe,"(H[0-9])",0u,5u,16u,65536u,&result),CLEARTTY_OK); check_equal(result.matches,(size_t)6u);
        check_equal(probe.text[0][1],"H0"); check_equal(probe.text[5][1],"H5");
        check_equal(feed(&terminal,"\x1b[?1049halt"),CLEARTTY_OK); probe.calls = 0u;
        check_equal(enumerate(&probe,"H[0-9]",0u,3u,0u,65536u,&result),CLEARTTY_OK); check_equal(result.matches,(size_t)0u);
        check_equal(enumerate(&probe,"alt",0u,5u,16u,65536u,&result),CLEARTTY_INVALID_ARGUMENT);
    }
    it("reads an independent resized grapheme namespace after source destruction") {
        check_equal(feed(&terminal,"e\xcc\x81\xe4\xb8\xad" "X"),CLEARTTY_OK);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,4u,4u,6u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_reflowed(&terminal.screen,&resized),CLEARTTY_OK); cleartty_terminal_destroy(&terminal); probe.screen = &resized;
        check_equal(enumerate(&probe,"(.)",0u,3u,16u,65536u,&result),CLEARTTY_OK); check_equal(result.matches,(size_t)3u);
        check_equal(probe.text[0][1],"e\xcc\x81"); check_equal(probe.text[1][1],"\xe4\xb8\xad");
    }
    it("admits eight captures and preserves existing find support for larger group counts") {
        size_t groups = 23u;
        check_equal(validate("((((((((x))))))))",&groups),CLEARTTY_OK); check_equal(groups,(size_t)8u);
        check_equal(validate("(((((((((x)))))))))",&groups),CLEARTTY_CAPACITY_EXCEEDED); check_equal(groups,(size_t)8u);
        check_equal(feed(&terminal,"x"),CLEARTTY_OK);
        uint32_t pattern[CLEARTTY_SEARCH_MAX_CODEPOINTS]; size_t length;
        check_equal(decode_pattern("(((((((((x)))))))))",pattern,&length),CLEARTTY_OK);
        cleartty_search_match match; cleartty_search_origin origin = {0u,0u,false};
        check_equal(cleartty_screen_find_regex(&terminal.screen,pattern,length,origin,false,&match),CLEARTTY_OK); check_true(match.found);
    }
    const char *invalid_patterns[] = {"(","[", "(x)\\1", "x{~1}", "\\bword", "\\<word", "(.{64}){64}"};
    for (size_t i = 0u; i < sizeof(invalid_patterns)/sizeof(*invalid_patterns); ++i) {
    it("shares strict ERE and expansion admission without publishing outputs pattern%zu",i) {
        size_t groups = 23u;
        cleartty_status expected = i == 6u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA;
        check_equal(validate(invalid_patterns[i],&groups),expected); check_equal(groups,(size_t)23u);
        check_equal(enumerate(&probe,invalid_patterns[i],0u,3u,16u,65536u,&result),expected); check_equal(probe.calls,(size_t)0u); check_equal(result.matches,(size_t)23u);
    }
    }
    it("propagates malformed row and glyph data found by lookahead before emitting the match") {
        check_equal(feed(&terminal,"abc"),CLEARTTY_OK); terminal.screen.cells[2].width = 3u;
        check_equal(enumerate(&probe,"a.*",0u,0u,16u,65536u,&result),CLEARTTY_INVALID_DATA); check_equal(probe.calls,(size_t)0u);
        terminal.screen.cells[2].width = 1u; terminal.screen.cells[2].codepoint = UINT32_MAX;
        check_equal(enumerate(&probe,"a.*",0u,0u,16u,65536u,&result),CLEARTTY_INVALID_DATA);
        terminal.screen.row_states[0].used = 9u;
        check_equal(enumerate(&probe,"a",0u,0u,16u,65536u,&result),CLEARTTY_INVALID_DATA);
        check_equal(result.matches,(size_t)23u);
    }
    it("validates pointer scope geometry work and Unicode domains before callbacks") {
        uint32_t pattern[] = {'x'};
        check_equal(cleartty_screen_regex_matches(NULL,pattern,1u,0u,0u,1u,1u,collect_match,&probe,&result),CLEARTTY_INVALID_ARGUMENT);
        check_equal(enumerate(&probe,"x",2u,1u,16u,65536u,&result),CLEARTTY_INVALID_ARGUMENT);
        check_equal(enumerate(&probe,"x",0u,4u,16u,65536u,&result),CLEARTTY_INVALID_ARGUMENT);
        check_equal(enumerate(&probe,"x",0u,3u,257u,65536u,&result),CLEARTTY_INVALID_ARGUMENT);
        check_equal(enumerate(&probe,"x",0u,3u,16u,0u,&result),CLEARTTY_INVALID_ARGUMENT);
        check_equal(enumerate(&probe,"x",0u,3u,16u,(size_t)CLEARTTY_REGEX_MAX_WORK+1u,&result),CLEARTTY_INVALID_ARGUMENT);
        size_t groups = 23u; pattern[0] = 0xd800u;
        check_equal(cleartty_regex_pattern_validate(cleartty_heap_allocator(),pattern,1u,&groups),CLEARTTY_INVALID_DATA); check_equal(groups,(size_t)23u);
        check_equal(cleartty_regex_pattern_validate(cleartty_heap_allocator(),NULL,1u,&groups),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_regex_pattern_validate(cleartty_heap_allocator(),pattern,0u,&groups),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_regex_pattern_validate(cleartty_heap_allocator(),pattern,1u,NULL),CLEARTTY_INVALID_ARGUMENT);
        terminal.screen.history_count = 7u;
        check_equal(enumerate(&probe,"x",0u,3u,16u,65536u,&result),CLEARTTY_INVALID_STATE);
        terminal.screen.history_count = 0u;
        check_equal(probe.calls,(size_t)0u); check_equal(result.matches,(size_t)23u);
    }
}
