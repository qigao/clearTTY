#include <cleartty/vi_input.h>

void cleartty_vi_cancel(cleartty_vi_input *state) { if (state != NULL) *state = (cleartty_vi_input){0}; }

static cleartty_vi_command motion(cleartty_text_motion value, uint32_t count) {
    return (cleartty_vi_command){.kind=CLEARTTY_VI_BROWSE,
        .request={.operation=CLEARTTY_BROWSE_MOVE,.motion=value,.count=count}};
}
static cleartty_vi_command selection(cleartty_selection_unit unit) {
    return (cleartty_vi_command){.kind=CLEARTTY_VI_BROWSE,.request={.operation=CLEARTTY_BROWSE_SELECT,.unit=unit}};
}

cleartty_status cleartty_vi_text(cleartty_vi_input *state, uint32_t scalar, cleartty_vi_command *out) {
    if (state == NULL || out == NULL || scalar > 0x10ffffu || (scalar >= 0xd800u && scalar <= 0xdfffu))
        return CLEARTTY_INVALID_ARGUMENT;
    cleartty_vi_command command = {0};
    if ((scalar >= '1' && scalar <= '9') || (scalar == '0' && (state->count != 0u || state->rejected_count))) {
        uint32_t digit = scalar-'0';
        if (state->pending != 0u) cleartty_vi_cancel(state);
        else if (!state->rejected_count) {
            if (state->count > (CLEARTTY_TEXT_MAX_COUNT-digit)/10u) state->rejected_count = true;
            else state->count = state->count*10u+digit;
        }
        *out = command; return CLEARTTY_OK;
    }
    uint32_t count = state->count == 0u ? 1u : state->count;
    uint8_t pending = state->pending;
    bool rejected = state->rejected_count;
    cleartty_vi_cancel(state);
    if (rejected) { *out = command; return CLEARTTY_OK; }
    if (pending != 0u) {
        if (pending == 'g' && scalar == 'g') command = motion(CLEARTTY_TEXT_HISTORY_FIRST,1u);
        else if (pending == 'i' && scalar == 'w') command = selection(CLEARTTY_SELECT_WORD);
        *out = command; return CLEARTTY_OK;
    }
    switch (scalar) {
    case 'h': command = motion(CLEARTTY_TEXT_LEFT,count); break;
    case 'j': command = motion(CLEARTTY_TEXT_DOWN,count); break;
    case 'k': command = motion(CLEARTTY_TEXT_UP,count); break;
    case 'l': command = motion(CLEARTTY_TEXT_RIGHT,count); break;
    case '0': command = motion(CLEARTTY_TEXT_LINE_FIRST,1u); break;
    case '$': command = motion(CLEARTTY_TEXT_LINE_LAST,1u); break;
    case '^': command = motion(CLEARTTY_TEXT_FIRST_NONBLANK,1u); break;
    case 'w': command = motion(CLEARTTY_TEXT_WORD_NEXT,count); break;
    case 'b': command = motion(CLEARTTY_TEXT_WORD_PREVIOUS,count); break;
    case 'e': command = motion(CLEARTTY_TEXT_WORD_END,count); break;
    case 'W': command = motion(CLEARTTY_TEXT_BIG_WORD_NEXT,count); break;
    case 'B': command = motion(CLEARTTY_TEXT_BIG_WORD_PREVIOUS,count); break;
    case 'E': command = motion(CLEARTTY_TEXT_BIG_WORD_END,count); break;
    case 'H': command = motion(CLEARTTY_TEXT_VIEW_HIGH,1u); break;
    case 'M': command = motion(CLEARTTY_TEXT_VIEW_MIDDLE,1u); break;
    case 'L': command = motion(CLEARTTY_TEXT_VIEW_LOW,1u); break;
    case 'G': command = motion(CLEARTTY_TEXT_HISTORY_LAST,1u); break;
    case 'g': case 'i': state->pending = (uint8_t)scalar; break;
    case 'v': command = selection(CLEARTTY_SELECT_CHARACTER); break;
    case 'V': command = selection(CLEARTTY_SELECT_LINE); break;
    case 'y': command.kind = CLEARTTY_VI_COPY; break;
    case 'q': command.kind = CLEARTTY_VI_BROWSE; command.request.operation = CLEARTTY_BROWSE_LEAVE; break;
    case '/': command.kind = CLEARTTY_VI_FIND_FORWARD; break;
    case '?': command.kind = CLEARTTY_VI_FIND_BACKWARD; break;
    case 'n': command.kind = CLEARTTY_VI_FIND_NEXT; command.repeat = count; break;
    case 'N': command.kind = CLEARTTY_VI_FIND_PREVIOUS; command.repeat = count; break;
    default: break;
    }
    *out = command; return CLEARTTY_OK;
}

bool cleartty_vi_key(cleartty_vi_input *state, uint32_t key, uint32_t mods, cleartty_vi_command *out) {
    if (state == NULL || out == NULL) return false;
    cleartty_vi_command command;
    uint32_t count = state->count == 0u ? 1u : state->count;
    if (mods == 0u) {
        switch (key) {
        case 0x1bu: command = (cleartty_vi_command){.kind=CLEARTTY_VI_ESCAPE}; break;
        case 0x25u: command = motion(CLEARTTY_TEXT_LEFT,count); break;
        case 0x26u: command = motion(CLEARTTY_TEXT_UP,count); break;
        case 0x27u: command = motion(CLEARTTY_TEXT_RIGHT,count); break;
        case 0x28u: command = motion(CLEARTTY_TEXT_DOWN,count); break;
        case 0x24u: command = motion(CLEARTTY_TEXT_LINE_FIRST,1u); break;
        case 0x23u: command = motion(CLEARTTY_TEXT_LINE_LAST,1u); break;
        case 0x21u: command = motion(CLEARTTY_TEXT_PAGE_UP,count); break;
        case 0x22u: command = motion(CLEARTTY_TEXT_PAGE_DOWN,count); break;
        default: return false;
        }
    } else if (mods == CLEARTTY_MOD_CONTROL) {
        switch (key) {
        case 'F': command = motion(CLEARTTY_TEXT_PAGE_DOWN,count); break;
        case 'B': command = motion(CLEARTTY_TEXT_PAGE_UP,count); break;
        case 'D': command = motion(CLEARTTY_TEXT_HALF_PAGE_DOWN,count); break;
        case 'U': command = motion(CLEARTTY_TEXT_HALF_PAGE_UP,count); break;
        case 'V': command = selection(CLEARTTY_SELECT_RECTANGLE); break;
        case 'C': command = (cleartty_vi_command){.kind=CLEARTTY_VI_ESCAPE}; break;
        default: return false;
        }
    } else return false;
    if (state->rejected_count || state->pending != 0u) command = (cleartty_vi_command){0};
    cleartty_vi_cancel(state); *out = command; return true;
}
