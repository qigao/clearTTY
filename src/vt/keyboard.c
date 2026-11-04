#include <cleartty/keyboard.h>
#include <cleartty/screen.h>
#include <string.h>

static bool gty_keyboard_stack_valid(const gty_keyboard_stack *stack) {
    if (stack == NULL || stack->count > GTY_KBD_STACK_CAPACITY) return false;
    for (uint8_t i = 0u; i < stack->count; ++i)
        if ((stack->entries[i] & ~GTY_KBD_FLAGS) != 0u) return false;
    return true;
}

gty_status gty_keyboard_current(const gty_keyboard_stack *stack, uint8_t *out_flags) {
    if (stack == NULL || out_flags == NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_keyboard_stack_valid(stack)) return GTY_INVALID_STATE;
    *out_flags = stack->count == 0u ? 0u : stack->entries[stack->count-1u];
    return GTY_OK;
}

gty_status gty_keyboard_set(gty_keyboard_stack *stack, uint32_t flags, uint32_t mode) {
    if (stack == NULL || (flags & ~(uint32_t)GTY_KBD_FLAGS) != 0u || mode < 1u || mode > 3u)
        return GTY_INVALID_ARGUMENT;
    if (!gty_keyboard_stack_valid(stack)) return GTY_INVALID_STATE;
    if (stack->count == 0u) { stack->entries[0] = 0u; stack->count = 1u; }
    uint8_t *top = &stack->entries[stack->count-1u];
    if (mode == 1u) *top = (uint8_t)flags;
    else if (mode == 2u) *top |= (uint8_t)flags;
    else *top &= (uint8_t)~flags;
    return GTY_OK;
}

gty_status gty_keyboard_push(gty_keyboard_stack *stack, uint32_t flags) {
    if (stack == NULL || (flags & ~(uint32_t)GTY_KBD_FLAGS) != 0u) return GTY_INVALID_ARGUMENT;
    if (!gty_keyboard_stack_valid(stack)) return GTY_INVALID_STATE;
    if (stack->count == GTY_KBD_STACK_CAPACITY) {
        /* Protocol-defined eviction, with no heap growth or failure recovery. */
        memmove(stack->entries,stack->entries+1u,GTY_KBD_STACK_CAPACITY-1u);
        --stack->count;
    }
    stack->entries[stack->count++] = (uint8_t)flags;
    return GTY_OK;
}

gty_status gty_keyboard_pop(gty_keyboard_stack *stack, uint32_t count) {
    if (stack == NULL) return GTY_INVALID_ARGUMENT;
    if (!gty_keyboard_stack_valid(stack)) return GTY_INVALID_STATE;
    size_t keep = count >= stack->count ? 0u : stack->count-count;
    memset(stack->entries+keep,0,stack->count-keep);
    stack->count = (uint8_t)keep;
    return GTY_OK;
}

gty_status gty_screen_input_modes(const gty_screen *screen, gty_vt_input_modes *out) {
    if (screen == NULL || screen->cells == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    uint8_t flags;
    gty_status status = gty_keyboard_current(&screen->_keyboard[screen->alternate_active ? 1u : 0u],&flags);
    if (status != GTY_OK) return status;
    if (screen->input_modes.keyboard_flags != flags) return GTY_INVALID_STATE;
    *out = screen->input_modes; return GTY_OK;
}

