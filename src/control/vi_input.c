#include <cleartty/vi_input.h>

void gty_vi_cancel(gty_vi_input *state) { if (state != NULL) *state = (gty_vi_input){0}; }

static gty_vi_command motion(gty_text_motion value, uint32_t count) {
    return (gty_vi_command){.kind=GTY_VI_BROWSE,
        .request={.operation=GTY_BROWSE_MOVE,.motion=value,.count=count}};
}
static gty_vi_command selection(gty_selection_unit unit) {
    return (gty_vi_command){.kind=GTY_VI_BROWSE,.request={.operation=GTY_BROWSE_SELECT,.unit=unit}};
}

gty_status gty_vi_text(gty_vi_input *state, uint32_t scalar, gty_vi_command *out) {
    if (state == NULL || out == NULL || scalar > 0x10ffffu || (scalar >= 0xd800u && scalar <= 0xdfffu))
        return GTY_INVALID_ARGUMENT;
    gty_vi_command command = {0};
    if ((scalar >= '1' && scalar <= '9') || (scalar == '0' && (state->count != 0u || state->rejected_count))) {
        uint32_t digit = scalar-'0';
        if (state->pending != 0u) gty_vi_cancel(state);
        else if (!state->rejected_count) {
            if (state->count > (GTY_TEXT_MAX_COUNT-digit)/10u) state->rejected_count = true;
            else state->count = state->count*10u+digit;
        }
        *out = command; return GTY_OK;
    }
    uint32_t count = state->count == 0u ? 1u : state->count;
    uint8_t pending = state->pending;
    bool rejected = state->rejected_count;
    gty_vi_cancel(state);
    if (rejected) { *out = command; return GTY_OK; }
    if (pending != 0u) {
        if (pending == 'g' && scalar == 'g') command = motion(GTY_TEXT_HISTORY_FIRST,1u);
        else if (pending == 'i' && scalar == 'w') command = selection(GTY_SELECT_WORD);
        *out = command; return GTY_OK;
    }
    switch (scalar) {
    case 'h': command = motion(GTY_TEXT_LEFT,count); break;
    case 'j': command = motion(GTY_TEXT_DOWN,count); break;
    case 'k': command = motion(GTY_TEXT_UP,count); break;
    case 'l': command = motion(GTY_TEXT_RIGHT,count); break;
    case '0': command = motion(GTY_TEXT_LINE_FIRST,1u); break;
    case '$': command = motion(GTY_TEXT_LINE_LAST,1u); break;
    case '^': command = motion(GTY_TEXT_FIRST_NONBLANK,1u); break;
    case 'w': command = motion(GTY_TEXT_WORD_NEXT,count); break;
    case 'b': command = motion(GTY_TEXT_WORD_PREVIOUS,count); break;
    case 'e': command = motion(GTY_TEXT_WORD_END,count); break;
    case 'W': command = motion(GTY_TEXT_BIG_WORD_NEXT,count); break;
    case 'B': command = motion(GTY_TEXT_BIG_WORD_PREVIOUS,count); break;
    case 'E': command = motion(GTY_TEXT_BIG_WORD_END,count); break;
    case 'H': command = motion(GTY_TEXT_VIEW_HIGH,1u); break;
    case 'M': command = motion(GTY_TEXT_VIEW_MIDDLE,1u); break;
    case 'L': command = motion(GTY_TEXT_VIEW_LOW,1u); break;
    case 'G': command = motion(GTY_TEXT_HISTORY_LAST,1u); break;
    case 'g': case 'i': state->pending = (uint8_t)scalar; break;
    case 'v': command = selection(GTY_SELECT_CHARACTER); break;
    case 'V': command = selection(GTY_SELECT_LINE); break;
    case 'y': command.kind = GTY_VI_COPY; break;
    case 'q': command.kind = GTY_VI_BROWSE; command.request.operation = GTY_BROWSE_LEAVE; break;
    case '/': command.kind = GTY_VI_FIND_FORWARD; break;
    case '?': command.kind = GTY_VI_FIND_BACKWARD; break;
    case 'n': command.kind = GTY_VI_FIND_NEXT; command.repeat = count; break;
    case 'N': command.kind = GTY_VI_FIND_PREVIOUS; command.repeat = count; break;
    default: break;
    }
    *out = command; return GTY_OK;
}

bool gty_vi_key(gty_vi_input *state, uint32_t key, uint32_t mods, gty_vi_command *out) {
    if (state == NULL || out == NULL) return false;
    gty_vi_command command;
    uint32_t count = state->count == 0u ? 1u : state->count;
    if (mods == 0u) {
        switch (key) {
        case 0x1bu: command = (gty_vi_command){.kind=GTY_VI_ESCAPE}; break;
        case 0x25u: command = motion(GTY_TEXT_LEFT,count); break;
        case 0x26u: command = motion(GTY_TEXT_UP,count); break;
        case 0x27u: command = motion(GTY_TEXT_RIGHT,count); break;
        case 0x28u: command = motion(GTY_TEXT_DOWN,count); break;
        case 0x24u: command = motion(GTY_TEXT_LINE_FIRST,1u); break;
        case 0x23u: command = motion(GTY_TEXT_LINE_LAST,1u); break;
        case 0x21u: command = motion(GTY_TEXT_PAGE_UP,count); break;
        case 0x22u: command = motion(GTY_TEXT_PAGE_DOWN,count); break;
        default: return false;
        }
    } else if (mods == GTY_MOD_CONTROL) {
        switch (key) {
        case 'F': command = motion(GTY_TEXT_PAGE_DOWN,count); break;
        case 'B': command = motion(GTY_TEXT_PAGE_UP,count); break;
        case 'D': command = motion(GTY_TEXT_HALF_PAGE_DOWN,count); break;
        case 'U': command = motion(GTY_TEXT_HALF_PAGE_UP,count); break;
        case 'V': command = selection(GTY_SELECT_RECTANGLE); break;
        case 'C': command = (gty_vi_command){.kind=GTY_VI_ESCAPE}; break;
        default: return false;
        }
    } else return false;
    if (state->rejected_count || state->pending != 0u) command = (gty_vi_command){0};
    gty_vi_cancel(state); *out = command; return true;
}
