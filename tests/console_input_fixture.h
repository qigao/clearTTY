#ifndef CLEARTTY_CONSOLE_INPUT_FIXTURE_H
#define CLEARTTY_CONSOLE_INPUT_FIXTURE_H

/* Own test pseudoconsole only. This producer bypasses ClearTTY's input pipe,
 * formatter, GUI and queue, isolating the system console host's API conversion.
 * No retry or alternate input API after error. CP_UTF8 is selected only in
 * this child's own pseudoconsole; the parent console is not changed. */
static bool console_input_prime(HANDLE input) {
    static const wchar_t value[]={0x4e2d,0xd83d,0xde00,L'Z'};
    INPUT_RECORD records[4]={0}; DWORD written=0u;
    for (size_t i=0u;i<4u;++i) {
        records[i].EventType=KEY_EVENT;
        records[i].Event.KeyEvent.bKeyDown=TRUE;
        records[i].Event.KeyEvent.wRepeatCount=1u;
        records[i].Event.KeyEvent.uChar.UnicodeChar=value[i];
    }
    return WriteConsoleInputW(input,records,4u,&written)!=0 && written==4u;
}
static bool console_input_report(HANDLE output,const unsigned char *bytes,DWORD count) {
    static const char prefix[]="\r\nunicode-byte-result:";
    static const char done[]="\r\nunicode-api-complete";
    static const char digits[]="0123456789abcdef";
    char encoded[128]; DWORD written;
    if (count>64u) return false;
    for (DWORD i=0u;i<count;++i) {
        encoded[i*2u]=digits[bytes[i]>>4u]; encoded[i*2u+1u]=digits[bytes[i]&15u];
    }
    return WriteFile(output,prefix,sizeof(prefix)-1u,&written,NULL)!=0 && written==sizeof(prefix)-1u &&
        WriteFile(output,encoded,count*2u,&written,NULL)!=0 && written==count*2u &&
        WriteFile(output,done,sizeof(done)-1u,&written,NULL)!=0 && written==sizeof(done)-1u;
}
static int console_input_characterize(HANDLE input,HANDLE output,bool local) {
    static const wchar_t expected[]={0x4e2d,0xd83d,0xde00,L'Z'};
    static const char ready[]="\r\nunicode-api-ready";
    static const char wide_ok[]="\r\nunicode-wide-ok";
    DWORD mode,written;
    if (!SetConsoleCP(CP_UTF8) || !SetConsoleOutputCP(CP_UTF8)) return 209;
    if (!GetConsoleMode(output,&mode) || !SetConsoleMode(output,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 210;
    if (!GetConsoleMode(input,&mode) || !SetConsoleMode(input,
        (mode|ENABLE_VIRTUAL_TERMINAL_INPUT)&~(DWORD)(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT))) return 211;
    if (!WriteFile(output,ready,sizeof(ready)-1u,&written,NULL) || written!=sizeof(ready)-1u) return 212;
    /* Both branches use the same receiver contract and explicit handshakes.
     * The local branch injects all target records inside this child; only the
     * ASCII handshake travels through ClearTTY. */
    if (!input_equals_wide(input,L"a",1u)) return 213;
    if (local && !console_input_prime(input)) return 214;
    if (!input_equals_wide(input,expected,4u)) return 215;
    if (!WriteFile(output,wide_ok,sizeof(wide_ok)-1u,&written,NULL) || written!=sizeof(wide_ok)-1u) return 216;
    if (!input_equals_wide(input,L"b",1u)) return 217;
    if (local && !console_input_prime(input)) return 218;
    unsigned char bytes[64]; DWORD used=0u;
    for (;;) {
        DWORD count=0u;
        if (used==sizeof(bytes)) return 219;
        if (!ReadFile(input,bytes+used,(DWORD)sizeof(bytes)-used,&count,NULL) || count==0u) return 220;
        used+=count;
        unsigned char *end=memchr(bytes,'Z',used);
        if (end!=NULL) {
            if (end!=bytes+used-1u) return 221;
            break;
        }
    }
    return console_input_report(output,bytes,used)?0:222;
}
#endif
