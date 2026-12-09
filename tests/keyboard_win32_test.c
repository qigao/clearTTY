#include "../src/apprt/win32/keyboard_win32.h"
#include <tinytest.h>
#include "allocation_fixture.h"
#include <string.h>

typedef struct key_fixture {
    BYTE state[256];
    wchar_t actual[64], plain[64], shifted[64], alt[64];
    int count, plain_count, shift_count, alt_count, cancel_count;
    size_t reads, probes, writes, breaks, maps;
    bool state_ok, layout_ok;
} key_fixture;
static key_fixture f;
static BOOL WINAPI key_state(PBYTE out) {
    ++f.reads; if (!f.state_ok) return FALSE; memcpy(out,f.state,256u); return TRUE;
}
static HKL WINAPI key_layout(DWORD thread) { (void)thread; return f.layout_ok ? (HKL)(ULONG_PTR)1u : NULL; }
static UINT WINAPI key_map(UINT key, UINT kind, HKL layout) {
    (void)layout; ++f.maps;
    if (kind == MAPVK_VSC_TO_VK_EX) return key == 0x36u ? VK_RSHIFT : VK_LSHIFT;
    return kind == MAPVK_VK_TO_VSC ? 0x39u : 0u;
}
static int WINAPI key_translate(UINT key, UINT scan, const BYTE *state, LPWSTR out, int capacity, UINT flags, HKL layout) {
    (void)scan; (void)layout; int count; const wchar_t *text;
    if (flags == 4u) {
        ++f.probes; bool shift = (state[VK_SHIFT]&0x80u) != 0u;
        count = shift ? f.shift_count : f.plain_count; text = shift ? f.shifted : f.plain;
    } else if (flags == 2u) { ++f.breaks; count = f.alt_count; text = f.alt; }
    else { ++f.writes; count = key == VK_SPACE ? f.cancel_count : f.count; text = f.actual; }
    if (count > 0 && count <= capacity) memcpy(out,text,(size_t)count*sizeof(wchar_t));
    return count;
}
static const win32_keyboard_api api = {key_state,key_layout,key_translate,key_map};
static LPARAM key_detail(UINT scan, UINT count, bool repeat, bool up) {
    ULONG_PTR value = count|((ULONG_PTR)scan<<16u);
    if (repeat || up) value |= (ULONG_PTR)1u<<30u;
    if (up) value |= (ULONG_PTR)1u<<31u;
    return (LPARAM)value;
}

suite("native Win32 keyboard normalization") {
    static win32_keyboard keyboard;
    static cleartty_vt_input_modes modes;
    static cleartty_owned_bytes packet;
    static allocation_probe memory;
    static bool handled;
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        keyboard = (win32_keyboard){0}; modes = (cleartty_vt_input_modes){.keyboard_flags = 31u};
        f = (key_fixture){.state_ok = true,.layout_ok = true,.count = 1,.plain_count = 1,.shift_count = 1,.cancel_count = 1};
        f.actual[0] = f.plain[0] = L'a'; f.shifted[0] = L'A'; packet = (cleartty_owned_bytes){0}; handled = false;
    }
    after_each() { cleartty_owned_bytes_destroy(&packet); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u); }
    it("serializes a whole repeat batch with one stateful translation then matches release") {
        f.state[VK_SHIFT] = 0x80u; f.actual[0] = L'A';
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',key_detail(30u,3u,false,false),&packet,&handled),CLEARTTY_OK);
        check_true(handled); check_equal(packet.bytes.data,"\x1b[97:65;2;65u\x1b[97:65;2:2;65u\x1b[97:65;2:2;65u");
        check_equal(f.writes,(size_t)1u); check_equal(f.probes,(size_t)2u);
        cleartty_owned_bytes_destroy(&packet); packet = (cleartty_owned_bytes){0};
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYUP,'A',key_detail(30u,1u,false,true),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[97:65;2:3u"); check_equal(f.writes,(size_t)1u);
    }
    it("retains non-text classification when Control is released first") {
        modes.keyboard_flags = 3u; f.state[VK_CONTROL] = 0x80u; f.actual[0] = 1u;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',key_detail(30u,1u,false,false),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[97;5u"); cleartty_owned_bytes_destroy(&packet); packet = (cleartty_owned_bytes){0}; f.state[VK_CONTROL] = 0u;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYUP,'A',key_detail(30u,1u,false,true),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[97;1:3u");
    }
    it("uses real layout identity and PC-101 alternate without ASCII substitution") {
        f.plain[0] = f.actual[0] = (wchar_t)0x0444u;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',key_detail(30u,1u,false,false),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[1092::97;1;1092u"); check_equal(f.maps,(size_t)0u);
    }
    it("preserves AltGr text and consumed modifiers through release") {
        f.plain[0] = L'e'; f.actual[0] = (wchar_t)0x20acu;
        f.state[VK_CONTROL] = f.state[VK_MENU] = f.state[VK_RMENU] = 0x80u;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'E',key_detail(18u,1u,false,false),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[101;1;8364u"); cleartty_owned_bytes_destroy(&packet); packet = (cleartty_owned_bytes){0};
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYUP,'E',key_detail(18u,1u,false,true),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[101;1:3u");
    }
    it("preserves native dead-key state and commits composed text without guessing identity") {
        modes.keyboard_flags = 24u; f.count = f.plain_count = -1;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,VK_OEM_6,key_detail(27u,1u,false,false),&packet,&handled),CLEARTTY_OK);
        check_null(packet.bytes.data); check_true(keyboard.dead); size_t probes = f.probes;
        f.count = 1; f.actual[0] = (wchar_t)0x00eau;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'E',key_detail(18u,1u,false,false),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[0;1;234u"); check_false(keyboard.dead); check_equal(f.probes,probes);
    }
    it("cancels pending composition once without emitting input or resetting failure") {
        keyboard.dead = keyboard.failed = true; keyboard.layout = (HKL)(ULONG_PTR)1u; keyboard.slots[30].active = true;
        check_equal(win32_keyboard_cancel(&keyboard,&api),CLEARTTY_OK);
        check_equal(f.writes,(size_t)1u); check_false(keyboard.dead); check_false(keyboard.slots[30].active); check_true(keyboard.failed);
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',1,&packet,&handled),CLEARTTY_INVALID_STATE);
        check_equal(f.writes,(size_t)1u);
    }
    for (unsigned scenario=0u;scenario<3u;++scenario) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("cleans every selected conversion encoding and join refusal scenario=%u capacity=%u",scenario,capacity) {
        UINT message=WM_KEYDOWN,key='A'; LPARAM detail=key_detail(30u,2u,false,false);
        if (scenario==0u) { f.state[VK_SHIFT]=0x80u; f.actual[0]=L'A'; }
        else if (scenario==1u) modes.keyboard_flags=0u;
        else {
            f.count=0; f.state[VK_MENU]=f.state[VK_LMENU]=0x80u;
            check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_SYSKEYDOWN,VK_MENU,key_detail(0x38u,1u,false,false),&packet,&handled),CLEARTTY_OK);
            cleartty_owned_bytes_destroy(&packet);
            check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_SYSKEYDOWN,VK_NUMPAD1,key_detail(0x4fu,1u,false,false),&packet,&handled),CLEARTTY_OK);
            cleartty_owned_bytes_destroy(&packet);
            f.state[VK_MENU]=f.state[VK_LMENU]=0u; f.alt_count=1; f.alt[0]=(wchar_t)0x00e9u;
            message=WM_SYSKEYUP; key=VK_MENU; detail=key_detail(0x38u,1u,false,true);
        }
        check_equal(memory.used,(size_t)0u);
        win32_keyboard prepared=keyboard; key_fixture provider=f;
        memory.calls=0u;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,message,key,detail,&packet,&handled),CLEARTTY_OK);
        size_t points=memory.calls; check_equal(points,scenario==1u?(size_t)2u:(size_t)4u);
        cleartty_owned_bytes_destroy(&packet); check_equal(memory.used,(size_t)0u);
        for (size_t point=1u;point<=points;++point) {
            keyboard=prepared; f=provider; handled=false;
            memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,message,key,detail,&packet,&handled),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_true(keyboard.failed); check_false(handled); check_null(packet.bytes.data);
            check_equal(memory.calls,point); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
            size_t native=f.writes+f.probes+f.breaks;
            check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,message,key,detail,&packet,&handled),CLEARTTY_INVALID_STATE);
            check_equal(f.writes+f.probes+f.breaks,native); check_equal(memory.calls,point);
        }
    }
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("charges overlapping raw conversion and encoded repeat batch short=%u",short_limit) {
        modes.keyboard_flags=0u; memory.limit=5u-short_limit;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',key_detail(30u,2u,false,false),&packet,&handled),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        if (short_limit==0u) { check_equal(packet.bytes.data,"aa"); check_equal(memory.peak,(size_t)5u); check_equal(memory.used,(size_t)3u); }
        else { check_null(packet.bytes.data); check_true(keyboard.failed); check_equal(memory.used,(size_t)0u); }
    }
    }
    it("rejects invalid allocator and occupied packet before native translation") {
        stl_allocator absent={0};
        check_equal(win32_keyboard_process(absent,&keyboard,&api,&modes,WM_KEYDOWN,'A',1,&packet,&handled),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&memory),vstr_from_cstr("kept"),4u,&packet),CLEARTTY_OK);
        const char *identity=packet.bytes.data;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',1,&packet,&handled),CLEARTTY_INVALID_ARGUMENT);
        check_true(packet.bytes.data==identity); check_equal(f.reads,(size_t)0u); check_false(keyboard.failed);
    }
    it("commits Alt numeric text on Alt release before the modifier release") {
        f.count = 0; f.state[VK_MENU] = f.state[VK_LMENU] = 0x80u;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_SYSKEYDOWN,VK_MENU,key_detail(0x38u,1u,false,false),&packet,&handled),CLEARTTY_OK);
        cleartty_owned_bytes_destroy(&packet); packet = (cleartty_owned_bytes){0};
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_SYSKEYDOWN,VK_NUMPAD1,key_detail(0x4fu,1u,false,false),&packet,&handled),CLEARTTY_OK);
        check_true(keyboard.alt_numeric); cleartty_owned_bytes_destroy(&packet); packet = (cleartty_owned_bytes){0};
        f.state[VK_MENU] = f.state[VK_LMENU] = 0u; f.alt_count = 1; f.alt[0] = (wchar_t)0x00e9u;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_SYSKEYUP,VK_MENU,key_detail(0x38u,1u,false,true),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[0;1;233u\x1b[57443;1:3u"); check_equal(f.breaks,(size_t)1u);
    }
    it("keeps legacy text on one translation owner without fabricating identity") {
        modes.keyboard_flags = 0u; f.actual[0] = L'A';
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',key_detail(30u,2u,false,false),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"AA"); check_equal(f.probes,(size_t)0u); check_equal(f.writes,(size_t)1u);
    }
    it("honors system Alt context and delegates Alt F4 without translating it") {
        LPARAM detail = key_detail(30u,1u,false,false)|((LPARAM)1u<<29u);
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_SYSKEYDOWN,'A',detail,&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[97;3;97u"); cleartty_owned_bytes_destroy(&packet); packet = (cleartty_owned_bytes){0};
        size_t writes = f.writes;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_SYSKEYDOWN,VK_F4,detail,&packet,&handled),CLEARTTY_OK);
        check_false(handled); check_null(packet.bytes.data); check_equal(f.writes,writes);
    }
    it("reports keypad Enter distinctly and uses current lock bits for its release") {
        f.count = 1; f.actual[0] = L'\r';
        LPARAM detail = key_detail(28u,1u,false,false)|((LPARAM)1u<<24u);
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,VK_RETURN,detail,&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[57414u"); cleartty_owned_bytes_destroy(&packet); packet = (cleartty_owned_bytes){0};
        f.state[VK_CAPITAL] = f.state[VK_NUMLOCK] = 1u;
        detail = key_detail(28u,1u,false,true)|((LPARAM)1u<<24u);
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYUP,VK_RETURN,detail,&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[57414;193:3u");
    }
    it("delegates IME-owned virtual keys without reading or changing translation state") {
        const UINT keys[] = {VK_PROCESSKEY,VK_PACKET};
        for (size_t i = 0u; i < sizeof(keys)/sizeof(*keys); ++i) {
            check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,keys[i],1,&packet,&handled),CLEARTTY_OK);
            check_false(handled); check_null(packet.bytes.data);
        }
        check_equal(f.reads,(size_t)0u); check_equal(f.writes,(size_t)0u);
    }
    it("filters unpaired releases and cancels records on context loss") {
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYUP,'A',key_detail(30u,1u,false,true),&packet,&handled),CLEARTTY_OK);
        check_null(packet.bytes.data);
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',key_detail(30u,1u,false,false),&packet,&handled),CLEARTTY_OK);
        cleartty_owned_bytes_destroy(&packet); packet = (cleartty_owned_bytes){0}; check_equal(win32_keyboard_cancel(&keyboard,&api),CLEARTTY_OK);
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYUP,'A',key_detail(30u,1u,false,true),&packet,&handled),CLEARTTY_OK);
        check_null(packet.bytes.data);
    }
    it("admits the exact raw repeat limit and rejects encoded overflow before publication") {
        modes.keyboard_flags = 0u;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',key_detail(30u,65535u,false,false),&packet,&handled),CLEARTTY_OK);
        check_equal(packet.bytes.len,(size_t)65535u); cleartty_owned_bytes_destroy(&packet); packet = (cleartty_owned_bytes){0};
        modes.keyboard_flags = 31u; handled = false;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',key_detail(30u,65535u,false,false),&packet,&handled),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(packet.bytes.data); check_false(handled); check_true(keyboard.failed);
    }
    for (unsigned failure = 0u; failure < 4u; ++failure) {
    it("propagates native and Unicode errors without retry or legacy substitution variant=%u",failure) {
        if (failure == 0u) f.state_ok = false;
        if (failure == 1u) f.layout_ok = false;
        if (failure == 2u) f.count = 65;
        if (failure == 3u) f.actual[0] = (wchar_t)0xd800u;
        cleartty_status expected = failure < 2u ? CLEARTTY_DEPENDENCY_ERROR : failure == 2u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_INVALID_DATA;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',key_detail(30u,1u,false,false),&packet,&handled),expected);
        check_null(packet.bytes.data); check_false(handled); check_true(keyboard.failed); size_t calls = f.reads;
        check_equal(win32_keyboard_process(allocation_probe_allocator(&memory),&keyboard,&api,&modes,WM_KEYDOWN,'A',1,&packet,&handled),CLEARTTY_INVALID_STATE);
        check_equal(f.reads,calls);
    }
    }
}
