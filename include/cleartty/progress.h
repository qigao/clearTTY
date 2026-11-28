#ifndef CLEARTTY_PROGRESS_H
#define CLEARTTY_PROGRESS_H
#include <cleartty/status.h>
#include <core/vstr.h>
#include <stdbool.h>
#include <stdint.h>

/* OSC9;4 wire states. Value-only Session metadata, independent of screen banks. */
typedef enum gty_progress_state {
    GTY_PROGRESS_HIDDEN = 0, GTY_PROGRESS_NORMAL = 1,
    GTY_PROGRESS_ERROR = 2, GTY_PROGRESS_INDETERMINATE = 3,
    GTY_PROGRESS_PAUSED = 4
} gty_progress_state;
typedef struct gty_progress { gty_progress_state state; uint8_t percent; } gty_progress;
/* Hidden/indeterminate have canonical percent0; determinate values are0..100.
 * No allocation, callbacks or retained views. */
bool gty_progress_valid(const gty_progress *value);
/* Exclusive owner; parse payload AFTER "9;4;". State is one ASCII digit0..4.
 * Determinate states require ";<decimal0..100>". Hidden/indeterminate permit
 * an omitted value, and ignore an admitted numeric value. Reject malformed,
 * extra, signed or out-of-range fields atomically: INVALID_DATA, out unchanged.
 * Invalid view/pointer => INVALID_ARGUMENT. Example: parse("1;50",&value). */
gty_status gty_progress_parse(vstr payload, gty_progress *out);
#endif
