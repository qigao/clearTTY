#include <cleartty/config_watch.h>
#include <stddef.h>
gty_status gty_config_watch_tick(gty_config_watch_state *state, uint64_t now_ms, uint32_t delay_ms,
    bool changed, bool eligible, bool *out_reload) {
    if (state == NULL || out_reload == NULL || delay_ms > GTY_CONFIG_WATCH_MAX_DELAY_MS || now_ms < state->clock_ms)
        return GTY_INVALID_ARGUMENT;
    gty_config_watch_state next = *state;
    if (changed && !next.pending) {
        if (now_ms > UINT64_MAX-delay_ms) return GTY_CAPACITY_EXCEEDED;
        next.pending = true; next.due_ms = now_ms+delay_ms;
    }
    bool reload = next.pending && eligible && now_ms >= next.due_ms;
    if (reload) { next.pending = false; next.due_ms = 0u; }
    next.clock_ms = now_ms;
    *state = next; *out_reload = reload; return GTY_OK;
}
