#ifndef CLEARTTY_VI_INPUT_H
#define CLEARTTY_VI_INPUT_H
#include <cleartty/browse.h>
#include <cleartty/actions.h>

typedef struct cleartty_vi_input {
    uint32_t count;
    uint8_t pending; /* Internal g/i prefix; no text or Session borrow. */
    bool rejected_count;
} cleartty_vi_input;
typedef enum cleartty_vi_command_kind {
    CLEARTTY_VI_NONE, CLEARTTY_VI_BROWSE, CLEARTTY_VI_ESCAPE, CLEARTTY_VI_COPY,
    CLEARTTY_VI_FIND_FORWARD, CLEARTTY_VI_FIND_BACKWARD, CLEARTTY_VI_FIND_NEXT, CLEARTTY_VI_FIND_PREVIOUS
} cleartty_vi_command_kind;
typedef struct cleartty_vi_command {
    cleartty_vi_command_kind kind;
    cleartty_browse_request request;
    uint32_t repeat;
} cleartty_vi_command;
/* One GUI-owner parser, initially zero; no allocation, callbacks or mode truth.
 * text consumes an already translated Unicode scalar; only documented ASCII
 * commands produce effects. Unsupported characters/prefixes and overflowing
 * counts are rejected as NONE, never replayed. Overflow consumes the whole next
 * command. Relative motion/search count1..65535; absolute/visual/copy ignore it.
 * Invalid pointer/scalar => INVALID_ARGUMENT, state/output untouched. Example:
 * text(&state,'2',&cmd); text(&state,'j',&cmd); dispatch cmd.request synchronously.
 * key accepts Win32 VK navigation/Escape/Ctrl F B D U V C, no translation. False
 * leaves output unchanged, permitting OS translation into text, NEVER shell
 * routing while browse mode is active. Cancel ephemeral state on context loss. */
cleartty_status cleartty_vi_text(cleartty_vi_input *state, uint32_t scalar, cleartty_vi_command *out);
bool cleartty_vi_key(cleartty_vi_input *state, uint32_t key, uint32_t mods, cleartty_vi_command *out);
void cleartty_vi_cancel(cleartty_vi_input *state);
#endif
