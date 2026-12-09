#include <cleartty/keyboard.h>
#include <cleartty/screen.h>
#include <string.h>

static bool keyboard_stack_valid(const cleartty_keyboard_stack *stack) {
    if (stack == NULL || stack->count > CLEARTTY_KBD_STACK_CAPACITY) return false;
    for (uint8_t i = 0u; i < stack->count; ++i)
        if ((stack->entries[i] & ~CLEARTTY_KBD_FLAGS) != 0u) return false;
    return true;
}

cleartty_status cleartty_keyboard_current(const cleartty_keyboard_stack *stack, uint8_t *out_flags) {
    if (stack == NULL || out_flags == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!keyboard_stack_valid(stack)) return CLEARTTY_INVALID_STATE;
    *out_flags = stack->count == 0u ? 0u : stack->entries[stack->count-1u];
    return CLEARTTY_OK;
}

cleartty_status cleartty_keyboard_set(cleartty_keyboard_stack *stack, uint32_t flags, uint32_t mode) {
    if (stack == NULL || (flags & ~(uint32_t)CLEARTTY_KBD_FLAGS) != 0u || mode < 1u || mode > 3u)
        return CLEARTTY_INVALID_ARGUMENT;
    if (!keyboard_stack_valid(stack)) return CLEARTTY_INVALID_STATE;
    if (stack->count == 0u) { stack->entries[0] = 0u; stack->count = 1u; }
    uint8_t *top = &stack->entries[stack->count-1u];
    if (mode == 1u) *top = (uint8_t)flags;
    else if (mode == 2u) *top |= (uint8_t)flags;
    else *top &= (uint8_t)~flags;
    return CLEARTTY_OK;
}

cleartty_status cleartty_keyboard_push(cleartty_keyboard_stack *stack, uint32_t flags) {
    if (stack == NULL || (flags & ~(uint32_t)CLEARTTY_KBD_FLAGS) != 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (!keyboard_stack_valid(stack)) return CLEARTTY_INVALID_STATE;
    if (stack->count == CLEARTTY_KBD_STACK_CAPACITY) {
        /* Protocol-defined eviction, with no heap growth or failure recovery. */
        memmove(stack->entries,stack->entries+1u,CLEARTTY_KBD_STACK_CAPACITY-1u);
        --stack->count;
    }
    stack->entries[stack->count++] = (uint8_t)flags;
    return CLEARTTY_OK;
}

cleartty_status cleartty_keyboard_pop(cleartty_keyboard_stack *stack, uint32_t count) {
    if (stack == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!keyboard_stack_valid(stack)) return CLEARTTY_INVALID_STATE;
    size_t keep = count >= stack->count ? 0u : stack->count-count;
    memset(stack->entries+keep,0,stack->count-keep);
    stack->count = (uint8_t)keep;
    return CLEARTTY_OK;
}

cleartty_status cleartty_screen_input_modes(const cleartty_screen *screen, cleartty_vt_input_modes *out) {
    if (screen == NULL || screen->cells == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint8_t flags;
    cleartty_status status = cleartty_keyboard_current(&screen->_keyboard[screen->alternate_active ? 1u : 0u],&flags);
    if (status != CLEARTTY_OK) return status;
    if (screen->input_modes.keyboard_flags != flags) return CLEARTTY_INVALID_STATE;
    *out = screen->input_modes; return CLEARTTY_OK;
}

