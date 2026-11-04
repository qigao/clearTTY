#ifndef CLEARTTY_VI_INPUT_H
#define CLEARTTY_VI_INPUT_H
#include <cleartty/browse.h>
#include <cleartty/actions.h>

typedef struct gty_vi_input {
    uint32_t count;
    uint8_t pending; /* Internal g/i prefix; no text or Session borrow. */
    bool rejected_count;
} gty_vi_input;
typedef enum gty_vi_command_kind {
    GTY_VI_NONE, GTY_VI_BROWSE, GTY_VI_ESCAPE, GTY_VI_COPY,
    GTY_VI_FIND_FORWARD, GTY_VI_FIND_BACKWARD, GTY_VI_FIND_NEXT, GTY_VI_FIND_PREVIOUS
} gty_vi_command_kind;
typedef struct gty_vi_command {
    gty_vi_command_kind kind;
    gty_browse_request request;
    uint32_t repeat;
} gty_vi_command;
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
gty_status gty_vi_text(gty_vi_input *state, uint32_t scalar, gty_vi_command *out);
bool gty_vi_key(gty_vi_input *state, uint32_t key, uint32_t mods, gty_vi_command *out);
void gty_vi_cancel(gty_vi_input *state);
#endif
