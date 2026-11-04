#include <cleartty/vi_input.h>
#include <tinytest.h>

typedef struct vi_motion_case { uint32_t scalar; gty_text_motion motion; bool counted; } vi_motion_case;
static const vi_motion_case motions[] = {
    {'h',GTY_TEXT_LEFT,true},{'j',GTY_TEXT_DOWN,true},{'k',GTY_TEXT_UP,true},{'l',GTY_TEXT_RIGHT,true},
    {'0',GTY_TEXT_LINE_FIRST,false},{'$',GTY_TEXT_LINE_LAST,false},{'^',GTY_TEXT_FIRST_NONBLANK,false},
    {'w',GTY_TEXT_WORD_NEXT,true},{'b',GTY_TEXT_WORD_PREVIOUS,true},{'e',GTY_TEXT_WORD_END,true},
    {'W',GTY_TEXT_BIG_WORD_NEXT,true},{'B',GTY_TEXT_BIG_WORD_PREVIOUS,true},{'E',GTY_TEXT_BIG_WORD_END,true},
    {'H',GTY_TEXT_VIEW_HIGH,false},{'M',GTY_TEXT_VIEW_MIDDLE,false},{'L',GTY_TEXT_VIEW_LOW,false},{'G',GTY_TEXT_HISTORY_LAST,false}
};
suite("bounded Vi command input") {
    static gty_vi_input state;
    static gty_vi_command command;
    before_each() { state = (gty_vi_input){0}; command = (gty_vi_command){.kind=GTY_VI_COPY,.repeat=42u}; }
    for (size_t i = 0u; i < sizeof(motions)/sizeof(*motions); ++i) {
    it("maps translated motion U+%04X to its existing Screen query",motions[i].scalar) {
        check_equal(gty_vi_text(&state,motions[i].scalar,&command),GTY_OK);
        check_equal(command.kind,GTY_VI_BROWSE); check_equal(command.request.operation,GTY_BROWSE_MOVE);
        check_equal(command.request.motion,motions[i].motion); check_equal(command.request.count,1u);
        if (motions[i].counted) {
            check_equal(gty_vi_text(&state,'2',&command),GTY_OK); check_equal(command.kind,GTY_VI_NONE);
            check_equal(gty_vi_text(&state,'0',&command),GTY_OK);
            check_equal(gty_vi_text(&state,motions[i].scalar,&command),GTY_OK); check_equal(command.request.count,20u);
        }
        check_equal(state.count,0u); check_equal(state.pending,(uint8_t)0u);
    }
    }
    it("supports gg and iw without replaying unmatched prefix text") {
        check_equal(gty_vi_text(&state,'g',&command),GTY_OK); check_equal(command.kind,GTY_VI_NONE);
        check_equal(gty_vi_text(&state,'g',&command),GTY_OK); check_equal(command.request.motion,GTY_TEXT_HISTORY_FIRST);
        check_equal(gty_vi_text(&state,'i',&command),GTY_OK); check_equal(command.kind,GTY_VI_NONE);
        check_equal(gty_vi_text(&state,'w',&command),GTY_OK); check_equal(command.request.operation,GTY_BROWSE_SELECT); check_equal(command.request.unit,GTY_SELECT_WORD);
        check_equal(gty_vi_text(&state,'g',&command),GTY_OK);
        check_equal(gty_vi_text(&state,'j',&command),GTY_OK); check_equal(command.kind,GTY_VI_NONE);
        check_equal(gty_vi_text(&state,'j',&command),GTY_OK); check_equal(command.request.motion,GTY_TEXT_DOWN);
        check_equal(gty_vi_text(&state,'i',&command),GTY_OK);
        check_equal(gty_vi_text(&state,'2',&command),GTY_OK); check_equal(command.kind,GTY_VI_NONE); check_equal(state.pending,(uint8_t)0u);
    }
    it("keeps the maximum count exact and rejects an overflowing whole command") {
        const char *maximum = "65535";
        for (size_t i = 0u; maximum[i] != '\0'; ++i) check_equal(gty_vi_text(&state,(uint32_t)maximum[i],&command),GTY_OK);
        check_equal(gty_vi_text(&state,'j',&command),GTY_OK); check_equal(command.request.count,65535u);
        const char *excess = "655360000000000000000000";
        for (size_t i = 0u; excess[i] != '\0'; ++i) check_equal(gty_vi_text(&state,(uint32_t)excess[i],&command),GTY_OK);
        check_true(state.rejected_count); check_equal(command.kind,GTY_VI_NONE);
        check_equal(gty_vi_text(&state,'j',&command),GTY_OK); check_equal(command.kind,GTY_VI_NONE); check_false(state.rejected_count);
        check_equal(gty_vi_text(&state,'j',&command),GTY_OK); check_equal(command.request.count,1u);
    }
    it("selects character line and block units and distinguishes explicit exit and Escape") {
        check_equal(gty_vi_text(&state,'v',&command),GTY_OK); check_equal(command.request.unit,GTY_SELECT_CHARACTER);
        check_equal(gty_vi_text(&state,'V',&command),GTY_OK); check_equal(command.request.unit,GTY_SELECT_LINE);
        check_true(gty_vi_key(&state,'V',GTY_MOD_CONTROL,&command)); check_equal(command.request.unit,GTY_SELECT_RECTANGLE);
        check_equal(gty_vi_text(&state,'y',&command),GTY_OK); check_equal(command.kind,GTY_VI_COPY);
        check_equal(gty_vi_text(&state,'q',&command),GTY_OK); check_equal(command.request.operation,GTY_BROWSE_LEAVE);
        check_true(gty_vi_key(&state,27u,0u,&command)); check_equal(command.kind,GTY_VI_ESCAPE);
        check_true(gty_vi_key(&state,'C',GTY_MOD_CONTROL,&command)); check_equal(command.kind,GTY_VI_ESCAPE);
    }
    it("preserves search direction and bounded repeat independently of browse state") {
        const uint32_t scalars[] = {'/','?','n','N'};
        const gty_vi_command_kind kinds[] = {GTY_VI_FIND_FORWARD,GTY_VI_FIND_BACKWARD,GTY_VI_FIND_NEXT,GTY_VI_FIND_PREVIOUS};
        for (size_t i = 0u; i < 4u; ++i) {
            check_equal(gty_vi_text(&state,'3',&command),GTY_OK);
            check_equal(gty_vi_text(&state,scalars[i],&command),GTY_OK); check_equal(command.kind,kinds[i]);
            if (i >= 2u) check_equal(command.repeat,3u);
        }
    }
    static const uint32_t keys[] = {0x25u,0x26u,0x27u,0x28u,0x24u,0x23u,0x21u,0x22u,'F','B','D','U'};
    static const gty_text_motion key_motions[] = {GTY_TEXT_LEFT,GTY_TEXT_UP,GTY_TEXT_RIGHT,GTY_TEXT_DOWN,
        GTY_TEXT_LINE_FIRST,GTY_TEXT_LINE_LAST,GTY_TEXT_PAGE_UP,GTY_TEXT_PAGE_DOWN,
        GTY_TEXT_PAGE_DOWN,GTY_TEXT_PAGE_UP,GTY_TEXT_HALF_PAGE_DOWN,GTY_TEXT_HALF_PAGE_UP};
    for (size_t i = 0u; i < sizeof(keys)/sizeof(*keys); ++i) {
    it("uses native navigation identity without another translator key%u",keys[i]) {
        check_true(gty_vi_key(&state,keys[i],i < 8u ? 0u : GTY_MOD_CONTROL,&command));
        check_equal(command.kind,GTY_VI_BROWSE); check_equal(command.request.motion,key_motions[i]);
    }
    }
    it("leaves unsupported key outputs intact and cancels ephemeral state on context loss") {
        check_equal(gty_vi_text(&state,'4',&command),GTY_OK); command.kind = GTY_VI_COPY;
        check_false(gty_vi_key(&state,'X',GTY_MOD_ALT,&command)); check_equal(command.kind,GTY_VI_COPY); check_equal(state.count,4u);
        gty_vi_cancel(&state); check_equal(state.count,0u);
        check_equal(gty_vi_text(&state,'g',&command),GTY_OK);
        check_true(gty_vi_key(&state,27u,0u,&command)); check_equal(command.kind,GTY_VI_NONE); check_equal(state.pending,(uint8_t)0u);
        check_equal(gty_vi_text(&state,0x4e2du,&command),GTY_OK); check_equal(command.kind,GTY_VI_NONE);
    }
    it("rejects invalid arguments without changing pending input or command output") {
        state.count = 23u;
        check_equal(gty_vi_text(&state,0xd800u,&command),GTY_INVALID_ARGUMENT);
        check_equal(gty_vi_text(&state,0x110000u,&command),GTY_INVALID_ARGUMENT);
        check_equal(gty_vi_text(NULL,'j',&command),GTY_INVALID_ARGUMENT);
        check_equal(gty_vi_text(&state,'j',NULL),GTY_INVALID_ARGUMENT);
        check_equal(state.count,23u); check_equal(command.kind,GTY_VI_COPY);
        check_false(gty_vi_key(NULL,27u,0u,&command)); check_equal(command.kind,GTY_VI_COPY);
    }
}
