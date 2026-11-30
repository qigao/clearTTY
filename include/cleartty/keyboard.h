#ifndef CLEARTTY_KEYBOARD_H
#define CLEARTTY_KEYBOARD_H

#include <cleartty/status.h>
#include <cleartty/owned_bytes.h>
#include <core/vstr.h>
#include <stdbool.h>
#include <stdint.h>

/* VT owns stacks; Control owns normalized-event encoding. Host input adapters
 * must implement the complete requested flags before enabling negotiation. */
enum {
    GTY_KBD_DISAMBIGUATE = 1u, GTY_KBD_EVENTS = 2u, GTY_KBD_ALTERNATES = 4u,
    GTY_KBD_ALL = 8u, GTY_KBD_TEXT = 16u, GTY_KBD_FLAGS = 31u,
    GTY_KBD_SHIFT = 1u, GTY_KBD_ALT = 2u, GTY_KBD_CONTROL = 4u,
    GTY_KBD_SUPER = 8u, GTY_KBD_HYPER = 16u, GTY_KBD_META = 32u,
    GTY_KBD_CAPS_LOCK = 64u, GTY_KBD_NUM_LOCK = 128u, GTY_KBD_MODIFIERS = 255u,
    GTY_KBD_STACK_CAPACITY = 16u, GTY_KBD_PACKET_MAX_BYTES = 65535u
};

typedef struct gty_keyboard_stack {
    uint8_t entries[GTY_KBD_STACK_CAPACITY];
    uint8_t count;
} gty_keyboard_stack;

/* Value-only, initially {0}, exclusive owner. Set mode1 replaces,2 ORs,3 clears
 * bits at the top (creating a zero base if empty). Push at capacity evicts the
 * oldest entry as required by Kitty; pop beyond bottom resets to empty. Zero
 * pop is a no-op. Invalid flags/mode/state fail without mutation. Copy by value
 * only under the Screen owner lock; no resource or retained borrow. All functions
 * return INVALID_ARGUMENT for invalid pointers/flags/mode, INVALID_STATE for an
 * invalid stack. current publishes only on OK. Example: push(&s,3); pop(&s,1). */
gty_status gty_keyboard_current(const gty_keyboard_stack *stack, uint8_t *out_flags);
gty_status gty_keyboard_set(gty_keyboard_stack *stack, uint32_t flags, uint32_t mode);
gty_status gty_keyboard_push(gty_keyboard_stack *stack, uint32_t flags);
gty_status gty_keyboard_pop(gty_keyboard_stack *stack, uint32_t count);

typedef enum gty_keyboard_event_type {
    GTY_KBD_PRESS = 1, GTY_KBD_REPEAT = 2, GTY_KBD_RELEASE = 3
} gty_keyboard_event_type;

typedef struct gty_keyboard_event {
    /* Unshifted scalar or Kitty functional identity57348..57454. Enter/Tab/
     * Backspace/Escape are13/9/127/27. Key0 is a pure text commit, press only. */
    uint32_t key, shifted_key, base_key;
    uint32_t modifiers; /* Kitty wire bits, not GTY_MOD_* shortcut bits. */
    gty_keyboard_event_type type;
    bool text_key; /* Plain-text classification of the press; retained for release. */
    vstr text; /* Complete UTF-8 without C0/C1 controls, synchronous borrow. */
} gty_keyboard_event;

typedef enum gty_keyboard_route {
    GTY_KBD_LEGACY, /* Existing text/special-key path, explicitly unenhanced. */
    GTY_KBD_SUPPRESS, /* Protocol excludes this release/modifier event. */
    GTY_KBD_PACKET
} gty_keyboard_route;

typedef struct gty_keyboard_result {
    gty_keyboard_route route;
    size_t length; /* Packet bytes excluding trailing NUL,0 for other routes. */
} gty_keyboard_result;

/* Pure bounded policy/serialization; no owned heap storage, global state or callback.
 * measure validates the complete event and returns route/packet length.
 * encode requires length+1 writable bytes only for PACKET, appends NUL, and
 * publishes result only on OK. Input text/output must not overlap. Validation
 * and capacity errors leave output/result untouched; an unexpected formatter
 * dependency failure leaves result untouched and requires discarding output.
 * Non-packet routes write no bytes. Release never carries associated text.
 * Example: measure(flags,&event,&r); reserve r.length+1; encode(...,&r).
 * Queue admission/copy occurs later, before this caller-owned packet expires. */
gty_status gty_keyboard_measure(uint32_t flags, const gty_keyboard_event *event,
    gty_keyboard_result *out_result);
gty_status gty_keyboard_encode(uint32_t flags, const gty_keyboard_event *event,
    char *output, size_t capacity, gty_keyboard_result *out_result);

/* Own one bounded encoded packet batch with the selected allocator. The
 * completed normalized event borrows its text through return only. Count
 * 1..65535; release requires count 1. Subsequent physical presses become
 * repeats, while key-zero text commits remain independent press records.
 * The same encoder and routing policy are used as measure/encode. LEGACY
 * and SUPPRESS return an absent byte owner and explicit route; the caller
 * performs the existing legacy action only for LEGACY.
 * Output owner must be entirely empty. One allocation of exact batch
 * length+1 for PACKET, including NUL. Capacity/allocator/encoding errors
 * preserve both output and result; no partial packet or implicit retry.
 * Queue admission and legacy input are still caller-owned. */
gty_status gty_keyboard_encode_batch(stl_allocator allocator,uint32_t flags,
    const gty_keyboard_event *event,uint32_t count,gty_owned_bytes *out,
    gty_keyboard_result *out_result);

#endif
