#include <cleartty/vi_input.h>
#include <tinytest.h>

typedef struct vi_motion_case { uint32_t scalar; cleartty_text_motion motion; bool counted; } vi_motion_case;
static const vi_motion_case motions[] = {
    {'h',CLEARTTY_TEXT_LEFT,true},{'j',CLEARTTY_TEXT_DOWN,true},{'k',CLEARTTY_TEXT_UP,true},{'l',CLEARTTY_TEXT_RIGHT,true},
    {'0',CLEARTTY_TEXT_LINE_FIRST,false},{'$',CLEARTTY_TEXT_LINE_LAST,false},{'^',CLEARTTY_TEXT_FIRST_NONBLANK,false},
    {'w',CLEARTTY_TEXT_WORD_NEXT,true},{'b',CLEARTTY_TEXT_WORD_PREVIOUS,true},{'e',CLEARTTY_TEXT_WORD_END,true},
    {'W',CLEARTTY_TEXT_BIG_WORD_NEXT,true},{'B',CLEARTTY_TEXT_BIG_WORD_PREVIOUS,true},{'E',CLEARTTY_TEXT_BIG_WORD_END,true},
    {'H',CLEARTTY_TEXT_VIEW_HIGH,false},{'M',CLEARTTY_TEXT_VIEW_MIDDLE,false},{'L',CLEARTTY_TEXT_VIEW_LOW,false},{'G',CLEARTTY_TEXT_HISTORY_LAST,false}
};
suite("bounded Vi command input") {
    static cleartty_vi_input state;
    static cleartty_vi_command command;
    before_each() { state = (cleartty_vi_input){0}; command = (cleartty_vi_command){.kind=CLEARTTY_VI_COPY,.repeat=42u}; }
    for (size_t i = 0u; i < sizeof(motions)/sizeof(*motions); ++i) {
    it("maps translated motion U+%04X to its existing Screen query",motions[i].scalar) {
        check_equal(cleartty_vi_text(&state,motions[i].scalar,&command),CLEARTTY_OK);
        check_equal(command.kind,CLEARTTY_VI_BROWSE); check_equal(command.request.operation,CLEARTTY_BROWSE_MOVE);
        check_equal(command.request.motion,motions[i].motion); check_equal(command.request.count,1u);
        if (motions[i].counted) {
            check_equal(cleartty_vi_text(&state,'2',&command),CLEARTTY_OK); check_equal(command.kind,CLEARTTY_VI_NONE);
            check_equal(cleartty_vi_text(&state,'0',&command),CLEARTTY_OK);
            check_equal(cleartty_vi_text(&state,motions[i].scalar,&command),CLEARTTY_OK); check_equal(command.request.count,20u);
        }
        check_equal(state.count,0u); check_equal(state.pending,(uint8_t)0u);
    }
    }
    it("supports gg and iw without replaying unmatched prefix text") {
        check_equal(cleartty_vi_text(&state,'g',&command),CLEARTTY_OK); check_equal(command.kind,CLEARTTY_VI_NONE);
        check_equal(cleartty_vi_text(&state,'g',&command),CLEARTTY_OK); check_equal(command.request.motion,CLEARTTY_TEXT_HISTORY_FIRST);
        check_equal(cleartty_vi_text(&state,'i',&command),CLEARTTY_OK); check_equal(command.kind,CLEARTTY_VI_NONE);
        check_equal(cleartty_vi_text(&state,'w',&command),CLEARTTY_OK); check_equal(command.request.operation,CLEARTTY_BROWSE_SELECT); check_equal(command.request.unit,CLEARTTY_SELECT_WORD);
        check_equal(cleartty_vi_text(&state,'g',&command),CLEARTTY_OK);
        check_equal(cleartty_vi_text(&state,'j',&command),CLEARTTY_OK); check_equal(command.kind,CLEARTTY_VI_NONE);
        check_equal(cleartty_vi_text(&state,'j',&command),CLEARTTY_OK); check_equal(command.request.motion,CLEARTTY_TEXT_DOWN);
        check_equal(cleartty_vi_text(&state,'i',&command),CLEARTTY_OK);
        check_equal(cleartty_vi_text(&state,'2',&command),CLEARTTY_OK); check_equal(command.kind,CLEARTTY_VI_NONE); check_equal(state.pending,(uint8_t)0u);
    }
    it("keeps the maximum count exact and rejects an overflowing whole command") {
        const char *maximum = "65535";
        for (size_t i = 0u; maximum[i] != '\0'; ++i) check_equal(cleartty_vi_text(&state,(uint32_t)maximum[i],&command),CLEARTTY_OK);
        check_equal(cleartty_vi_text(&state,'j',&command),CLEARTTY_OK); check_equal(command.request.count,65535u);
        const char *excess = "655360000000000000000000";
        for (size_t i = 0u; excess[i] != '\0'; ++i) check_equal(cleartty_vi_text(&state,(uint32_t)excess[i],&command),CLEARTTY_OK);
        check_true(state.rejected_count); check_equal(command.kind,CLEARTTY_VI_NONE);
        check_equal(cleartty_vi_text(&state,'j',&command),CLEARTTY_OK); check_equal(command.kind,CLEARTTY_VI_NONE); check_false(state.rejected_count);
        check_equal(cleartty_vi_text(&state,'j',&command),CLEARTTY_OK); check_equal(command.request.count,1u);
    }
    it("selects character line and block units and distinguishes explicit exit and Escape") {
        check_equal(cleartty_vi_text(&state,'v',&command),CLEARTTY_OK); check_equal(command.request.unit,CLEARTTY_SELECT_CHARACTER);
        check_equal(cleartty_vi_text(&state,'V',&command),CLEARTTY_OK); check_equal(command.request.unit,CLEARTTY_SELECT_LINE);
        check_true(cleartty_vi_key(&state,'V',CLEARTTY_MOD_CONTROL,&command)); check_equal(command.request.unit,CLEARTTY_SELECT_RECTANGLE);
        check_equal(cleartty_vi_text(&state,'y',&command),CLEARTTY_OK); check_equal(command.kind,CLEARTTY_VI_COPY);
        check_equal(cleartty_vi_text(&state,'q',&command),CLEARTTY_OK); check_equal(command.request.operation,CLEARTTY_BROWSE_LEAVE);
        check_true(cleartty_vi_key(&state,27u,0u,&command)); check_equal(command.kind,CLEARTTY_VI_ESCAPE);
        check_true(cleartty_vi_key(&state,'C',CLEARTTY_MOD_CONTROL,&command)); check_equal(command.kind,CLEARTTY_VI_ESCAPE);
    }
    it("preserves search direction and bounded repeat independently of browse state") {
        const uint32_t scalars[] = {'/','?','n','N'};
        const cleartty_vi_command_kind kinds[] = {CLEARTTY_VI_FIND_FORWARD,CLEARTTY_VI_FIND_BACKWARD,CLEARTTY_VI_FIND_NEXT,CLEARTTY_VI_FIND_PREVIOUS};
        for (size_t i = 0u; i < 4u; ++i) {
            check_equal(cleartty_vi_text(&state,'3',&command),CLEARTTY_OK);
            check_equal(cleartty_vi_text(&state,scalars[i],&command),CLEARTTY_OK); check_equal(command.kind,kinds[i]);
            if (i >= 2u) check_equal(command.repeat,3u);
        }
    }
    static const uint32_t keys[] = {0x25u,0x26u,0x27u,0x28u,0x24u,0x23u,0x21u,0x22u,'F','B','D','U'};
    static const cleartty_text_motion key_motions[] = {CLEARTTY_TEXT_LEFT,CLEARTTY_TEXT_UP,CLEARTTY_TEXT_RIGHT,CLEARTTY_TEXT_DOWN,
        CLEARTTY_TEXT_LINE_FIRST,CLEARTTY_TEXT_LINE_LAST,CLEARTTY_TEXT_PAGE_UP,CLEARTTY_TEXT_PAGE_DOWN,
        CLEARTTY_TEXT_PAGE_DOWN,CLEARTTY_TEXT_PAGE_UP,CLEARTTY_TEXT_HALF_PAGE_DOWN,CLEARTTY_TEXT_HALF_PAGE_UP};
    for (size_t i = 0u; i < sizeof(keys)/sizeof(*keys); ++i) {
    it("uses native navigation identity without another translator key%u",keys[i]) {
        check_true(cleartty_vi_key(&state,keys[i],i < 8u ? 0u : CLEARTTY_MOD_CONTROL,&command));
        check_equal(command.kind,CLEARTTY_VI_BROWSE); check_equal(command.request.motion,key_motions[i]);
    }
    }
    it("leaves unsupported key outputs intact and cancels ephemeral state on context loss") {
        check_equal(cleartty_vi_text(&state,'4',&command),CLEARTTY_OK); command.kind = CLEARTTY_VI_COPY;
        check_false(cleartty_vi_key(&state,'X',CLEARTTY_MOD_ALT,&command)); check_equal(command.kind,CLEARTTY_VI_COPY); check_equal(state.count,4u);
        cleartty_vi_cancel(&state); check_equal(state.count,0u);
        check_equal(cleartty_vi_text(&state,'g',&command),CLEARTTY_OK);
        check_true(cleartty_vi_key(&state,27u,0u,&command)); check_equal(command.kind,CLEARTTY_VI_NONE); check_equal(state.pending,(uint8_t)0u);
        check_equal(cleartty_vi_text(&state,0x4e2du,&command),CLEARTTY_OK); check_equal(command.kind,CLEARTTY_VI_NONE);
    }
    it("rejects invalid arguments without changing pending input or command output") {
        state.count = 23u;
        check_equal(cleartty_vi_text(&state,0xd800u,&command),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_vi_text(&state,0x110000u,&command),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_vi_text(NULL,'j',&command),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_vi_text(&state,'j',NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(state.count,23u); check_equal(command.kind,CLEARTTY_VI_COPY);
        check_false(cleartty_vi_key(NULL,27u,0u,&command)); check_equal(command.kind,CLEARTTY_VI_COPY);
    }
}
