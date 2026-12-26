#include <cleartty/vt_parser.h>
#include <tinytest.h>
#include "allocation_fixture.h"
#include <string.h>

suite("OSC7 directory ownership") {
    static cleartty_screen screen, resized;
    static cleartty_vt_parser parser;
    static allocation_probe memory;
    static cleartty_shell_directory value, before;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX,.failure = STL_OUT_OF_MEMORY};
        screen = resized = (cleartty_screen){0};
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&screen,3u,12u,4u),CLEARTTY_OK);
        check_equal(cleartty_vt_parser_init(&parser,&screen),CLEARTTY_OK);
        memset(&value,0x2a,sizeof(value)); before = value;
    }
    after_each() {
        cleartty_screen_destroy(&resized); cleartty_screen_destroy(&screen);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("decodes Unicode spaces and literal percent once without retaining the URI") {
        char uri[] = "file://LOCALHOST/C:/a%20b/%E4%B8%AD/%25";
        check_equal(cleartty_shell_directory_parse(vstr_from_cstr(uri),&value),CLEARTTY_OK);
        memset(uri,'x',sizeof(uri)-1u);
        check_equal(value.host,"LOCALHOST"); check_equal(value.path,"/C:/a b/\xe4\xb8\xad/%");
        check_true(cleartty_shell_directory_valid(&value));
    }
    const char *valid[] = {"file:/home/user","file:///C:/work","FiLe://remote.example/home/user","file://[::1]/tmp"};
    for (size_t i = 0u; i < sizeof(valid)/sizeof(*valid); ++i) {
    it("retains supported absolute file URI variant=%zu",i) {
        check_equal(cleartty_shell_directory_parse(vstr_from_cstr(valid[i]),&value),CLEARTTY_OK);
        check_true(cleartty_shell_directory_valid(&value)); check_greater(value.path_length,(uint16_t)0u);
    }
    }
    const char *bad[] = {"https://local/a","file:relative","file://host","file://u@host/a",
        "file://host:12/a","file:///a?","file:///a#","file:///raw space","file:///raw\\path",
        "file:///a%","file:///a%2","file:///a%zz","file:///a%00b","file:///a%0ab","file:///a%c2%85",
        "file:///a%ff","file:///a%ed%a0%80","file:///a%2fb","file:///a%5cb","file:///a\0b",
        "file://bad host/a","file://host?/a","file:///\xe4\xb8\xad"};
    for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
    it("rejects malformed and unsafe URI atomically variant=%zu",i) {
        size_t length = i == 19u ? 11u : strlen(bad[i]);
        check_equal(cleartty_shell_directory_parse(vstr_from_buf(bad[i],length),&value),CLEARTTY_INVALID_DATA);
        check_equal(memcmp(&value,&before,sizeof(value)),0);
    }
    }
    it("admits exactly4096 path bytes and rejects the next byte without clipping") {
        char uri[CLEARTTY_SHELL_PATH_MAX_BYTES+8u];
        memcpy(uri,"file:/",6u); memset(uri+6u,'a',CLEARTTY_SHELL_PATH_MAX_BYTES);
        check_equal(cleartty_shell_directory_parse(vstr_from_buf(uri,CLEARTTY_SHELL_PATH_MAX_BYTES+5u),&value),CLEARTTY_OK);
        check_equal(value.path_length,(uint16_t)CLEARTTY_SHELL_PATH_MAX_BYTES); before = value;
        check_equal(cleartty_shell_directory_parse(vstr_from_buf(uri,CLEARTTY_SHELL_PATH_MAX_BYTES+6u),&value),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memcmp(&value,&before,sizeof(value)),0);
    }
    it("admits the exact authority bound and rejects one more byte") {
        char uri[CLEARTTY_SHELL_HOST_MAX_BYTES+10u];
        memcpy(uri,"file://",7u); memset(uri+7u,'a',CLEARTTY_SHELL_HOST_MAX_BYTES+1u);
        memcpy(uri+7u+CLEARTTY_SHELL_HOST_MAX_BYTES,"/x",2u);
        check_equal(cleartty_shell_directory_parse(vstr_from_buf(uri,CLEARTTY_SHELL_HOST_MAX_BYTES+9u),&value),CLEARTTY_OK);
        check_equal(value.host_length,(uint16_t)CLEARTTY_SHELL_HOST_MAX_BYTES); before = value;
        uri[7u+CLEARTTY_SHELL_HOST_MAX_BYTES] = 'a'; uri[8u+CLEARTTY_SHELL_HOST_MAX_BYTES] = '/'; uri[9u+CLEARTTY_SHELL_HOST_MAX_BYTES] = 'x';
        check_equal(cleartty_shell_directory_parse(vstr_from_buf(uri,sizeof(uri)),&value),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memcmp(&value,&before,sizeof(value)),0);
    }
    it("decodes a full percent-encoded path beyond UriParser's1024-byte carrier") {
        char uri[3u*CLEARTTY_SHELL_PATH_MAX_BYTES+6u];
        memcpy(uri,"file:/",6u);
        for (size_t i = 0u; i < CLEARTTY_SHELL_PATH_MAX_BYTES-1u; ++i) memcpy(uri+6u+3u*i,"%61",3u);
        check_equal(cleartty_shell_directory_parse(vstr_from_buf(uri,6u+3u*(CLEARTTY_SHELL_PATH_MAX_BYTES-1u)),&value),CLEARTTY_OK);
        check_equal(value.path_length,(uint16_t)CLEARTTY_SHELL_PATH_MAX_BYTES);
        check_equal(value.path[CLEARTTY_SHELL_PATH_MAX_BYTES-1u],'a'); check_true(cleartty_shell_directory_valid(&value));
    }
    it("shares the latest directory between OSC 7 and native Windows prompt reports") {
        const char reports[] = "\x1b]7;file://remote/tmp\x07\x1b]9;9;\"D:\\my work\\%20\"\x1b\\";
        for (size_t i = 0; i < sizeof(reports)-1; ++i)
            check_equal(cleartty_vt_parser_feed(&parser,(const uint8_t *)reports+i,1),CLEARTTY_OK);
        check_equal(screen.shell_directory.host,"");
        check_equal(screen.shell_directory.path,"/D:/my work/%20");
        const char bad[] = "\x1b]9;9;C:relative\x07\x1b]9;9;\\\\remote\\share\x07";
        check_equal(cleartty_vt_parser_feed(&parser,(const uint8_t *)bad,sizeof(bad)-1),CLEARTTY_OK);
        check_equal(screen.shell_directory.path,"/D:/my work/%20");
        const char local[] = "\x1b]7;file:///home/project\x07";
        check_equal(cleartty_vt_parser_feed(&parser,(const uint8_t *)local,sizeof(local)-1),CLEARTTY_OK);
        check_equal(screen.shell_directory.path,"/home/project");
    }
    it("consumes chunked BEL and ST reports without output allocations or grid damage") {
        const char *reports[] = {"\x1b]7;file:///C:/work%20tree\x07","\x1b]7;file://remote/home/u\x1b\\"};
        size_t used = memory.used; uint64_t generation = screen.generation;
        for (size_t i = 0u; i < sizeof(reports)/sizeof(*reports); ++i)
            for (size_t j = 0u; j < strlen(reports[i]); ++j)
                check_equal(cleartty_vt_parser_feed(&parser,(const uint8_t *)reports[i]+j,1u),CLEARTTY_OK);
        check_equal(screen.shell_directory.host,"remote"); check_equal(screen.shell_directory.path,"/home/u");
        check_equal(memory.used,used); check_equal(screen.generation,generation);
        before = screen.shell_directory;
        const uint8_t invalid[] = "\x1b]7;file:///bad%00path\x1b\\";
        check_equal(cleartty_vt_parser_feed(&parser,invalid,sizeof(invalid)-1u),CLEARTTY_OK);
        check_equal(memcmp(&screen.shell_directory,&before,sizeof(before)),0);
    }
    it("preserves reports across banks soft reset parser reset and resize but clears on RIS") {
        const uint8_t report[] = "\x1b]7;file:///C:/work\x07";
        check_equal(cleartty_vt_parser_feed(&parser,report,sizeof(report)-1u),CLEARTTY_OK); before = screen.shell_directory;
        const uint8_t modes[] = "\x1b[?1049h\x1b[!p\x1b[?1049l";
        check_equal(cleartty_vt_parser_feed(&parser,modes,sizeof(modes)-1u),CLEARTTY_OK);
        cleartty_vt_parser_reset(&parser);
        check_equal(memcmp(&screen.shell_directory,&before,sizeof(before)),0);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,4u,8u,4u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&screen,&resized),CLEARTTY_OK);
        check_equal(memcmp(&resized.shell_directory,&before,sizeof(before)),0);
        check_equal(cleartty_vt_parser_feed(&parser,(const uint8_t *)"\x1b" "c",2u),CLEARTTY_OK);
        check_equal(screen.shell_directory.path_length,(uint16_t)0u);
    }
    it("clears only on an explicit empty report and validates output pointers") {
        check_equal(cleartty_shell_directory_parse(vstr_from_cstr(""),&value),CLEARTTY_OK);
        check_true(cleartty_shell_directory_valid(&value)); check_equal(value.path_length,(uint16_t)0u);
        vstr invalid = {.len = 1u};
        check_equal(cleartty_shell_directory_parse(invalid,&value),CLEARTTY_INVALID_ARGUMENT);
        vstr oversized = {.data = "x",.len = SIZE_MAX};
        before = value;
        check_equal(cleartty_shell_directory_parse(oversized,&value),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memcmp(&value,&before,sizeof(value)),0);
        check_equal(cleartty_shell_directory_parse(vstr_from_cstr(""),NULL),CLEARTTY_INVALID_ARGUMENT);
        check_false(cleartty_shell_directory_valid(NULL));
        value.path_length = CLEARTTY_SHELL_PATH_MAX_BYTES+1u; check_false(cleartty_shell_directory_valid(&value));
    }
}
