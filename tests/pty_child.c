#include <windows.h>
#include <string.h>
#include <stdbool.h>
#include <shellapi.h>
#include <wchar.h>
#include "hint_command_fixture.h"

static const DWORD TEST_HANDLED_EXCEPTION = 0xe0424242u;

static LONG CALLBACK handle_test_exception(EXCEPTION_POINTERS *exception) {
    return exception->ExceptionRecord->ExceptionCode == TEST_HANDLED_EXCEPTION ?
        EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

/* Test protocol consumes exact bytes, independent of ConPTY read chunking. */
static bool input_equals_mode(HANDLE input, const char *expected, size_t length, bool diagnostics) {
    size_t offset = 0u;
    while (offset < length) {
        char buffer[128];
        size_t remaining = length - offset;
        DWORD count;
        DWORD capacity = (DWORD)(remaining < sizeof(buffer) ? remaining : sizeof(buffer));
        if (!ReadFile(input, buffer, capacity, &count, NULL) || count == 0u) return false;
        if (memcmp(buffer, expected + offset, count) != 0) {
            DWORD written;
            static const char digits[] = "0123456789abcdef";
            char diagnostic[384];
            DWORD index;
            (void)WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "\r\ninput-mismatch", 16u, &written, NULL);
            if (!diagnostics) return false; /* Clipboard query bytes never enter diagnostics. */
            for (index = 0u; index < count; ++index) {
                unsigned value = (unsigned char)buffer[index];
                diagnostic[index * 3u] = digits[value >> 4u];
                diagnostic[index * 3u + 1u] = digits[value & 15u];
                diagnostic[index * 3u + 2u] = ' ';
            }
            (void)WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "\r\n", 2u, &written, NULL);
            (void)WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), diagnostic, count * 3u, &written, NULL);
            return false;
        }
        offset += count;
    }
    return true;
}
static bool input_equals(HANDLE input, const char *expected, size_t length) {
    return input_equals_mode(input,expected,length,true);
}
/* The native console's Unicode contract preserves UTF16 surrogate pairs.
 * Legacy ReadFile code-page conversion can expose each surrogate separately;
 * this fixture deliberately admits only ReadConsoleW, never retries another API. */
static bool input_equals_wide(HANDLE input,const wchar_t *expected,size_t length) {
    size_t offset=0u;
    while (offset<length) {
        wchar_t buffer[64]; DWORD count=0u;
        size_t remaining=length-offset;
        DWORD capacity=(DWORD)(remaining<64u?remaining:64u);
        if (!ReadConsoleW(input,buffer,capacity,&count,NULL) || count==0u) return false;
        if (memcmp(buffer,expected+offset,(size_t)count*sizeof(wchar_t))!=0) {
            static const char digits[]="0123456789abcdef";
            char trace[320]; DWORD written;
            for (DWORD i=0u;i<count;++i) {
                unsigned unit=(unsigned)buffer[i];
                trace[i*5u]=digits[(unit>>12u)&15u]; trace[i*5u+1u]=digits[(unit>>8u)&15u];
                trace[i*5u+2u]=digits[(unit>>4u)&15u]; trace[i*5u+3u]=digits[unit&15u]; trace[i*5u+4u]=' ';
            }
            (void)WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),"\r\ninput-wide-mismatch\r\n",23u,&written,NULL);
            (void)WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),trace,count*5u,&written,NULL);
            return false;
        }
        offset+=count;
    }
    return true;
}

#include "console_input_fixture.h"

static bool wait_console_dimensions(HANDLE output, SHORT cols, SHORT rows) {
    enum { RESIZE_READY_MS = 3000, RESIZE_POLL_MS = 10 };
    ULONGLONG deadline = GetTickCount64() + RESIZE_READY_MS;
    /* Resize requests and input bytes use separate ConPTY pipes. The input
     * handshake can arrive before the host has applied the requested size. */
    do {
        CONSOLE_SCREEN_BUFFER_INFO dimensions;
        if (!GetConsoleScreenBufferInfo(output, &dimensions)) return false;
        if (dimensions.dwSize.X == cols && dimensions.dwSize.Y == rows) return true;
        Sleep(RESIZE_POLL_MS);
    } while (GetTickCount64() < deadline);
    return false;
}

static bool kitty_media_packet(HANDLE output, const char *header, const char *payload) {
    DWORD written;
    size_t length = strlen(payload), header_length = strlen(header);
    if (length > 4096u || header_length > 256u) return false;
    return WriteFile(output, "\x1b_G", 3u, &written, NULL) && written == 3u &&
        WriteFile(output, header, (DWORD)header_length, &written, NULL) && written == header_length &&
        WriteFile(output, payload, (DWORD)length, &written, NULL) && written == length &&
        WriteFile(output, "\x1b\\", 2u, &written, NULL) && written == 2u;
}

int main(int argc, char **argv) {
    if(argc>=2 && strcmp(argv[1],"--hint-command")==0) {
        int count;wchar_t **arguments=CommandLineToArgvW(GetCommandLineW(),&count);
        if(arguments==NULL || count!=7) { if(arguments!=NULL) (void)LocalFree(arguments);return 230; }
        wchar_t name[192];size_t length=wcslen(arguments[2]);
        if(length>160u) { (void)LocalFree(arguments);return 231; }
        memcpy(name,arguments[2],length*sizeof(wchar_t));
        static const wchar_t map_suffix[]=L".map",ready_suffix[]=L".ready",release_suffix[]=L".release";
        memcpy(name+length,map_suffix,sizeof(map_suffix));HANDLE mapping=OpenFileMappingW(FILE_MAP_WRITE,FALSE,name);
        memcpy(name+length,ready_suffix,sizeof(ready_suffix));HANDLE ready_event=OpenEventW(EVENT_MODIFY_STATE,FALSE,name);
        memcpy(name+length,release_suffix,sizeof(release_suffix));HANDLE release_event=OpenEventW(SYNCHRONIZE,FALSE,name);
        if(mapping==NULL || ready_event==NULL || release_event==NULL) return 232;
        hint_command_observation *observation=MapViewOfFile(mapping,FILE_MAP_WRITE,0u,0u,sizeof(*observation));
        if(observation==NULL) return 233;
        wchar_t cwd[4096];DWORD current=GetCurrentDirectoryW(4096u,cwd);
        bool valid=current!=0u && current<4096u && wcscmp(cwd,arguments[3])==0 &&
            wcscmp(arguments[4],L"a b")==0 && wcscmp(arguments[5],L"q\"uote\\")==0 &&
            wcscmp(arguments[6],L"\u4e2d\U0001f469\u200d\U0001f4bb &|<>^%!")==0;
        observation->pid=GetCurrentProcessId();observation->result=valid ? 0u:234u;
        bool reported=SetEvent(ready_event)!=0;
        DWORD released=reported ? WaitForSingleObject(release_event,10000u):WAIT_FAILED;
        DWORD result=observation->result;
        (void)UnmapViewOfFile(observation);(void)CloseHandle(mapping);(void)CloseHandle(ready_event);(void)CloseHandle(release_event);
        (void)LocalFree(arguments);
        return released==WAIT_OBJECT_0 ? (int)result:235;
    }
    static const char ready[] = "cleartty-ready\r\n";
    static const char prefix[] = "cleartty-write:";
    char input[128];
    HANDLE input_handle = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE output_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (argc==2 && strcmp(argv[1],"--notification-session")==0) {
        DWORD mode,written;
        /* WriteFile's console bytes use the producer's output code page before
         * ConPTY emits UTF-8. Admit this fixture's actual wire encoding. */
        if (!SetConsoleOutputCP(CP_UTF8)) return 239;
        if (!GetConsoleMode(output_handle,&mode) || !SetConsoleMode(output_handle,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 239;
        if (!GetConsoleMode(input_handle,&mode) || !SetConsoleMode(input_handle,
            (mode|ENABLE_VIRTUAL_TERMINAL_INPUT)&~(DWORD)(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT))) return 240;
        static const char *frames[]={
            "\x1b]9;first\x07\x1b]2;notification-first\x07",
            "\x1b]777;notify;\xe4\xb8\xad\xf0\x9f\x98\x80;second;body\x1b\\\x1b]2;notification-second\x07",
            "\x1b]133;C\x07\x1b]133;D;-7\x07\x1b]2;notification-command\x07"};
        for (size_t i=0u;i<3u;++i) {
            DWORD length=(DWORD)strlen(frames[i]);
            if (!WriteFile(output_handle,frames[i],length,&written,NULL) || written!=length || !input_equals(input_handle,i==2u?"q":"n",1u)) return 241;
        }
        return 0;
    }
    if (argc == 2 && strcmp(argv[1],"--progress-session") == 0) {
        DWORD mode,written;
        if (!GetConsoleMode(output_handle,&mode) || !SetConsoleMode(output_handle,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 236;
        if (!GetConsoleMode(input_handle,&mode) || !SetConsoleMode(input_handle,
            (mode|ENABLE_VIRTUAL_TERMINAL_INPUT)&~(DWORD)(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT))) return 237;
        static const char *frames[]={
            "\x1b]9;4;1;37\x07\x1b]2;progress-normal\x07",
            "\x1b]9;4;2;63\x1b\\\x1b]2;progress-error\x07",
            "\x1b]9;4;3\x07\x1b]2;progress-indeterminate\x07",
            "\x1b]9;4;4;88\x07\x1b]2;progress-paused\x07",
            "\x1b]9;4;0\x07\x1b]2;progress-hidden\x07"};
        for (size_t i=0u;i<sizeof(frames)/sizeof(*frames);++i) {
            DWORD length=(DWORD)strlen(frames[i]);
            if (!WriteFile(output_handle,frames[i],length,&written,NULL) || written!=length ||
                !input_equals(input_handle,i==4u?"q":"n",1u)) return 238;
        }
        return 0;
    }
    if (argc == 2 && strcmp(argv[1],"--semantic-session") == 0) {
        DWORD mode, written;
        if (!GetConsoleMode(output_handle,&mode) || !SetConsoleMode(output_handle,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 210;
        if (!GetConsoleMode(input_handle,&mode) || !SetConsoleMode(input_handle,
            (mode|ENABLE_VIRTUAL_TERMINAL_INPUT)&~(DWORD)(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT))) return 211;
        static const char commands[] = "\x1b[H\x1b[2J"
            "\x1b]133;A\x07$ \x1b]133;B\x07one\r\n\x1b]133;C\x07out-one\x1b]133;D;0\x07\r\n"
            "\x1b]133;A\x07$ \x1b]133;B\x07two\r\n\x1b]133;C\x07out-two\x1b]133;D;-1\x07\r\n"
            "\x1b]133;A\x07$ \x1b]133;B\x07three\r\n\x1b]133;C\x07out-three\x1b]133;D;0\x07\r\n"
            "\x1b]133;A\x07$ \x1b]133;B\x07\x1b]2;semantic-ready\x1b\\";
        if (!WriteFile(output_handle,commands,sizeof(commands)-1u,&written,NULL) || written != sizeof(commands)-1u) return 212;
        return input_equals(input_handle,"z",1u) ? 0 : 213;
    }
    if (argc == 2 && (strcmp(argv[1],"--browse-session") == 0 || strcmp(argv[1],"--browse-keyboard") == 0)) {
        DWORD mode, written;
        bool strict_keyboard = strcmp(argv[1],"--browse-keyboard") == 0;
        if (!GetConsoleMode(output_handle,&mode) || !SetConsoleMode(output_handle,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING) ||
            !SetConsoleOutputCP(CP_UTF8)) return 214;
        if (!GetConsoleMode(input_handle,&mode) || !SetConsoleMode(input_handle,
            (mode|ENABLE_VIRTUAL_TERMINAL_INPUT)&~(DWORD)(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT))) return 215;
        static const char initial[] = "\x1b[H\x1b[2Jword other\r\nA\xe4\xb8\xad" "B\r\n"
            "e\xcc\x81 \xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb\r\nword tail\x1b]2;browse-ready\x07";
        static const char keyboard[] = "\x1b[>31u\x1b[?1003;1006h";
        if (strict_keyboard && (!WriteFile(output_handle,keyboard,sizeof(keyboard)-1u,&written,NULL) || written != sizeof(keyboard)-1u)) return 220;
        if (!WriteFile(output_handle,initial,sizeof(initial)-1u,&written,NULL) || written != sizeof(initial)-1u) return 216;
        if (strict_keyboard) {
            static const char clean[] = "\x1b]2;browse-keyboard-clean\x07";
            static const char done[] = "\x1b]2;browse-keyboard-done\x07";
            static const char resumed[] = "\x1b[0;1;88u";
            if (!input_equals(input_handle,"z",1u) || !WriteFile(output_handle,clean,sizeof(clean)-1u,&written,NULL) || written != sizeof(clean)-1u) return 221;
            if (!input_equals(input_handle,resumed,sizeof(resumed)-1u) || !WriteFile(output_handle,done,sizeof(done)-1u,&written,NULL) || written != sizeof(done)-1u) return 222;
            return 0;
        }
        for (;;) {
            char command; DWORD count;
            if (!ReadFile(input_handle,&command,1u,&count,NULL) || count != 1u) return 217;
            if (command == 'q') return 0;
            const char *update;
            switch (command) {
            case 'o': update = "\x1b[1;1Hxxxx\x1b]2;browse-overwritten\x07"; break;
            case 'a': update = "\x1b[?1049h\x1b[Halt\x1b]2;browse-alternate\x07"; break;
            case 'm': update = "\x1b[?1049l\x1b]2;browse-primary\x07"; break;
            case 'r': update = "\x1b" "c\x1b]2;browse-reset\x07"; break;
            case 'd': update = "\x1b]7;file://localhost/C:/hint%20dir\x07\x1b]2;browse-directory\x07"; break;
            case 'u': update = "\x1b]7;file://remote.example/C:/remote\x07\x1b]2;browse-remote\x07"; break;
            default: return 218;
            }
            size_t length = strlen(update);
            if (!WriteFile(output_handle,update,(DWORD)length,&written,NULL) || written != length) return 219;
        }
    }
    if (argc == 2 && (strcmp(argv[1],"--keyboard-protocol") == 0 || strcmp(argv[1],"--keyboard-disabled") == 0 ||
        strcmp(argv[1],"--keyboard-window") == 0)) {
        DWORD mode, written;
        bool enabled = strcmp(argv[1],"--keyboard-disabled") != 0;
        if (!GetConsoleMode(output_handle,&mode) || !SetConsoleMode(output_handle,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 200;
        if (!GetConsoleMode(input_handle,&mode) || !SetConsoleMode(input_handle,
            (mode|ENABLE_VIRTUAL_TERMINAL_INPUT)&~(DWORD)(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT))) return 201;
        if (!enabled) {
            static const char queries[] = "\x1b[?u\x1b[>3u\x1b[?u\x1b[c";
            static const char expected[] = "\x1b[?1;0c";
            static const char title[] = "\x1b]2;keyboard-disabled\x1b\\";
            if (!WriteFile(output_handle,queries,sizeof(queries)-1u,&written,NULL) || written != sizeof(queries)-1u ||
                !input_equals(input_handle,expected,sizeof(expected)-1u) ||
                !WriteFile(output_handle,title,sizeof(title)-1u,&written,NULL) || written != sizeof(title)-1u) return 202;
            return input_equals(input_handle,"z",1u) ? 0 : 203;
        }
        static const char queries[] = "\x1b[?u\x1b[>3u\x1b[?u\x1b[?1049h\x1b[?u\x1b[>31u\x1b[?u\x1b[?1;2004h";
        static const char replies[] = "\x1b[?0u\x1b[?3u\x1b[?0u\x1b[?31u";
        static const char ready_title[] = "\x1b]2;keyboard-ready\x1b\\";
        static const char events[] = "\x1b[97:65;2:2;65u\x1b[97:65;2:3u\x1b[0;1;20013:128512u";
        static const char window_events[] = "\x1b[97:65;2;65u\x1b[97:65;2:2;65u\x1b[97:65;2:3u"
            "\x1b[0;1;20013u\x1b[0;1;128512u\x1b[0;1;20013:128512u";
        static const char events_title[] = "\x1b]2;keyboard-events\x1b\\";
        static const char resets[] = "\x1b[<u\x1b[?u\x1b[?1049l\x1b[?u\x1b[=4;2u\x1b[?u\x1b[!p\x1b[?u\x1b" "c\x1b[?u";
        static const char reset_replies[] = "\x1b[?0u\x1b[?3u\x1b[?7u\x1b[?7u\x1b[?0u";
        static const char reset_title[] = "\x1b]2;keyboard-reset\x1b\\";
        if (!WriteFile(output_handle,queries,sizeof(queries)-1u,&written,NULL) || written != sizeof(queries)-1u ||
            !input_equals(input_handle,replies,sizeof(replies)-1u) ||
            !WriteFile(output_handle,ready_title,sizeof(ready_title)-1u,&written,NULL) || written != sizeof(ready_title)-1u) return 204;
        bool matches = strcmp(argv[1],"--keyboard-window") == 0 ?
            input_equals(input_handle,window_events,sizeof(window_events)-1u) : input_equals(input_handle,events,sizeof(events)-1u);
        if (!matches ||
            !WriteFile(output_handle,events_title,sizeof(events_title)-1u,&written,NULL) || written != sizeof(events_title)-1u ||
            !input_equals(input_handle,"g",1u)) return 205;
        if (!WriteFile(output_handle,resets,sizeof(resets)-1u,&written,NULL) || written != sizeof(resets)-1u ||
            !input_equals(input_handle,reset_replies,sizeof(reset_replies)-1u) ||
            !WriteFile(output_handle,reset_title,sizeof(reset_title)-1u,&written,NULL) || written != sizeof(reset_title)-1u) return 206;
        return input_equals(input_handle,"z",1u) ? 0 : 207;
    }
    if (argc == 2 && strcmp(argv[1],"--synchronized-output") == 0) {
        DWORD mode, written;
        if (!GetConsoleMode(output_handle,&mode) || !SetConsoleMode(output_handle,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 190;
        if (!GetConsoleMode(input_handle,&mode) || !SetConsoleMode(input_handle,
            (mode|ENABLE_VIRTUAL_TERMINAL_INPUT)&~(DWORD)(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT))) return 191;
        static const char initial[] = "\x1b[HOLD\x1b]2;sync-initial\x1b\\";
        static const char held[] = "\x1b[?2026h\x1b[H\x1b[2JNEW\x1b]2;sync-held\x1b\\";
        static const char ended[] = "\x1b[?2026l\x1b]2;sync-ended\x1b\\";
        static const char query[] = "\x1b[?2026$p";
        static const char reset_report[] = "\x1b[?2026;2$y";
        static const char checked[] = "\x1b]2;sync-query-ok\x1b\\";
        if (!WriteFile(output_handle,initial,sizeof(initial)-1u,&written,NULL) || !input_equals(input_handle,"g",1u)) return 192;
        if (!WriteFile(output_handle,held,sizeof(held)-1u,&written,NULL)) return 193;
        char action; DWORD count;
        if (!ReadFile(input_handle,&action,1u,&count,NULL) || count != 1u) return 194;
        if (action == 'x') return 0; /* EOF releases without ESU. */
        if (action == 'e') {
            if (!WriteFile(output_handle,ended,sizeof(ended)-1u,&written,NULL)) return 195;
        } else if (action == 'q') {
            if (!WriteFile(output_handle,query,sizeof(query)-1u,&written,NULL) ||
                !input_equals(input_handle,reset_report,sizeof(reset_report)-1u)) return 196;
            if (!WriteFile(output_handle,checked,sizeof(checked)-1u,&written,NULL)) return 197;
        } else return 198;
        return input_equals(input_handle,"z",1u) ? 0 : 199;
    }
    DWORD input_count = 0u;
    DWORD output_count = 0u;
    if (argc == 4 && strcmp(argv[1],"--osc52-mode") == 0) {
        DWORD mode;
        if (!GetConsoleMode(output_handle,&mode) || !SetConsoleMode(output_handle,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 180;
        if (!GetConsoleMode(input_handle,&mode) || !SetConsoleMode(input_handle,
            (mode & ~(DWORD)(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT))|ENABLE_VIRTUAL_TERMINAL_INPUT)) return 181;
        const char ready_clipboard[] = "\x1b]2;osc52-ready\x07";
        if (!WriteFile(output_handle,ready_clipboard,sizeof(ready_clipboard)-1u,&output_count,NULL)) return 182;
        if (!input_equals_mode(input_handle,"g",1u,false)) return 183;
        const char requests[] = "\x1b]52;c;5Lit5paHDQo=\x1b\\\x1b]52;c;?\x07\x1b]2;osc52-pending\x07";
        if (!WriteFile(output_handle,requests,sizeof(requests)-1u,&output_count,NULL)) return 184;
        if (strcmp(argv[2],"1") == 0) {
            if (!input_equals_mode(input_handle,"\x1b]52;c;",7u,false) || !input_equals_mode(input_handle,argv[3],strlen(argv[3]),false) ||
                !input_equals_mode(input_handle,"\x1b\\",2u,false)) return 185;
        }
        const char done_clipboard[] = "\x1b]2;osc52-checked\x07";
        if (!WriteFile(output_handle,done_clipboard,sizeof(done_clipboard)-1u,&output_count,NULL)) return 186;
        return input_equals_mode(input_handle,"z",1u,false) ? 0 : 187;
    }
    if ((argc == 2 && strcmp(argv[1], "--directory-session") == 0) ||
        (argc == 3 && (strcmp(argv[1], "--directory-report") == 0 || strcmp(argv[1],"--directory-location") == 0))) {
        wchar_t directory[32768]; char utf8[131072]; DWORD mode;
        DWORD units = GetCurrentDirectoryW(32768u, directory);
        if (units == 0u || units >= 32768u || !SetConsoleOutputCP(CP_UTF8)) return 170;
        int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, directory, (int)units, utf8, sizeof(utf8), NULL, NULL);
        if (bytes <= 0 || !GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 171;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 172;
        if (argc == 3) {
            static const char osc[] = "\x1b]7;", stop[] = "\x1b\\";
            size_t length = strlen(argv[2]);
            if (length > MAXDWORD || !WriteFile(output_handle,osc,sizeof(osc)-1u,&output_count,NULL) ||
                !WriteFile(output_handle,argv[2],(DWORD)length,&output_count,NULL) ||
                !WriteFile(output_handle,stop,sizeof(stop)-1u,&output_count,NULL)) return 176;
        }
        static const char begin[] = "cleartty-directory:", end[] = "\r\ncleartty-directory-ready\r\n\x1b]2;directory-ready\x07";
        if (!WriteFile(output_handle, begin, (DWORD)(sizeof(begin)-1u), &output_count, NULL) ||
            !WriteFile(output_handle, utf8, (DWORD)bytes, &output_count, NULL) ||
            !WriteFile(output_handle, end, (DWORD)(sizeof(end)-1u), &output_count, NULL)) return 173;
        if (strcmp(argv[1],"--directory-location") == 0) {
            static const char start[] = "\x1b]2;", stop[] = "\x1b\\";
            if (!WriteFile(output_handle,start,sizeof(start)-1u,&output_count,NULL) ||
                !WriteFile(output_handle,utf8,(DWORD)bytes,&output_count,NULL) ||
                !WriteFile(output_handle,stop,sizeof(stop)-1u,&output_count,NULL)) return 177;
        }
        char key;
        if (!ReadFile(input_handle, &key, 1u, &input_count, NULL) || input_count != 1u) return 174;
        if (strcmp(argv[1],"--directory-location") == 0 && key == 'r') {
            static const char clear[] = "\x1b]7;\x1b\\\x1b]2;directory-cleared\x1b\\";
            if (!WriteFile(output_handle,clear,sizeof(clear)-1u,&output_count,NULL) ||
                !ReadFile(input_handle,&key,1u,&input_count,NULL) || input_count != 1u) return 178;
        }
        return key == 'z' ? 0 : 175;
    }
    if (argc == 4 && strcmp(argv[1], "--kitty-media") == 0) {
        DWORD mode;
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 150;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)) | ENABLE_VIRTUAL_TERMINAL_INPUT)) return 151;
        static const char query_reply[] = "\x1b_Gi=9;OK\x1b\\";
        static const char image_reply[] = "\x1b_Gi=1;OK\x1b\\";
        static const char temp_reply[] = "\x1b_Gi=2;OK\x1b\\";
        static const char frame_reply[] = "\x1b_Gi=1,r=2;OK\x1b\\";
        if (!kitty_media_packet(output_handle, "a=q,i=9,t=f,f=24,s=1,v=1,O=4,S=3;", argv[2]) ||
            !input_equals(input_handle, query_reply, sizeof(query_reply) - 1u)) return 152;
        if (!kitty_media_packet(output_handle, "a=T,i=1,t=f,C=1,c=1,r=1,f=24,s=1,v=1,O=4,S=3;", argv[2]) ||
            !input_equals(input_handle, image_reply, sizeof(image_reply) - 1u)) return 153;
        if (!kitty_media_packet(output_handle, "a=q,i=2,t=t,f=24,s=1,v=1,O=4,S=3;", argv[2]) ||
            !input_equals(input_handle, temp_reply, sizeof(temp_reply) - 1u)) return 154;
        if (!kitty_media_packet(output_handle, "a=f,i=1,t=s,f=24,s=1,v=1,O=65539,S=3,N=1;", argv[3]) ||
            !input_equals(input_handle, frame_reply, sizeof(frame_reply) - 1u)) return 155;
        static const char done[] = "\x1b_Ga=a,i=1,c=2\x1b\\\x1b]2;kitty-media-ready\x07";
        if (!WriteFile(output_handle, done, sizeof(done) - 1u, &output_count, NULL)) return 156;
        return input_equals(input_handle, "q", 1u) ? 0 : 157;
    }
    if (argc == 2 && strcmp(argv[1], "--kitty-animation") == 0) {
        DWORD mode;
        static const char query[] = "\x1b_Ga=q,i=9,f=24,s=1,v=1;/wAA\x1b\\\x1b[c";
        static const char replies[] = "\x1b_Gi=9;OK\x1b\\\x1b[?1;0c";
        static const char image[] = "\x1b[?25lcleartty-ready\r\n"
            "\x1b_Ga=T,i=7,q=2,C=1,c=1,r=1,f=24,s=1,v=1;/wAA\x1b\\"
            "\x1b_Ga=f,i=7,q=2,z=120,f=24,s=1,v=1;AP8A\x1b\\"
            "\x1b_Ga=f,i=7,q=2,z=120,f=24,s=1,v=1;AAD/\x1b\\"
            "\x1b_Ga=a,i=7,r=1,z=120,s=1\x1b\\";
        static const char play[] = "\x1b_Ga=a,i=7,c=1,s=3,v=4\x1b\\";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 142;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)) | ENABLE_VIRTUAL_TERMINAL_INPUT)) return 143;
        if (!WriteFile(output_handle, query, sizeof(query) - 1u, &output_count, NULL)) return 144;
        if (!input_equals(input_handle, replies, sizeof(replies) - 1u)) return 145;
        if (!WriteFile(output_handle, image, sizeof(image) - 1u, &output_count, NULL)) return 146;
        for (;;) {
            if (!ReadFile(input_handle, input, 1u, &input_count, NULL) || input_count != 1u) return 147;
            if (input[0] == 'q') return 0;
            if (input[0] != 'n') return 148;
            if (!WriteFile(output_handle, play, sizeof(play) - 1u, &output_count, NULL)) return 149;
            /* No more pipe output until the next explicit command. */
        }
    }
    if (argc == 2 && strcmp(argv[1], "--kitty-images") == 0) {
        DWORD mode;
        static const char query[] = "\x1b_Ga=q,i=9,f=24,s=1,v=1;/wAA\x1b\\\x1b[c";
        static const char replies[] = "\x1b_Gi=9;OK\x1b\\\x1b[?1;0c";
        static const char image[] = "\x1b[H\x1b_Ga=T,i=7,q=2,C=1,c=2,r=1,f=24,s=2,v=1;/wAA/wAA\x1b\\"
            "\x1b]2;kitty-image-ready\x07";
        static const char replace[] = "\x1b_Ga=T,i=7,q=2,C=1,c=2,r=1,f=24,s=2,v=1;AP8AAP8A\x1b\\"
            "\x1b]2;kitty-image-replaced\x07";
        static const char placeholders[] = "\x1b_Ga=d,d=i,i=7\x1b\\\x1b_Ga=p,i=7,p=7,U=1,q=2,c=2,r=1\x1b\\"
            "\x1b[H\x1b[38;5;7;58;5;7m\xf4\x8e\xbb\xae\xcc\x85\xcc\x85\xf4\x8e\xbb\xae"
            "\x1b_Ga=T,i=8,p=8,P=7,Q=7,H=3,V=1,q=2,c=1,r=1,f=24,s=1,v=1;AAD/\x1b\\"
            "\x1b]2;kitty-unicode-ready\x07";
        static const char clear[] = "\x1b_Ga=d,d=i,i=7,p=7\x1b\\\x1b]2;kitty-unicode-cleared\x07";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) || !SetConsoleOutputCP(CP_UTF8)) return 130;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)) | ENABLE_VIRTUAL_TERMINAL_INPUT)) return 131;
        if (!WriteFile(output_handle, query, sizeof(query) - 1u, &output_count, NULL)) return 132;
        if (!input_equals(input_handle, replies, sizeof(replies) - 1u)) return 133;
        if (!WriteFile(output_handle, image, sizeof(image) - 1u, &output_count, NULL)) return 134;
        if (!input_equals(input_handle, "n", 1u)) return 135;
        if (!WriteFile(output_handle, replace, sizeof(replace) - 1u, &output_count, NULL)) return 136;
        if (!input_equals(input_handle, "n", 1u)) return 137;
        if (!WriteFile(output_handle, placeholders, sizeof(placeholders) - 1u, &output_count, NULL)) return 138;
        if (!input_equals(input_handle, "n", 1u)) return 139;
        if (!WriteFile(output_handle, clear, sizeof(clear) - 1u, &output_count, NULL)) return 140;
        if (!input_equals(input_handle, "n", 1u)) return 141;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--strict-error") == 0) {
        DWORD mode;
        static const char frame[] = "ready\x1b]2;strict-ready\x07";
        static const char missing[] = "\xf4\x8f\xbf\xbf\x1b]2;missing-ready\x07";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) ||
            !SetConsoleOutputCP(CP_UTF8)) return 1;
        if (!GetConsoleMode(input_handle, &mode) ||
            !SetConsoleMode(input_handle, mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT))) return 2;
        if (!WriteFile(output_handle, frame, sizeof(frame) - 1u, &output_count, NULL) ||
            output_count != sizeof(frame) - 1u) return 3;
        if (!input_equals(input_handle, "n", 1u)) return 4;
        if (!WriteFile(output_handle, missing, sizeof(missing) - 1u, &output_count, NULL) ||
            output_count != sizeof(missing) - 1u) return 5;
        (void)ReadFile(input_handle, input, sizeof(input), &input_count, NULL);
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--color-emoji") == 0) {
        DWORD mode;
        static const char frame[] = "\x1b[?25l\x1b[H\x1b[2J\x1b[34m"
            "\xf0\x9f\x98\x80 \xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd"
            "\x1b[0m\x1b]2;emoji-ready\x07";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) ||
            !SetConsoleOutputCP(CP_UTF8)) return 120;
        if (!GetConsoleMode(input_handle, &mode) ||
            !SetConsoleMode(input_handle, mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT))) return 121;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL) ||
            output_count != sizeof(frame) - 1u) return 122;
        return input_equals(input_handle, "n", 1u) ? 0 : 123;
    }
    if (argc == 2 && strcmp(argv[1], "--graphemes") == 0) {
        DWORD mode;
        static const char frame[] = "\x1b[?25l\x1b[H\x1b[2J\x1b[97;48;2;0;0;80m"
            "\xc3\xa9\x1b[48;2;0;120;0mX\x1b[0m\r\n"
            "\x1b[97;48;2;0;0;80me\xcc\x81\x1b[48;2;0;120;0mX\x1b[0m"
            "\x1b]2;graphemes-ready\x07";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) ||
            !SetConsoleOutputCP(CP_UTF8)) return 120;
        if (!GetConsoleMode(input_handle, &mode) ||
            !SetConsoleMode(input_handle, mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT))) return 121;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL) ||
            output_count != sizeof(frame) - 1u) return 122;
        return input_equals(input_handle, "n", 1u) ? 0 : 123;
    }
    if (argc == 2 && strcmp(argv[1], "--icon-height") == 0) {
        DWORD mode;
        static const char frame[] = "\x1b[?25l\x1b[H\x1b[2J\x1b[91m"
            "\xf3\xb0\x80\x81 \x1b[94m\xee\x82\xb0 \x1b[92mMM"
            "\x1b[0m" "A\x1b]2;icons-ready\x07";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) ||
            !SetConsoleOutputCP(CP_UTF8)) return 120;
        if (!GetConsoleMode(input_handle, &mode) ||
            !SetConsoleMode(input_handle, mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)))
            return 121;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL) ||
            output_count != sizeof(frame) - 1u) return 122;
        return input_equals(input_handle, "n", 1u) ? 0 : 123;
    }
    if (argc == 2 && (strcmp(argv[1], "--symbols") == 0 || strcmp(argv[1], "--font-faces") == 0)) {
        DWORD mode;
        static const char symbols[] = "\x1b[?25l\x1b[H\x1b[2J\x1b[91m"
            "\xf3\xb0\x80\x81 \x1b[92m\xe4\xb8\xad\x1b[0m\x1b]2;symbols-ready\x07";
        static const char faces[] = "\x1b[?25l\x1b[H\x1b[2J\x1b[91mMMMMWWMM\r\n"
            "\x1b[92mMM\x1b[0m\x1b]2;font-faces-ready\x07";
        const char *frame = strcmp(argv[1], "--font-faces") == 0 ? faces : symbols;
        DWORD length = (DWORD)strlen(frame);
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) ||
            !SetConsoleOutputCP(CP_UTF8)) return 120;
        if (!GetConsoleMode(input_handle, &mode) ||
            !SetConsoleMode(input_handle, mode & ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)))
            return 121;
        if (!WriteFile(output_handle, frame, length, &output_count, NULL) || output_count != length) return 122;
        return input_equals(input_handle, "n", 1u) ? 0 : 123;
    }
    if (argc == 2 && (strcmp(argv[1], "--resize-race-primary") == 0 ||
        strcmp(argv[1], "--resize-race-alternate") == 0)) {
        DWORD mode;
        bool alternate = strcmp(argv[1], "--resize-race-alternate") == 0;
        const char *initial = alternate ?
            "\x1b[?1049h\x1b[?25l\x1b[H\x1b[2J\x1b]2;resize-race-ready\x07" :
            "\x1b[?25l\x1b[H\x1b[2J\x1b]2;resize-race-ready\x07";
        static const char grown[] = "\x1b[H\x1b[2J\x1b[10;50HGROW";
        static const char shrunk[] = "\x1b[H\x1b[2J\x1b[5;21HSMALL";
        if (!GetConsoleMode(output_handle,&mode) ||
            !SetConsoleMode(output_handle,mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 137;
        if (!GetConsoleMode(input_handle,&mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 138;
        if (!WriteFile(output_handle,initial,(DWORD)strlen(initial),&output_count,NULL) ||
            output_count != strlen(initial)) return 139;
        /* No input handshake may postpone this repaint until host resize has
         * returned. Observe actual ConPTY geometry and paint immediately. */
        if (!wait_console_dimensions(output_handle,60,12)) return 140;
        if (!WriteFile(output_handle,grown,(DWORD)(sizeof(grown)-1u),&output_count,NULL) ||
            output_count != sizeof(grown)-1u) return 141;
        if (!wait_console_dimensions(output_handle,30,6)) return 142;
        if (!WriteFile(output_handle,shrunk,(DWORD)(sizeof(shrunk)-1u),&output_count,NULL) ||
            output_count != sizeof(shrunk)-1u) return 143;
        return input_equals(input_handle,"z",1u) ? 0 : 144;
    }
    if (argc == 2 && (strcmp(argv[1], "--reflow-text") == 0 || strcmp(argv[1], "--height-text") == 0)) {
        DWORD mode;
        bool height_only = strcmp(argv[1], "--height-text") == 0;
        static const char width_frame[] = "\x1b[H\x1b[0m\x1b[2J\x1b[?25h\x1b[48;2;0;0;200m"
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789\x1b]2;reflow-ready\x07";
        static const char height_frame[] = "\x1b[H\x1b[0m\x1b[2J\x1b[?25h"
            "\x1b[48;2;200;0;0mheight-A\r\n\x1b[48;2;0;200;0mheight-B\r\n"
            "\x1b[48;2;0;0;200mheight-C\r\n\x1b[48;2;0;200;200mheight-D\x1b]2;height-ready\x07";
        const char *frame = height_only ? height_frame : width_frame;
        const char *small = height_only ? "\x1b]2;height-small\x07" : "\x1b]2;reflow-small\x07";
        const char *large = height_only ? "\x1b]2;height-large\x07" : "\x1b]2;reflow-large\x07";
        const char *appended = height_only ? "!\x1b]2;height-appended\x07" : "!\x1b]2;reflow-appended\x07";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 137;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 138;
        if (!WriteFile(output_handle, frame, (DWORD)strlen(frame), &output_count, NULL) ||
            !input_equals(input_handle, "n", 1u)) return 139;
        if (!wait_console_dimensions(output_handle, (SHORT)(height_only ? 40 : 20), (SHORT)(height_only ? 2 : 4)))
            return 140;
        if (!WriteFile(output_handle, small, (DWORD)strlen(small), &output_count, NULL) ||
            !input_equals(input_handle, "n", 1u)) return 141;
        if (!wait_console_dimensions(output_handle, 40, 4))
            return 142;
        if (!WriteFile(output_handle, large, (DWORD)strlen(large), &output_count, NULL) ||
            !input_equals(input_handle, "n", 1u)) return 143;
        if (!WriteFile(output_handle, appended, (DWORD)strlen(appended), &output_count, NULL) ||
            !input_equals(input_handle, "n", 1u)) return 144;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--ime-preedit") == 0) {
        DWORD mode;
        static const char frame[] = "\x1b[?25l\x1b[H\x1b[2JBASE\x1b[H\x1b]2;ime-ready\x07";
        static const char committed[] = "\x1b[H\x1b[2Jcommitted-once\x1b]2;ime-committed\x07";
        if (!SetConsoleCP(CP_UTF8) || !SetConsoleOutputCP(CP_UTF8) || !GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 142;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 143;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL) ||
            output_count != sizeof(frame) - 1u || !input_equals(input_handle, "\xe4\xb8\xad", 3u)) return 144;
        if (!WriteFile(output_handle, committed, (DWORD)(sizeof(committed) - 1u), &output_count, NULL) ||
            output_count != sizeof(committed) - 1u || !input_equals(input_handle, "n", 1u)) return 145;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--link-picker") == 0) {
        DWORD mode;
        static const char frame[] = "\x1b[?25l\x1b[H\x1b[2J\x1b[3J"
            "\x1b]8;;https://first.invalid/target\x07" "First\x1b]8;;\x07\r\n"
            "https://second.invalid/path \r\n"
            "\x1b]8;;https://first.invalid/target\x07" "Again\x1b]8;;\x07 "
            "\x1b]8;;file:///blocked\x07" "Blocked\x1b]8;;\x07\x1b]2;links-ready\x07";
        static const char changed[] = "\x1b[H\x1b[2Jreplaced\x1b]2;links-replaced\x07";
        if (!GetConsoleMode(output_handle, &mode) || !SetConsoleMode(output_handle,
            mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 138;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 139;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL) ||
            output_count != sizeof(frame) - 1u || !input_equals(input_handle, "n", 1u)) return 140;
        if (!WriteFile(output_handle, changed, (DWORD)(sizeof(changed) - 1u), &output_count, NULL) ||
            output_count != sizeof(changed) - 1u || !input_equals(input_handle, "n", 1u)) return 141;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--logical-text") == 0) {
        DWORD mode;
        static const char frame[] = "\x1b[?25l\x1b[H\x1b[2J\x1b[3Jprefix "
            "https://example.invalid/this/path/continues/across/multiple/terminal/rows?x=1&y=2"
            " \r\nhard-boundary\x1b]2;logical-ready\x07";
        static const char changed[] = "\x1b[H\x1b[2Jreplaced\x1b]2;logical-replaced\x07";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 134;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 135;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL) ||
            output_count != sizeof(frame) - 1u || !input_equals(input_handle, "n", 1u)) return 136;
        if (!WriteFile(output_handle, changed, (DWORD)(sizeof(changed) - 1u), &output_count, NULL) ||
            output_count != sizeof(changed) - 1u || !input_equals(input_handle, "n", 1u)) return 137;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--selection-rows") == 0) {
        DWORD mode;
        size_t index;
        static const char *const frames[] = {
            ("\x1b[?25l\x1b[H\x1b[0m\x1b[2Jalpha beta\x1b[2;1Hmiddle row\x1b[3;1Homega end"
                "\x1b[4;1Hphase-zero\x1b]2;rows-zero\x07"),
            "\x1b[4;1H\x1b[2Kphase-one\x1b]2;rows-one\x07",
            "\x1b[4;1H\r\nphase-two\x1b]2;rows-two\x07",
            "\x1b[2;1H\x1b[2Kchanged-middle\x1b]2;rows-three\x07",
            "\x1b[4;1H\r\nphase-four\x1b]2;rows-four\x07",
            "\r\nphase-five\x1b]2;rows-five\x07",
            "\x1b[?1049h\x1b[Halternate\x1b]2;rows-six\x07",
            "\x1b[?1049l\x1b]2;rows-seven\x07"
        };
        if (!GetConsoleMode(output_handle, &mode) || !SetConsoleMode(output_handle,
            mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 134;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 135;
        for (index = 0u; index < sizeof(frames) / sizeof(frames[0]); ++index) {
            size_t length = strlen(frames[index]);
            if (!WriteFile(output_handle, frames[index], (DWORD)length, &output_count, NULL) ||
                output_count != length || !input_equals(input_handle, "n", 1u)) return 136;
        }
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--selection-text") == 0) {
        DWORD mode;
        static const char frame[] = "\x1b[?25l\x1b[H\x1b[0m\x1b[2Jalpha beta_gamma, delta"
            "\x1b[2;1H\xe4\xb8\xad\xe6\x96\x87\xef\xbc\x8c\xe6\xb5\x8b\xe8\xaf\x95  omega"
            "\x1b[3;1Hthird line\x1b]2;selection-ready\x07";
        static const char changed[] = "\x1b[H\x1b[2Jchanged\x1b]2;selection-replaced\x07";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) || !SetConsoleOutputCP(CP_UTF8)) return 130;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 131;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL) ||
            !input_equals(input_handle, "n", 1u)) return 132;
        if (!WriteFile(output_handle, changed, (DWORD)(sizeof(changed) - 1u), &output_count, NULL) ||
            !input_equals(input_handle, "n", 1u)) return 133;
        return 0;
    }
    if ((argc == 2 || argc == 3) && strcmp(argv[1], "--hyperlinks") == 0) {
        DWORD mode;
        HANDLE replace = NULL;
        static const char first[] = "\x1b[?25l\x1b[H\x1b[48;2;0;0;200m\x1b[2J"
            "\x1b]8;id=one;https://example.invalid/a?x=1&y=2\x1b\\LINK\x1b]8;;\x1b\\"
            "\x1b[2;1H\x1b]8;;file:///C:/blocked.txt\x1b\\FILE\x1b]8;;\x1b\\"
            "\x1b[3;1H\x1b]8;;https://wide.invalid/\x1b\\\xe4\xb8\xad\x1b]8;;\x1b\\"
            "\x1b[4;1Hhttps://plain.invalid/p?q=1&v=2"
            "\x1b]2;hyperlink-ready\x07";
        static const char second[] = "\x1b[H\x1b[48;2;200;0;0m\x1b[2J"
            "\x1b]8;;https://replacement.invalid/\x1b\\NEXT\x1b]8;;\x1b\\"
            "\x1b]2;hyperlink-replaced\x07";
        static const char mouse[] = "\x1b[?1002;1006h\x1b]2;hyperlink-mouse\x07";
        static const char done[] = "\x1b[?1002;1006l\x1b[H\x1b[48;2;0;200;0m\x1b[2J"
            "\x1b]2;hyperlink-done\x07";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) || !SetConsoleOutputCP(CP_UTF8)) return 120;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 121;
        if (argc == 3) { replace = OpenEventA(SYNCHRONIZE, FALSE, argv[2]); if (replace == NULL) return 122; }
        if (!WriteFile(output_handle, first, (DWORD)(sizeof(first) - 1u), &output_count, NULL)) return 123;
        if (replace != NULL) {
            DWORD result = WaitForSingleObject(replace, 15000u);
            (void)CloseHandle(replace);
            if (result != WAIT_OBJECT_0) return 124;
        } else if (!input_equals(input_handle, "n", 1u)) return 125;
        if (!WriteFile(output_handle, second, (DWORD)(sizeof(second) - 1u), &output_count, NULL) ||
            !input_equals(input_handle, "n", 1u)) return 126;
        if (!WriteFile(output_handle, mouse, (DWORD)(sizeof(mouse) - 1u), &output_count, NULL) ||
            !input_equals(input_handle, "\x1b[<0;6;1M\x1b[<0;6;1m", sizeof("\x1b[<0;6;1M\x1b[<0;6;1m") - 1u)) return 127;
        if (!WriteFile(output_handle, done, (DWORD)(sizeof(done) - 1u), &output_count, NULL) ||
            !input_equals(input_handle, "n", 1u)) return 128;
        return 0;
    }
    if ((argc == 2 || argc == 3) && strcmp(argv[1], "--tab-session") == 0) {
        DWORD mode;
        const char *display = "\x1b]2;tab-blue\x07\x1b[?25l\x1b[H\x1b[48;2;0;0;200m\x1b[2Ktab-blue";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 90;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 91;
        for (;;) {
            char key;
            if (!WriteFile(output_handle, display, (DWORD)strlen(display), &output_count, NULL)) return 92;
            if (!ReadFile(input_handle, &key, 1u, &input_count, NULL) || input_count != 1u) return 93;
            if (key == 'x') return 7;
            if (key == 'z') return 0;
            if (key == 'p') {
                display = "\x1b]2;tab-palette\x07\x1b[H\x1b[31;49m\x1b[2Kpalette";
                continue;
            }
            if (key == 'm') {
                static const char enabled[] = "\x1b[?1000;1006h\x1b]2;tab-mouse-ready\x07";
                static const char disabled[] = "\x1b[?1000;1006l";
                static const char expected[] = "\x1b[<0;2;2M\x1b[<0;2;2m";
                if (!WriteFile(output_handle, enabled, (DWORD)(sizeof(enabled) - 1u), &output_count, NULL)) return 98;
                if (!input_equals(input_handle, expected, sizeof(expected) - 1u)) return 99;
                if (!WriteFile(output_handle, disabled, (DWORD)(sizeof(disabled) - 1u), &output_count, NULL)) return 100;
                display = "\x1b]2;tab-mouse-local\x07\x1b[H\x1b[48;2;0;200;200m\x1b[2Ktab-mouse-local";
                continue;
            }
            if (key == 'b' && argc == 3) {
                HANDLE ready_event = OpenEventA(SYNCHRONIZE, FALSE, argv[2]);
                DWORD waited;
                static const char waiting[] = "\x1b]2;tab-background-wait\x07";
                if (ready_event == NULL) return 101;
                if (!WriteFile(output_handle, waiting, (DWORD)(sizeof(waiting) - 1u), &output_count, NULL)) {
                    (void)CloseHandle(ready_event); return 102;
                }
                waited = WaitForSingleObject(ready_event, 10000u);
                (void)CloseHandle(ready_event);
                if (waited != WAIT_OBJECT_0) return 103;
                display = "\x1b]2;tab-background-painted\x07\x1b[H\x1b[48;2;0;200;0m\x1b[2Ktab-background-painted";
                continue;
            }
            if (key == 'h' && argc == 3) {
                HANDLE exit_event = OpenEventA(SYNCHRONIZE, FALSE, argv[2]);
                DWORD waited;
                static const char departing[] = "\x1b]2;tab-departing\x07";
                if (exit_event == NULL) return 95;
                if (!WriteFile(output_handle, departing, (DWORD)(sizeof(departing) - 1u), &output_count, NULL)) {
                    (void)CloseHandle(exit_event); return 96;
                }
                waited = WaitForSingleObject(exit_event, 10000u);
                (void)CloseHandle(exit_event);
                return waited == WAIT_OBJECT_0 ? 7 : 97;
            }
            if (key == 'r') display = "\x1b]2;tab-red\x07\x1b[H\x1b[48;2;200;0;0m\x1b[2Ktab-red";
            else if (key == 'g') display = "\x1b]2;tab-green\x07\x1b[H\x1b[48;2;0;200;0m\x1b[2Ktab-green";
            else return 94; /* Leaked shortcut/query bytes are a failure. */
        }
    }
    if (argc == 2 && strcmp(argv[1], "--unhandled-exception") == 0) {
        /* The debugger fixture owns this deliberate crash report. Avoid WER
         * delaying exit after it has already captured and continued the fault.
         * This affects only this child mode, not the app or machine policy. */
        (void)SetErrorMode(GetErrorMode() | SEM_NOGPFAULTERRORBOX);
        RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0u, NULL);
        return 99;
    }
    if (argc == 2 && strcmp(argv[1], "--handled-exception") == 0) {
        PVOID handler = AddVectoredExceptionHandler(1u, handle_test_exception);
        if (handler == NULL) return 98;
        RaiseException(TEST_HANDLED_EXCEPTION, 0u, 0u, NULL);
        return RemoveVectoredExceptionHandler(handler) != 0u ? 0 : 97;
    }
    if (argc == 2 && strcmp(argv[1], "--empty") == 0) return 0;
    if (input_handle == NULL || input_handle == INVALID_HANDLE_VALUE ||
        output_handle == NULL || output_handle == INVALID_HANDLE_VALUE) return 2;
    if (!WriteFile(output_handle, ready, (DWORD)(sizeof(ready) - 1u),
                   &output_count, NULL) || output_count != sizeof(ready) - 1u)
        return 3;
    if (argc == 2 && strcmp(argv[1], "--titles") == 0) {
        DWORD mode;
        unsigned stage;
        static const char *frames[] = {
            "\x1b]2;cleartty-title-\xe4\xb8\xad\xe6\x96\x87\x07\x1b[H\x1b[2Jtitle-one-ready",
            "\x1b]0;title-two-\xf0\x9f\x98\x80\x1b\\\x1b[H\x1b[2Jtitle-two-ready",
            "\x1b]2;\x07\x1b[H\x1b[2Jtitle-empty-ready"
        };
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) ||
            !SetConsoleOutputCP(CP_UTF8)) return 100;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 101;
        for (stage = 0u; stage < sizeof(frames) / sizeof(frames[0]); ++stage) {
            if (!WriteFile(output_handle, frames[stage], (DWORD)strlen(frames[stage]), &output_count, NULL)) return 102;
            if (!input_equals(input_handle, "n", 1u)) return 103;
        }
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--search-lines") == 0) {
        DWORD mode;
        unsigned stage;
        char line[] = "match-0 \xe4\xb8\xad\xe6\x96\x87";
        char phase[] = "\x1b]2;search-stage-0\x07";
        static const char search_ready[] = "\x1b[?25l\x1b]2;search-ready\x07search-ready\r\n";
        static const char changed[] = "\x1b]2;search-replaced\x07\r\nsearch-replaced";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) ||
            !SetConsoleOutputCP(CP_UTF8)) return 106;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 107;
        if (!WriteFile(output_handle, search_ready, (DWORD)(sizeof(search_ready) - 1u), &output_count, NULL)) return 111;
        for (stage = 0u; stage < 5u; ++stage) {
            const char *color = (stage & 1u) == 0u ? "\r\x1b[41m\x1b[2K" : "\r\x1b[42m\x1b[2K";
            if (!input_equals(input_handle, "n", 1u)) return 108;
            line[6] = (char)('0' + stage);
            phase[sizeof(phase) - 3u] = (char)('0' + stage);
            if (!WriteFile(output_handle, color, (DWORD)strlen(color), &output_count, NULL) ||
                !WriteFile(output_handle, line, (DWORD)(sizeof(line) - 1u), &output_count, NULL) ||
                !WriteFile(output_handle, "\x1b[0m\r\n", 6u, &output_count, NULL) ||
                !WriteFile(output_handle, phase, (DWORD)(sizeof(phase) - 1u), &output_count, NULL)) return 109;
        }
        if (!input_equals(input_handle, "n", 1u)) return 110;
        if (!WriteFile(output_handle, changed, (DWORD)(sizeof(changed) - 1u), &output_count, NULL)) return 112;
        return input_equals(input_handle, "n", 1u) ? 0 : 113;
    }
    if (argc == 2 && strcmp(argv[1], "--mouse-reports") == 0) {
        DWORD mode;
        static const char frame[] = "\x1b[?1002;1006h\x1b[?25l\x1b[H\x1b[48;2;0;0;200m\x1b[2J"
            "\x1b[40m \x1b[48;2;200;0;0m \x1b[48;2;0;200;0m \x1b[H";
        static const char done[] = "\x1b[?1002;1006l\x1b[?1004h\x1b[H\x1b[48;2;0;200;0m\x1b[2J";
        static const char focused[] = "\x1b[?1004l\x1b[H\x1b[48;2;0;200;200m\x1b[2J";
        static const char reports[] = "\x1b[<0;1;1M\x1b[<32;2;1M\x1b[<0;2;1m"
            "\x1b[<1;1;1M\x1b[<1;1;1m\x1b[<2;1;1M\x1b[<2;1;1m"
            "\x1b[<64;1;1M\x1b[<67;1;1M\x1b[<65;1;1M\x1b[<66;1;1M";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 89;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 90;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL)) return 91;
        if (!input_equals(input_handle, reports, sizeof(reports) - 1u)) return 92;
        if (!WriteFile(output_handle, done, (DWORD)(sizeof(done) - 1u), &output_count, NULL)) return 93;
        if (!input_equals(input_handle, "\x1b[O\x1b[I", 6u)) return 95;
        if (!WriteFile(output_handle, focused, (DWORD)(sizeof(focused) - 1u), &output_count, NULL)) return 96;
        if (!input_equals(input_handle, "n", 1u)) return 94;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--cursor-styles") == 0) {
        DWORD mode;
        unsigned stage;
        static const char *frames[] = {
            "\x1b[0m\x1b[2J\x1b[1;20H\x1b[48;2;0;0;200m\x1b[K\x1b[40m\x1b[H\x1b[?25h\x1b[2 q",
            "\x1b[1;20H\x1b[48;2;0;200;0m\x1b[K\x1b[40m\x1b[H\x1b[6 q",
            "\x1b[1;20H\x1b[48;2;200;0;0m\x1b[K\x1b[40m\x1b[H\x1b[4 q",
            "\x1b[1;20H\x1b[48;2;200;200;0m\x1b[K\x1b[40m\x1b[H\x1b[1 q",
            "\x1b[1;20H\x1b[48;2;0;200;200m\x1b[K\x1b[40m\x1b[H\x1b[?25l"
        };
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 85;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 86;
        for (stage = 0u; stage < sizeof(frames) / sizeof(frames[0]); ++stage) {
            if (!WriteFile(output_handle, frames[stage], (DWORD)strlen(frames[stage]),
                &output_count, NULL)) return 87;
            if (!input_equals(input_handle, "n", 1u)) return 88;
        }
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--weight-colors") == 0) {
        DWORD mode;
        unsigned stage;
        static const char white_on_black[] = "\x1b[H\x1b[0m\x1b[2J\x1b[?25l\x1b[97;40mMMMMMMMMMM"
            "\x1b[1;20H\x1b[48;2;0;0;200m\x1b[K\x1b[1;1H";
        static const char black_on_white[] = "\x1b[H\x1b[0m\x1b[2J\x1b[?25l\x1b[30;107mMMMMMMMMMM"
            "\x1b[1;20H\x1b[48;2;0;200;0m\x1b[K\x1b[1;1H";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 81;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 82;
        for (stage = 0u; stage < 4u; ++stage) {
            const char *frame = stage % 2u == 0u ? white_on_black : black_on_white;
            if (!WriteFile(output_handle, frame, (DWORD)strlen(frame), &output_count, NULL)) return 83;
            if (!input_equals(input_handle, "n", 1u)) return 84;
        }
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "--contrast-colors") == 0 || strcmp(argv[1], "--reload-colors") == 0)) {
        DWORD mode;
        static const char frame[] = "\x1b[H\x1b[2J\x1b[?25l\x1b[38;2;32;32;32mMMMMMMMMMM"
            "\x1b[1;20H\x1b[48;2;0;0;200m\x1b[K\x1b[40m\x1b[1;1H";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 78;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL)) return 79;
        if (strcmp(argv[1], "--reload-colors") == 0) {
            if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
                (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
                ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 104;
            return input_equals(input_handle, "n", 1u) ? 0 : 105;
        }
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL)) return 80;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--line-drawing") == 0) {
        DWORD mode;
        static const char frame[] = "\x1b[H\x1b[2J\x1b(0lqqk\r\nx  x\r\nmqqj\x1b(B";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 75;
        if (!WriteFile(output_handle, frame, (DWORD)(sizeof(frame) - 1u), &output_count, NULL)) return 76;
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL)) return 77;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--queries") == 0) {
        DWORD mode;
        static const char queries[] = "\x1b[2;3H\x1b[6n\x1b[5n\x1b[?6n"
            "\x1b]4;1;#123456;1;?\x07\x1b]10;#abcdef;#010203;#2468ac\x1b\\\x1b]10;?;?;?\x1b\\"
            "\x1b]4;1;LightSkyBlue;1;?;2;rgbi:0.5/0.25/0.75;2;?\x07";
        /* The pinned passthrough runtime delivers these to ClearTTY's parser.
         * Match its existing private CPR contract (row/column, no page field). */
        static const char replies[] = "\x1b[2;3R\x1b[0n\x1b[?2;3R"
            "\x1b]4;1;rgb:1212/3434/5656\x07\x1b]10;rgb:abab/cdcd/efef\x1b\\"
            "\x1b]11;rgb:0101/0202/0303\x1b\\\x1b]12;rgb:2424/6868/acac\x1b\\"
            "\x1b]4;1;rgb:8787/cece/fafa\x07\x1b]4;2;rgb:bcbc/8989/e1e1\x07";
        static const char accepted[] = "\r\nqueries-ok";
        static const char input_ok[] = "\r\nquery-input-ok";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 67;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 68;
        if (!WriteFile(output_handle, queries, (DWORD)(sizeof(queries) - 1u), &output_count, NULL)) return 69;
        if (!input_equals(input_handle, replies, sizeof(replies) - 1u)) return 70;
        if (!WriteFile(output_handle, accepted, (DWORD)(sizeof(accepted) - 1u), &output_count, NULL)) return 71;
        if (!input_equals(input_handle, "typed", 5u)) return 72;
        if (!WriteFile(output_handle, input_ok, (DWORD)(sizeof(input_ok) - 1u), &output_count, NULL)) return 73;
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL)) return 74;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--keypad") == 0) {
        DWORD mode;
        static const char application[] = "\x1b=\x1b[H\x1b[42m\x1b[2Kkeypad-ready";
        static const char normal[] = "\x1b>\x1b[H\x1b[41m\x1b[2Kkeypad-normal";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 60;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 61;
        if (!WriteFile(output_handle, application, (DWORD)(sizeof(application) - 1u), &output_count, NULL)) return 62;
        if (!input_equals(input_handle, "\x1bOx\x1b[A", 6u)) return 63;
        if (!WriteFile(output_handle, normal, (DWORD)(sizeof(normal) - 1u), &output_count, NULL)) return 64;
        if (!input_equals(input_handle, "\x1b[A", 3u)) return 65;
        if (!WriteFile(output_handle, "\r\nkeypad-ok", 11u, &output_count, NULL)) return 66;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--special-window") == 0) {
        DWORD mode;
        static const char ready_keys[] = "\x1b[H\x1b[42m\x1b[2Kspecial-ready";
        static const char ready_alt[] = "\x1b[H\x1b[41m\x1b[2Kalt-ready";
        static const char functions[] = "\x1bOQ\x1bOR\x1bOS\x1b[15~\x1b[17~\x1b[18~"
            "\x1b[19~\x1b[20~\x1b[21~\x1b[23~\x1b[24~";
        static const char alt_keys[] = "\x1b[1;3A\x1b[15;3~";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 49;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 50;
        if (!WriteFile(output_handle, ready_keys, (DWORD)(sizeof(ready_keys) - 1u), &output_count, NULL)) return 51;
        if (!input_equals(input_handle, functions, sizeof(functions) - 1u)) return 52;
        if (!WriteFile(output_handle, ready_alt, (DWORD)(sizeof(ready_alt) - 1u), &output_count, NULL)) return 53;
        if (!input_equals(input_handle, alt_keys, sizeof(alt_keys) - 1u)) return 54;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--special-keys") == 0) {
        DWORD mode;
        static const char ready_keys[] = "\r\nspecial-ready";
        static const char received[] = "\r\nspecial-ok";
        static const char keys[] = "\x1b[1;2A\x1b[1;3B\x1b[1;5C\x1b[1;6D\x1b[1;7H\x1b[1;8F"
            "\x1b[2;2~\x1b[3;3~\x1b[5;5~\x1b[6;8~\x1b[1;5P\x1b[15;2~\x1b[24;8~\x1b[Z";
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 55;
        if (!WriteFile(output_handle, ready_keys, (DWORD)(sizeof(ready_keys) - 1u), &output_count, NULL)) return 56;
        if (!input_equals(input_handle, keys, sizeof(keys) - 1u)) return 57;
        if (!WriteFile(output_handle, received, (DWORD)(sizeof(received) - 1u), &output_count, NULL)) return 58;
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL)) return 59;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--cursor-keys") == 0) {
        DWORD mode;
        static const char application[] = "\x1b[?1h\x1b[H\x1b[42m\x1b[2Kcursor-ready";
        static const char normal[] = "\x1b[?1l\x1b[H\x1b[41m\x1b[2Knormal-ready";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 37;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 38;
        if (!WriteFile(output_handle, application, (DWORD)(sizeof(application) - 1u), &output_count, NULL)) return 39;
        if (!input_equals(input_handle, "\x1bOA\x1bOB\x1bOC\x1bOD\x1bOH\x1bOF", 18u)) return 40;
        if (!WriteFile(output_handle, normal, (DWORD)(sizeof(normal) - 1u), &output_count, NULL)) return 41;
        if (!input_equals(input_handle, "\x1b[A\x1b[B\x1b[C\x1b[D\x1b[H\x1b[F", 18u)) return 42;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--paste-capacity") == 0) {
        DWORD mode;
        static char expected[65535];
        static const char enabled[] = "\x1b[?2004h\r\ncapacity-ready";
        static const char accepted[] = "\r\ncapacity-ok";
        memcpy(expected, "\x1b[200~", 6u);
        memset(expected + 6u, 'x', sizeof(expected) - 12u);
        memcpy(expected + sizeof(expected) - 6u, "\x1b[201~", 6u);
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 43;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 44;
        if (!WriteFile(output_handle, enabled, (DWORD)(sizeof(enabled) - 1u), &output_count, NULL)) return 45;
        if (!input_equals(input_handle, expected, sizeof(expected))) return 46;
        if (!WriteFile(output_handle, accepted, (DWORD)(sizeof(accepted) - 1u), &output_count, NULL)) return 47;
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL)) return 48;
        return 0;
    }
    if (argc==2 && strcmp(argv[1],"--drop-session")==0) {
        DWORD mode;
        static const wchar_t expected[]=L"'C:\\a b\\\x4e2d\xd83d\xde00.png' 'C:\\it''s.txt'";
        static const char drop_ready[]="\x1b[?2004h\x1b]2;drop-ready\x07";
        static const char plain[]="\x1b[?2004l\x1b]2;drop-plain\x07";
        static const char complete[]="\x1b]2;drop-complete\x07";
        if (!SetConsoleCP(CP_UTF8) || !SetConsoleOutputCP(CP_UTF8)) return 200;
        if (!GetConsoleMode(output_handle,&mode) || !SetConsoleMode(output_handle,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 201;
        if (!GetConsoleMode(input_handle,&mode) || !SetConsoleMode(input_handle,
            (mode|ENABLE_VIRTUAL_TERMINAL_INPUT)&~(DWORD)(ENABLE_LINE_INPUT|ENABLE_ECHO_INPUT|ENABLE_PROCESSED_INPUT))) return 202;
        if (!WriteFile(output_handle,drop_ready,sizeof(drop_ready)-1u,&output_count,NULL)) return 203;
        if (!input_equals_wide(input_handle,L"\x1b[200~",6u) ||
            !input_equals_wide(input_handle,expected,sizeof(expected)/sizeof(*expected)-1u) ||
            !input_equals_wide(input_handle,L"\x1b[201~",6u)) return 204;
        if (!WriteFile(output_handle,plain,sizeof(plain)-1u,&output_count,NULL)) return 205;
        if (!input_equals_wide(input_handle,expected,sizeof(expected)/sizeof(*expected)-1u)) return 206;
        if (!WriteFile(output_handle,complete,sizeof(complete)-1u,&output_count,NULL)) return 207;
        if (!ReadFile(input_handle,input,(DWORD)sizeof(input),&input_count,NULL)) return 208;
        return 0;
    }
    if (argc==2 && strcmp(argv[1],"--unicode-input-local")==0)
        return console_input_characterize(input_handle,output_handle,true);
    if (argc==2 && strcmp(argv[1],"--unicode-input-transport")==0)
        return console_input_characterize(input_handle,output_handle,false);
    if (argc == 2 && strcmp(argv[1], "--input-modes") == 0) {
        DWORD mode;
        static const char enabled[] = "\x1b[?1;2004h\r\nmodes-ready";
        static const char disabled[] = "\x1b[?1;2004l\r\nnormal-ready";
        static const char paste[] = "\x1b[200~A\rB\xe4\xb8\xad\x1b[201~";
        if (!SetConsoleCP(CP_UTF8)) return 34;
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 23;
        if (!GetConsoleMode(input_handle, &mode) || !SetConsoleMode(input_handle,
            (mode | ENABLE_VIRTUAL_TERMINAL_INPUT) &
            ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT))) return 24;
        if (!WriteFile(output_handle, enabled, (DWORD)(sizeof(enabled) - 1u), &output_count, NULL)) return 25;
        if (!input_equals(input_handle, "typed", 5u)) return 26;
        if (!WriteFile(output_handle, "\r\ntyped-ok", 10u, &output_count, NULL)) return 35;
        if (!input_equals(input_handle, "\x1bOA", 3u)) return 27;
        if (!WriteFile(output_handle, "\r\narrow-ok", 10u, &output_count, NULL)) return 36;
        if (!input_equals(input_handle, paste, sizeof(paste) - 1u)) return 28;
        if (!WriteFile(output_handle, disabled, (DWORD)(sizeof(disabled) - 1u), &output_count, NULL)) return 29;
        if (!input_equals(input_handle, "\x1b[A", 3u)) return 30;
        if (!input_equals(input_handle, "plain", 5u)) return 31;
        if (!WriteFile(output_handle, "\r\ninput-modes-ok", 16u, &output_count, NULL)) return 32;
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL)) return 33;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--colors") == 0) {
        DWORD mode;
        static const char colors[] = "\x1b[H\x1b[2J\x1b[?25l"
            "\x1b[38;5;214;48;2;11;22;33mindexed"
            "\x1b[2;1H\x1b[38;2;18;52;86;48;5;21mtruecolor";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 18;
        if (!GetConsoleMode(input_handle, &mode) ||
            !SetConsoleMode(input_handle, mode & ~(DWORD)ENABLE_ECHO_INPUT)) return 19;
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL) ||
            input_count == 0u) return 20;
        if (!WriteFile(output_handle, colors, (DWORD)(sizeof(colors) - 1u), &output_count, NULL)) return 21;
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL)) return 22;
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--alternate") == 0) {
        DWORD mode;
        static const char enter[] = "\x1b[?1049h\x1b[Halternate-ready";
        static const char leave[] = "\x1b[?1049l\x1b[3;1Hprimary-restored";
        if (!GetConsoleMode(output_handle, &mode) ||
            !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 11;
        if (!GetConsoleMode(input_handle, &mode) ||
            !SetConsoleMode(input_handle, mode & ~(DWORD)ENABLE_ECHO_INPUT)) return 12;
        /* Handshakes keep both buffers observable despite ConPTY batching. */
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL) ||
            input_count == 0u) return 13;
        if (!WriteFile(output_handle, enter, (DWORD)(sizeof(enter) - 1u), &output_count, NULL)) return 14;
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL) ||
            input_count == 0u) return 15;
        if (!WriteFile(output_handle, leave, (DWORD)(sizeof(leave) - 1u), &output_count, NULL)) return 16;
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL)) return 17;
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "--history") == 0 || strcmp(argv[1], "--history-colors") == 0)) {
        char line[] = "history-0\r\n";
        unsigned index;
        bool colored = strcmp(argv[1], "--history-colors") == 0;
        if (colored) {
            DWORD mode;
            if (!GetConsoleMode(output_handle, &mode) ||
                !SetConsoleMode(output_handle, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) return 9;
        }
        /* One acknowledged line per input prevents a pseudoconsole repaint
         * batch from hiding intermediate rows from the integration observer. */
        for (index = 0u; index < 5u; ++index) {
            if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL) ||
                input_count == 0u) return 6;
            line[8] = (char)('0' + index);
            if (colored) {
                const char *color = (index & 1u) == 0u ? "\r\x1b[41m\x1b[2K" : "\r\x1b[42m\x1b[2K";
                if (!WriteFile(output_handle, color, (DWORD)strlen(color), &output_count, NULL) ||
                    !WriteFile(output_handle, line, 9u, &output_count, NULL) ||
                    !WriteFile(output_handle, "\x1b[0m\r\n", 6u, &output_count, NULL)) return 7;
            } else if (!WriteFile(output_handle, line, (DWORD)(sizeof(line) - 1u),
                                     &output_count, NULL)) return 7;
        }
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL)) return 8;
        return 0;
    }
    do {
        if (!ReadFile(input_handle, input, (DWORD)sizeof(input), &input_count, NULL))
            return (int)(10u + GetLastError());
    } while (input_count == 0u);
    if (!WriteFile(output_handle, prefix, (DWORD)(sizeof(prefix) - 1u),
                   &output_count, NULL) || output_count != sizeof(prefix) - 1u)
        return 4;
    if (!WriteFile(output_handle, input, input_count, &output_count, NULL) ||
        output_count != input_count) return 5;
    return 0;
}
