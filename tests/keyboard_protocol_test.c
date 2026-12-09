#include <cleartty/keyboard.h>
#include <tinytest.h>
#include "allocation_fixture.h"
#include <string.h>

suite("bounded Kitty keyboard flag stack") {
    static cleartty_keyboard_stack stack;
    before_each() { stack = (cleartty_keyboard_stack){0}; }
    it("restores nested modes and applies replace add and remove only to the current entry") {
        uint8_t flags = 99u;
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)0u);
        check_equal(cleartty_keyboard_set(&stack,3u,1u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_push(&stack,8u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_set(&stack,4u,2u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)12u);
        check_equal(cleartty_keyboard_push(&stack,31u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_pop(&stack,2u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)3u);
        check_equal(cleartty_keyboard_set(&stack,1u,3u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)2u);
        check_equal(cleartty_keyboard_pop(&stack,1u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)0u);
    }
    it("evicts the oldest entry at the exact protocol bound and never grows") {
        uint8_t flags;
        for (uint32_t i = 1u; i <= 16u; ++i) check_equal(cleartty_keyboard_push(&stack,i),CLEARTTY_OK);
        check_equal(stack.count,(uint8_t)16u);
        check_equal(cleartty_keyboard_push(&stack,17u),CLEARTTY_OK); check_equal(stack.count,(uint8_t)16u);
        check_equal(cleartty_keyboard_pop(&stack,15u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)2u);
        check_equal(cleartty_keyboard_pop(&stack,UINT32_MAX),CLEARTTY_OK);
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)0u);
        for (size_t i = 0u; i < sizeof(stack.entries); ++i) check_equal(stack.entries[i],(uint8_t)0u);
    }
    it("keeps independent value owners and zero-pop state") {
        check_equal(cleartty_keyboard_push(&stack,5u),CLEARTTY_OK);
        cleartty_keyboard_stack other = stack, before = stack;
        check_equal(cleartty_keyboard_set(&other,8u,1u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_pop(&stack,0u),CLEARTTY_OK);
        check_equal(memcmp(&stack,&before,sizeof(stack)),0);
        uint8_t flags;
        check_equal(cleartty_keyboard_current(&other,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)8u);
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)5u);
    }
    it("creates a zero logical base without inheriting unused storage") {
        memset(stack.entries,31,sizeof(stack.entries));
        check_equal(cleartty_keyboard_set(&stack,1u,2u),CLEARTTY_OK);
        uint8_t flags;
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)1u);
        check_equal(cleartty_keyboard_pop(&stack,1u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_set(&stack,1u,3u),CLEARTTY_OK);
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_OK); check_equal(flags,(uint8_t)0u);
    }
    it("rejects unknown flags modes and invalid state without publishing mutation") {
        check_equal(cleartty_keyboard_push(&stack,3u),CLEARTTY_OK);
        cleartty_keyboard_stack before = stack;
        check_equal(cleartty_keyboard_push(&stack,32u),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_keyboard_set(&stack,UINT32_MAX,1u),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_keyboard_set(&stack,1u,0u),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_keyboard_set(&stack,1u,4u),CLEARTTY_INVALID_ARGUMENT);
        check_equal(memcmp(&stack,&before,sizeof(stack)),0);
        stack.count = 17u; before = stack;
        uint8_t flags = 99u;
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_INVALID_STATE); check_equal(flags,(uint8_t)99u);
        check_equal(cleartty_keyboard_pop(&stack,UINT32_MAX),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_keyboard_push(&stack,1u),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_keyboard_set(&stack,1u,1u),CLEARTTY_INVALID_STATE);
        check_equal(memcmp(&stack,&before,sizeof(stack)),0);
        stack.count = 1u; stack.entries[0] = 32u;
        check_equal(cleartty_keyboard_current(&stack,&flags),CLEARTTY_INVALID_STATE);
        check_equal(cleartty_keyboard_current(NULL,&flags),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_keyboard_current(&stack,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_keyboard_set(NULL,0u,1u),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_keyboard_pop(NULL,0u),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_keyboard_push(NULL,0u),CLEARTTY_INVALID_ARGUMENT);
    }
}

static void keyboard_packet(uint32_t flags, const cleartty_keyboard_event *event, const char *expected) {
    char bytes[256]; memset(bytes,0x5a,sizeof(bytes));
    cleartty_keyboard_result measured, result;
    check_equal(cleartty_keyboard_measure(flags,event,&measured),CLEARTTY_OK);
    check_equal(measured.route,CLEARTTY_KBD_PACKET); check_equal(measured.length,strlen(expected));
    check_equal(cleartty_keyboard_encode(flags,event,bytes,sizeof(bytes),&result),CLEARTTY_OK);
    check_equal(result.route,CLEARTTY_KBD_PACKET); check_equal(result.length,measured.length);
    check_equal(bytes,expected); check_equal(bytes[result.length+1u],(char)0x5a);
}

suite("Kitty normalized event encoding") {
    static cleartty_keyboard_event event;
    before_each() { event = (cleartty_keyboard_event){.key = 'a',.type = CLEARTTY_KBD_PRESS}; }
    it("disambiguates Escape and control letters without changing the unshifted identity") {
        event.key = 27u; keyboard_packet(1u,&event,"\x1b[27u");
        event.key = 'a'; event.modifiers = CLEARTTY_KBD_CONTROL|CLEARTTY_KBD_SHIFT;
        keyboard_packet(1u,&event,"\x1b[97;6u");
        event.modifiers = 255u; keyboard_packet(1u,&event,"\x1b[97;256u");
    }
    it("uses shifted and base identities only when requested and applicable") {
        event.key = '='; event.shifted_key = '+'; event.base_key = '[';
        event.modifiers = CLEARTTY_KBD_CONTROL|CLEARTTY_KBD_SHIFT;
        keyboard_packet(5u,&event,"\x1b[61:43:91;6u");
        keyboard_packet(1u,&event,"\x1b[61;6u");
        event.modifiers = CLEARTTY_KBD_CONTROL;
        keyboard_packet(5u,&event,"\x1b[61::91;5u");
        event.base_key = '='; keyboard_packet(5u,&event,"\x1b[61;5u");
    }
    it("reports repeat and release only when requested and never attaches release text") {
        event.modifiers = CLEARTTY_KBD_SHIFT; event.text = vstr_from_cstr("A"); event.text_key = true;
        event.type = CLEARTTY_KBD_REPEAT;
        keyboard_packet(31u,&event,"\x1b[97;2:2;65u");
        keyboard_packet(29u,&event,"\x1b[97;2;65u");
        event.type = CLEARTTY_KBD_RELEASE;
        keyboard_packet(31u,&event,"\x1b[97;2:3u");
        cleartty_keyboard_result result;
        check_equal(cleartty_keyboard_measure(29u,&event,&result),CLEARTTY_OK);
        check_equal(result.route,CLEARTTY_KBD_SUPPRESS); check_equal(result.length,(size_t)0u);
    }
    it("retains press classification after modifiers change before release") {
        event.type = CLEARTTY_KBD_RELEASE; event.text_key = true;
        cleartty_keyboard_result result;
        check_equal(cleartty_keyboard_measure(3u,&event,&result),CLEARTTY_OK);
        check_equal(result.route,CLEARTTY_KBD_SUPPRESS);
        event.text_key = false; /* The original press was Ctrl+A; Ctrl is now up. */
        keyboard_packet(3u,&event,"\x1b[97;1:3u");
    }
    it("reports associated multi-scalar Unicode and unknown-key IME commits") {
        event.text_key = true; event.text = vstr_from_cstr("A\xcc\x81\xe4\xb8\xad\xf0\x9f\x98\x80");
        keyboard_packet(24u,&event,"\x1b[97;1;65:769:20013:128512u");
        event.key = 0u; event.text = vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80");
        keyboard_packet(24u,&event,"\x1b[0;1;20013:128512u");
        keyboard_packet(8u,&event,"\x1b[0u");
    }
    for (uint32_t flags = 0u; flags <= 31u; ++flags) {
    it("keeps ordinary text on its negotiated route flags=%u",flags) {
        event.text = vstr_from_cstr("a"); event.text_key = true;
        cleartty_keyboard_result result;
        check_equal(cleartty_keyboard_measure(flags,&event,&result),CLEARTTY_OK);
        check_equal(result.route,(flags & CLEARTTY_KBD_ALL) != 0u ? CLEARTTY_KBD_PACKET : CLEARTTY_KBD_LEGACY);
        event.type = CLEARTTY_KBD_RELEASE; event.text = (vstr){0};
        check_equal(cleartty_keyboard_measure(flags,&event,&result),CLEARTTY_OK);
        check_equal(result.route,(flags & (CLEARTTY_KBD_ALL|CLEARTTY_KBD_EVENTS)) == (CLEARTTY_KBD_ALL|CLEARTTY_KBD_EVENTS) ?
            CLEARTTY_KBD_PACKET : CLEARTTY_KBD_SUPPRESS);
    }
    }
    static const uint32_t reserved[] = {13u,9u,127u};
    for (size_t i = 0u; i < 3u; ++i) {
    it("preserves reserved control behavior until report-all key=%u",reserved[i]) {
        event.key = reserved[i]; event.modifiers = CLEARTTY_KBD_CONTROL|CLEARTTY_KBD_ALT|CLEARTTY_KBD_SHIFT;
        cleartty_keyboard_result result;
        check_equal(cleartty_keyboard_measure(7u,&event,&result),CLEARTTY_OK); check_equal(result.route,CLEARTTY_KBD_LEGACY);
        event.type = CLEARTTY_KBD_RELEASE;
        check_equal(cleartty_keyboard_measure(7u,&event,&result),CLEARTTY_OK); check_equal(result.route,CLEARTTY_KBD_SUPPRESS);
        check_equal(cleartty_keyboard_measure(15u,&event,&result),CLEARTTY_OK); check_equal(result.route,CLEARTTY_KBD_PACKET);
    }
    }
    it("reports modifier transitions and the exact post-transition modifier bits") {
        event.key = 57442u; event.modifiers = CLEARTTY_KBD_CONTROL;
        keyboard_packet(10u,&event,"\x1b[57442;5u");
        event.type = CLEARTTY_KBD_RELEASE; event.modifiers = 0u;
        keyboard_packet(10u,&event,"\x1b[57442;1:3u");
        cleartty_keyboard_result result;
        check_equal(cleartty_keyboard_measure(3u,&event,&result),CLEARTTY_OK); check_equal(result.route,CLEARTTY_KBD_SUPPRESS);
    }
    static const struct { uint32_t key; const char *packet; } functional[] = {
        {57348u,"\x1b[2~"},{57349u,"\x1b[3~"},{57350u,"\x1b[D"},{57351u,"\x1b[C"},
        {57352u,"\x1b[A"},{57353u,"\x1b[B"},{57354u,"\x1b[5~"},{57355u,"\x1b[6~"},
        {57356u,"\x1b[H"},{57357u,"\x1b[F"},{57364u,"\x1b[P"},{57365u,"\x1b[Q"},
        {57366u,"\x1b[13~"},{57367u,"\x1b[S"},{57368u,"\x1b[15~"},{57369u,"\x1b[17~"},
        {57370u,"\x1b[18~"},{57371u,"\x1b[19~"},{57372u,"\x1b[20~"},{57373u,"\x1b[21~"},
        {57374u,"\x1b[23~"},{57375u,"\x1b[24~"},{57376u,"\x1b[57376u"},
        {57398u,"\x1b[57398u"},{57399u,"\x1b[57399u"},{57427u,"\x1b[E"},{57440u,"\x1b[57440u"}
    };
    for (size_t i = 0u; i < sizeof(functional)/sizeof(*functional); ++i) {
    it("uses canonical functional forms without CPR ambiguity key=%u",functional[i].key) {
        event.key = functional[i].key; keyboard_packet(31u,&event,functional[i].packet);
    }
    }
    it("retains functional parameters for modified and repeated events") {
        event.key = 57352u; event.modifiers = CLEARTTY_KBD_SHIFT|CLEARTTY_KBD_ALT; event.type = CLEARTTY_KBD_REPEAT;
        keyboard_packet(3u,&event,"\x1b[1;4:2A");
        event.key = 57366u; event.type = CLEARTTY_KBD_RELEASE;
        keyboard_packet(3u,&event,"\x1b[13;4:3~");
        event.key = 57399u; event.modifiers = CLEARTTY_KBD_NUM_LOCK; event.type = CLEARTTY_KBD_PRESS;
        keyboard_packet(1u,&event,"\x1b[57399;129u");
    }
    it("leaves unenhanced routing and non-packet storage untouched") {
        char bytes[16]; memset(bytes,0x5a,sizeof(bytes));
        cleartty_keyboard_result result;
        for (uint32_t flags = 0u; flags < 8u; flags += 2u) {
            check_equal(cleartty_keyboard_encode(flags,&event,bytes,sizeof(bytes),&result),CLEARTTY_OK);
            check_equal(result.route,CLEARTTY_KBD_LEGACY); check_equal(result.length,(size_t)0u);
        }
        for (size_t i = 0u; i < sizeof(bytes); ++i) check_equal(bytes[i],(char)0x5a);
    }
    it("admits the exact packet buffer and refuses one missing terminator byte before writing") {
        event.key = 27u; char bytes[7]; memset(bytes,0x5a,sizeof(bytes));
        cleartty_keyboard_result result = {CLEARTTY_KBD_SUPPRESS,99u};
        check_equal(cleartty_keyboard_encode(1u,&event,bytes,5u,&result),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(result.route,CLEARTTY_KBD_SUPPRESS); check_equal(result.length,(size_t)99u);
        for (size_t i = 0u; i < sizeof(bytes); ++i) check_equal(bytes[i],(char)0x5a);
        check_equal(cleartty_keyboard_encode(1u,&event,bytes,6u,&result),CLEARTTY_OK);
        check_equal(bytes,"\x1b[27u"); check_equal(bytes[6],(char)0x5a);
    }
    for (unsigned invalid = 0u; invalid < 13u; ++invalid) {
    it("rejects invalid events before output or result mutation variant=%u",invalid) {
        uint32_t flags = 31u; cleartty_status expected = CLEARTTY_INVALID_ARGUMENT;
        switch (invalid) {
        case 0u: flags = 32u; break;
        case 1u: event.modifiers = 256u; break;
        case 2u: event.type = (cleartty_keyboard_event_type)0; break;
        case 3u: event.key = 0x110000u; break;
        case 4u: event.shifted_key = 0xd800u; break;
        case 5u: event.text = (vstr){NULL,1u}; break;
        case 6u: event.text = vstr_from_cstr("\xc0\xaf"); expected = CLEARTTY_INVALID_DATA; break;
        case 7u: event.text = vstr_from_cstr("\xc2\x85"); expected = CLEARTTY_INVALID_DATA; break;
        case 8u: event.text = vstr_from_cstr("\n"); expected = CLEARTTY_INVALID_DATA; break;
        case 9u: event.key = 0u; expected = CLEARTTY_INVALID_DATA; break;
        case 10u: event.key = 0u; event.text = vstr_from_cstr("a"); event.type = CLEARTTY_KBD_RELEASE;
            expected = CLEARTTY_INVALID_DATA; break;
        case 11u: event.key = 1u; expected = CLEARTTY_INVALID_DATA; break;
        default: event.key = 57352u; event.text = vstr_from_cstr("A"); expected = CLEARTTY_INVALID_DATA; break;
        }
        char bytes[128]; memset(bytes,0x5a,sizeof(bytes));
        cleartty_keyboard_result result = {CLEARTTY_KBD_SUPPRESS,99u};
        check_equal(cleartty_keyboard_encode(flags,&event,bytes,sizeof(bytes),&result),expected);
        check_equal(result.route,CLEARTTY_KBD_SUPPRESS); check_equal(result.length,(size_t)99u);
        for (size_t i = 0u; i < sizeof(bytes); ++i) check_equal(bytes[i],(char)0x5a);
    }
    }
    it("bounds decimal text expansion at the existing native input packet limit") {
        static char text[21844], bytes[65536];
        memset(text,'A',sizeof(text)); memset(bytes,0x5a,sizeof(bytes));
        event.key = 0u; event.text = vstr_from_buf(text,21843u); event.text_key = true;
        cleartty_keyboard_result result;
        check_equal(cleartty_keyboard_encode(24u,&event,bytes,sizeof(bytes),&result),CLEARTTY_OK);
        check_equal(result.length,(size_t)65535u); check_equal(bytes[65534],(char)'u');
        check_equal(bytes[65535],(char)'\0'); check_equal(memcmp(bytes,"\x1b[0;1;65:65",11u),0);
        memset(bytes,0x5a,sizeof(bytes)); event.text = vstr_from_buf(text,sizeof(text));
        result = (cleartty_keyboard_result){CLEARTTY_KBD_SUPPRESS,99u};
        check_equal(cleartty_keyboard_encode(24u,&event,bytes,sizeof(bytes),&result),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(result.route,CLEARTTY_KBD_SUPPRESS); check_equal(result.length,(size_t)99u);
        for (size_t i = 0u; i < sizeof(bytes); ++i) check_equal(bytes[i],(char)0x5a);
    }
}

suite("owned normalized keyboard packet batch") {
    static allocation_probe memory;
    static cleartty_owned_bytes packet;
    static cleartty_keyboard_result result;
    static cleartty_keyboard_event event;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX,.failure = STL_OUT_OF_MEMORY};
        packet = (cleartty_owned_bytes){0};
        result = (cleartty_keyboard_result){CLEARTTY_KBD_SUPPRESS,99u};
        event = (cleartty_keyboard_event){.key = 'a',.shifted_key = 'A',.base_key = 'a',
            .modifiers = CLEARTTY_KBD_SHIFT,.type = CLEARTTY_KBD_PRESS,.text_key = true,
            .text = vstr_from_cstr("A")};
    }
    after_each() {
        cleartty_owned_bytes_destroy(&packet);
        check_equal(memory.used,(size_t)0u);
        check_equal(memory.live,(size_t)0u);
    }
    it("owns one exact batch and distinguishes initial press from native repeats") {
        const char *expected = "\x1b[97:65;2;65u\x1b[97:65;2:2;65u\x1b[97:65;2:2;65u";
        check_equal(cleartty_keyboard_encode_batch(allocation_probe_allocator(&memory),31u,&event,3u,
                                             &packet,&result),CLEARTTY_OK);
        check_equal(result.route,CLEARTTY_KBD_PACKET);
        check_equal(result.length,strlen(expected));
        check_equal(packet.bytes.len,result.length);
        check_equal(packet.bytes.data,expected);
        check_equal(memory.calls,(size_t)1u);
        check_equal(memory.used,result.length+1u);
        check_equal(packet.allocator.context,&memory);
    }
    it("keeps already repeated keys and standalone commits on their canonical route") {
        event.type = CLEARTTY_KBD_REPEAT;
        check_equal(cleartty_keyboard_encode_batch(allocation_probe_allocator(&memory),31u,&event,2u,
                                             &packet,&result),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[97:65;2:2;65u\x1b[97:65;2:2;65u");
        cleartty_owned_bytes_destroy(&packet);
        event = (cleartty_keyboard_event){.type = CLEARTTY_KBD_PRESS,.text_key = true,
            .text = vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80")};
        check_equal(cleartty_keyboard_encode_batch(allocation_probe_allocator(&memory),31u,&event,2u,
                                             &packet,&result),CLEARTTY_OK);
        check_equal(packet.bytes.data,"\x1b[0;1;20013:128512u\x1b[0;1;20013:128512u");
    }
    it("returns explicit legacy and suppressed routes without allocating or writing text") {
        check_equal(cleartty_keyboard_encode_batch(allocation_probe_allocator(&memory),3u,&event,2u,
                                             &packet,&result),CLEARTTY_OK);
        check_equal(result.route,CLEARTTY_KBD_LEGACY);
        check_equal(result.length,(size_t)0u);
        event.type = CLEARTTY_KBD_RELEASE;
        event.text = (vstr){0};
        check_equal(cleartty_keyboard_encode_batch(allocation_probe_allocator(&memory),3u,&event,1u,
                                             &packet,&result),CLEARTTY_OK);
        check_equal(result.route,CLEARTTY_KBD_SUPPRESS);
        check_null(packet.bytes.data);
        check_equal(memory.calls,(size_t)0u);
    }
    it("rejects aggregate capacity and allocator failure without publishing a partial packet") {
        check_equal(cleartty_keyboard_encode_batch(allocation_probe_allocator(&memory),31u,&event,65535u,
                                             &packet,&result),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)0u);
        check_equal(result.length,(size_t)99u);
        check_null(packet.bytes.data);
        memory.fail_at = 1u;
        check_equal(cleartty_keyboard_encode_batch(allocation_probe_allocator(&memory),31u,&event,2u,
                                             &packet,&result),CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls,(size_t)1u);
        check_equal(result.route,CLEARTTY_KBD_SUPPRESS);
        check_equal(result.length,(size_t)99u);
        check_null(packet.bytes.data);
        check_equal(memory.live,(size_t)0u);
    }
}
