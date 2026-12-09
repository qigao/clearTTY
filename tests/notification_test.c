#include <cleartty/terminal.h>
#include <tinytest.h>
#include "allocation_fixture.h"
#include <string.h>

typedef struct notification_probe {
    cleartty_vt_parser *parser;
    cleartty_notification last;
    unsigned calls;
    cleartty_status status,binding_status;
} notification_probe;
static cleartty_status notice_sink(void *context,const cleartty_notification *value) {
    notification_probe *probe=context; ++probe->calls; probe->last=*value;
    cleartty_notification_policy disabled={0};
    probe->binding_status=cleartty_vt_parser_set_notification(probe->parser,disabled,NULL,NULL);
    return probe->status;
}
static cleartty_status notice_feed(cleartty_terminal *terminal,const char *text) {
    return cleartty_terminal_feed(terminal,(const uint8_t *)text,strlen(text));
}
suite("bounded desktop notification protocols") {
    static cleartty_terminal terminal;
    static notification_probe probe;
    static allocation_probe memory;
    static cleartty_notification_policy policy;
    static cleartty_notification value,before;
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; terminal=(cleartty_terminal){0};
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&memory),&terminal,3u,16u,4u),CLEARTTY_OK);
        probe=(notification_probe){.parser=&terminal.parser};
        policy=(cleartty_notification_policy){.desktop=true,.command_finished=CLEARTTY_NOTIFICATION_ALWAYS,.command_min_duration_ms=100u};
        memset(&value,0x2a,sizeof(value)); before=value;
    }
    after_each() {
        cleartty_terminal_destroy(&terminal); check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
    }
    it("copies OSC9 and777 Unicode semicolons and empty captions without retaining input") {
        char text[]="777;notify;\xe4\xb8\xad\xf0\x9f\x98\x80;hello;world";
        check_equal(cleartty_notification_decode(vstr_from_cstr(text),&value),CLEARTTY_OK);
        memset(text,'x',sizeof(text)-1u);
        check_equal(value.title,"\xe4\xb8\xad\xf0\x9f\x98\x80"); check_equal(value.body,"hello;world"); check_true(cleartty_notification_valid(&value));
        check_equal(cleartty_notification_decode(vstr_from_cstr("9;Build complete"),&value),CLEARTTY_OK);
        check_equal(value.title,"ClearTTY"); check_equal(value.body,"Build complete");
        check_equal(cleartty_notification_decode(vstr_from_cstr("777;notify;;body"),&value),CLEARTTY_OK); check_equal(value.title_length,0u);
    }
    it("rejects malformed reserved and unsafe records atomically") {
        const char *bad[]={"","9;","9;4","9;4;1;50","9;1;10","9;10","777;notify;title","777;notify;title;","777;bad;t;b",
            "777;notify;;","9;bad\nbody","9;\xc2\x85","9;\xff","9;\xed\xa0\x80","9;\xf0\x80\x80\x80","9;\x7f"};
        for (size_t i=0u;i<sizeof(bad)/sizeof(*bad);++i) {
            check_equal(cleartty_notification_decode(vstr_from_cstr(bad[i]),&value),CLEARTTY_INVALID_DATA);
            check_equal(memcmp(&value,&before,sizeof(value)),0);
        }
        vstr invalid={.data=NULL,.len=1u};
        check_equal(cleartty_notification_decode(invalid,&value),CLEARTTY_INVALID_ARGUMENT);
        static const char nul[]="9;a\0b"; vstr embedded=vstr_from_buf(nul,sizeof(nul)-1u);
        check_equal(cleartty_notification_decode(embedded,&value),CLEARTTY_INVALID_DATA);
    }
    it("enforces native UTF16 and UTF8 bounds without clipping emoji or Chinese") {
        char text[1100]; static const char prefix[]="777;notify;";
        memcpy(text,prefix,sizeof(prefix)-1u); size_t length=sizeof(prefix)-1u;
        for (unsigned i=0u;i<31u;++i) { memcpy(text+length,"\xf0\x9f\x98\x80",4u); length+=4u; }
        text[length++]='x'; text[length++]=';';
        for (unsigned i=0u;i<255u;++i) { memcpy(text+length,"\xe4\xb8\xad",3u); length+=3u; }
        vstr exact=vstr_from_buf(text,length);
        check_equal(cleartty_notification_decode(exact,&value),CLEARTTY_OK); check_equal(value.title_length,125u); check_equal(value.body_length,765u);
        text[length++]='x'; exact=vstr_from_buf(text,length);
        check_equal(cleartty_notification_decode(exact,&value),CLEARTTY_INVALID_DATA); check_equal(value.body_length,765u);
        memcpy(text,prefix,sizeof(prefix)-1u); length=sizeof(prefix)-1u;
        for (unsigned i=0u;i<32u;++i) { memcpy(text+length,"\xf0\x9f\x98\x80",4u); length+=4u; }
        memcpy(text+length,";body",5u); length+=5u; exact=vstr_from_buf(text,length);
        check_equal(cleartty_notification_decode(exact,&value),CLEARTTY_INVALID_DATA);
    }
    it("consumes denied notifications and dispatches bytewise BEL and ST only after complete validation") {
        check_equal(notice_feed(&terminal,"\x1b]9;disabled\x07"),CLEARTTY_OK); check_equal(probe.calls,0u);
        check_equal(cleartty_vt_parser_set_notification(&terminal.parser,policy,&probe,notice_sink),CLEARTTY_OK);
        const char *texts[]={"\x1b]9;one\x07","\x1b]777;notify;title;two\x1b\\"};
        for (size_t i=0u;i<2u;++i) {
            for (size_t j=0u;j<strlen(texts[i]);++j) check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)texts[i]+j,1u),CLEARTTY_OK);
            check_equal(probe.calls,(unsigned)i+1u); check_equal(probe.binding_status,CLEARTTY_INVALID_STATE);
        }
        check_equal(probe.last.body,"two");
        check_equal(notice_feed(&terminal,"\x1b]9;bad\x18\x1b]777;notify;t;\xff\x07\x1b]9;4;1;50\x07"),CLEARTTY_OK);
        check_equal(probe.calls,2u); check_equal(terminal.screen.progress.percent,50u);
    }
    it("emits one duration-filtered command completion without restarting repeated C") {
        check_equal(cleartty_vt_parser_set_notification(&terminal.parser,policy,&probe,notice_sink),CLEARTTY_OK);
        uint32_t delay;
        check_equal(cleartty_terminal_advance_time(&terminal,10u,&delay),CLEARTTY_OK);
        check_equal(notice_feed(&terminal,"\x1b]133;C\x07"),CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal,90u,&delay),CLEARTTY_OK);
        check_equal(notice_feed(&terminal,"\x1b]133;C\x07\x1b]133;D;bad\x07"),CLEARTTY_OK); check_equal(probe.calls,0u);
        check_equal(cleartty_terminal_advance_time(&terminal,110u,&delay),CLEARTTY_OK);
        check_equal(notice_feed(&terminal,"\x1b]133;D;-7\x07\x1b]133;D;0\x07"),CLEARTTY_OK);
        check_equal(probe.calls,1u); check_equal(probe.last.duration_ms,UINT64_C(100)); check_equal(probe.last.exit_status,INT64_C(-7));
        check_true(probe.last.exit_known); check_equal(probe.last.kind,CLEARTTY_NOTIFICATION_COMMAND);
        check_contains(probe.last.body,"-7"); check_true(cleartty_notification_valid(&probe.last));
        check_equal(notice_feed(&terminal,"\x1b]133;C\x07\x1b]133;D;0\x07"),CLEARTTY_OK); check_equal(probe.calls,1u);
    }
    it("cancels incomplete commands at A RIS and parser reset while preserving the binding") {
        policy.command_min_duration_ms=0u;
        check_equal(cleartty_vt_parser_set_notification(&terminal.parser,policy,&probe,notice_sink),CLEARTTY_OK);
        check_equal(notice_feed(&terminal,"\x1b]133;C\x07\x1b]133;A\x07\x1b]133;D;0\x07"),CLEARTTY_OK); check_equal(probe.calls,0u);
        check_equal(notice_feed(&terminal,"\x1b]133;C\x07\x1b" "c\x1b]133;D;0\x07"),CLEARTTY_OK); check_equal(probe.calls,0u);
        check_equal(notice_feed(&terminal,"\x1b]133;C\x07"),CLEARTTY_OK); cleartty_vt_parser_reset(&terminal.parser);
        check_equal(notice_feed(&terminal,"\x1b]133;D;0\x07\x1b]9;retained\x07"),CLEARTTY_OK);
        check_equal(probe.calls,1u); check_equal(probe.last.body,"retained");
    }
    const cleartty_status errors[]={CLEARTTY_INVALID_DATA,CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED,CLEARTTY_CALLBACK_ERROR};
    for (size_t e=0u;e<sizeof(errors)/sizeof(*errors);++e) {
    it("propagates sink errors distinctly from malformed protocol and never retries status=%d",errors[e]) {
        policy.command_min_duration_ms=0u;
        check_equal(cleartty_vt_parser_set_notification(&terminal.parser,policy,&probe,notice_sink),CLEARTTY_OK);
        probe.status=errors[e];
        check_equal(notice_feed(&terminal,"\x1b]9;accepted\x07"),errors[e]); check_equal(probe.calls,1u);
        check_equal(notice_feed(&terminal,"\x1b]133;C\x07\x1b]133;D;0\x07"),errors[e]); check_equal(probe.calls,2u);
        check_equal(notice_feed(&terminal,"\x1b]133;D;0\x07\x1b]777;notify;t;\xff\x07"),CLEARTTY_OK); check_equal(probe.calls,2u);
    }
    }
    it("preserves per-bank command starts across resize and propagates sink errors exactly once") {
        policy.command_min_duration_ms=0u; policy.command_finished=CLEARTTY_NOTIFICATION_UNFOCUSED;
        check_equal(cleartty_vt_parser_set_notification(&terminal.parser,policy,&probe,notice_sink),CLEARTTY_OK);
        uint32_t delay; check_equal(cleartty_terminal_advance_time(&terminal,100u,&delay),CLEARTTY_OK);
        check_equal(notice_feed(&terminal,"\x1b]133;C\x07\x1b[?1049h"),CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal,200u,&delay),CLEARTTY_OK);
        check_equal(notice_feed(&terminal,"\x1b]133;C\x07"),CLEARTTY_OK);
        cleartty_screen resized={0};
        check_equal(cleartty_screen_init_with_history(allocation_probe_allocator(&memory),&resized,4u,20u,4u),CLEARTTY_OK);
        cleartty_status copied=cleartty_screen_copy_reflowed(&terminal.screen,&resized);
        if (copied==CLEARTTY_OK) { cleartty_screen old=terminal.screen; terminal.screen=resized; resized=(cleartty_screen){0}; cleartty_screen_destroy(&old); }
        cleartty_screen_destroy(&resized); check_equal(copied,CLEARTTY_OK);
        check_equal(cleartty_terminal_advance_time(&terminal,300u,&delay),CLEARTTY_OK);
        check_equal(notice_feed(&terminal,"\x1b]133;D\x07"),CLEARTTY_OK);
        check_equal(probe.last.duration_ms,UINT64_C(100)); check_false(probe.last.exit_known); check_true(probe.last.unfocused_only);
        check_equal(notice_feed(&terminal,"\x1b[?1049l"),CLEARTTY_OK); probe.status=CLEARTTY_CALLBACK_ERROR;
        check_equal(notice_feed(&terminal,"\x1b]133;D;0\x07"),CLEARTTY_CALLBACK_ERROR);
        check_equal(probe.last.duration_ms,UINT64_C(200)); check_equal(probe.calls,2u);
        probe.status=CLEARTTY_OK; check_equal(notice_feed(&terminal,"\x1b]133;D;0\x07"),CLEARTTY_OK); check_equal(probe.calls,2u);
    }
}
