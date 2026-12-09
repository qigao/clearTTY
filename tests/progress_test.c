#include <cleartty/vt_parser.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include "allocation_fixture.h"
#include <string.h>

suite("OSC9;4 progress ownership") {
    static cleartty_screen screen, resized;
    static cleartty_vt_parser parser;
    static allocation_probe memory;
    before_each() {
        memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        screen = resized = (cleartty_screen){0};
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&screen,3u,12u,4u),CLEARTTY_OK);
        check_equal(cleartty_vt_parser_init(&parser,&screen),CLEARTTY_OK);
    }
    after_each() {
        cleartty_screen_destroy(&resized); cleartty_screen_destroy(&screen);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("decodes all wire states and boundary percentages without allocation") {
        size_t calls = memory.calls;
        const char *valid[] = {"0","0;100","1;0","1;100","2;42","3","3;99","4;001"};
        const unsigned states[] = {0u,0u,1u,1u,2u,3u,3u,4u}, values[] = {0u,0u,0u,100u,42u,0u,0u,1u};
        for (size_t i=0u; i<sizeof(valid)/sizeof(*valid); ++i) {
            cleartty_progress progress;
            check_equal(cleartty_progress_parse(vstr_from_cstr(valid[i]),&progress),CLEARTTY_OK);
            check_equal((unsigned)progress.state,states[i]); check_equal(progress.percent,values[i]);
            check_true(cleartty_progress_valid(&progress));
        }
        check_equal(memory.calls,calls);
    }
    it("rejects whole malformed commands without changing the previous value") {
        const char *bad[] = {"","5","-1;10","01;10","1","2","4","1;","1;-1","1;+1","1;101","1;99999999999999",
            "1;1;2","1; 1","1;1 ","1;1.0","0;bad","3;101","3;","x;10","1;0000"};
        for (size_t i=0u; i<sizeof(bad)/sizeof(*bad); ++i) {
            cleartty_progress value = {.state=CLEARTTY_PROGRESS_ERROR,.percent=71u};
            check_equal(cleartty_progress_parse(vstr_from_cstr(bad[i]),&value),CLEARTTY_INVALID_DATA);
            check_equal(value.state,CLEARTTY_PROGRESS_ERROR); check_equal(value.percent,71u);
        }
        cleartty_progress value = {0};
        vstr invalid = {.data=NULL,.len=1u};
        check_equal(cleartty_progress_parse(invalid,&value),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_progress_parse(vstr_from_cstr("0"),NULL),CLEARTTY_INVALID_ARGUMENT);
    }
    it("dispatches BEL and ST across every byte boundary and rejects cancel and overflow") {
        const char *commands[] = {"\x1b]9;4;1;27\x07","\x1b]9;4;2;63\x1b\\","\x1b]9;4;3\x07","\x1b]9;4;4;100\x07","\x1b]9;4;0\x07"};
        const unsigned states[] = {1u,2u,3u,4u,0u},values[] = {27u,63u,0u,100u,0u};
        for (size_t i=0u; i<sizeof(commands)/sizeof(*commands); ++i) {
            for (size_t j=0u; j<strlen(commands[i]); ++j)
                check_equal(cleartty_vt_parser_feed(&parser,(const uint8_t *)commands[i]+j,1u),CLEARTTY_OK);
            check_equal((unsigned)screen.progress.state,states[i]); check_equal(screen.progress.percent,values[i]);
        }
        screen.progress = (cleartty_progress){.state=CLEARTTY_PROGRESS_NORMAL,.percent=19u};
        static const uint8_t invalid[] = "\x1b]9;4;2;bad\x07\x1b]9;4;4;10\x18\x1b]9;4;1;5;2\x07";
        check_equal(cleartty_vt_parser_feed(&parser,invalid,sizeof(invalid)-1u),CLEARTTY_OK);
        check_equal(screen.progress.state,CLEARTTY_PROGRESS_NORMAL); check_equal(screen.progress.percent,19u);
        static const uint8_t begin[] = "\x1b]9;4;1;";
        check_equal(cleartty_vt_parser_feed(&parser,begin,sizeof(begin)-1u),CLEARTTY_OK);
        static uint8_t oversized[CLEARTTY_VT_MAX_OSC_BYTES+1u];
        memset(oversized,'9',sizeof(oversized));
        check_equal(cleartty_vt_parser_feed(&parser,oversized,sizeof(oversized)),CLEARTTY_OK);
        check_equal(cleartty_vt_parser_feed(&parser,(const uint8_t *)"\x07",1u),CLEARTTY_OK);
        check_equal(screen.progress.percent,19u);
    }
    it("retains Session state through bank switches soft reset and resize and clears on RIS") {
        screen.progress = (cleartty_progress){.state=CLEARTTY_PROGRESS_PAUSED,.percent=82u};
        cleartty_screen_buffer_mode(&screen,1049u,true); cleartty_screen_soft_reset(&screen);
        check_equal(screen.progress.state,CLEARTTY_PROGRESS_PAUSED);
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,4u,15u,4u),CLEARTTY_OK);
        check_equal(cleartty_screen_copy_resized(&screen,&resized),CLEARTTY_OK);
        check_equal(resized.progress.state,CLEARTTY_PROGRESS_PAUSED); check_equal(resized.progress.percent,82u);
        cleartty_screen_buffer_mode(&screen,1049u,false); check_equal(screen.progress.percent,82u);
        cleartty_screen_reset(&screen); check_equal(screen.progress.state,CLEARTTY_PROGRESS_HIDDEN); check_equal(screen.progress.percent,0u);
        check_equal(resized.progress.percent,82u);
    }
}
