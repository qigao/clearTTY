#include <cleartty/progress.h>

bool cleartty_progress_valid(const cleartty_progress *value) {
    return value != NULL && (unsigned)value->state <= (unsigned)CLEARTTY_PROGRESS_PAUSED &&
        value->percent <= 100u && ((value->state != CLEARTTY_PROGRESS_HIDDEN && value->state != CLEARTTY_PROGRESS_INDETERMINATE) || value->percent == 0u);
}

cleartty_status cleartty_progress_parse(vstr payload, cleartty_progress *out) {
    if (!vstr_is_valid(payload) || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (payload.len == 0u || payload.data[0] < '0' || payload.data[0] > '4') return CLEARTTY_INVALID_DATA;
    cleartty_progress next = {.state = (cleartty_progress_state)(payload.data[0]-'0')};
    bool determinate = next.state != CLEARTTY_PROGRESS_HIDDEN && next.state != CLEARTTY_PROGRESS_INDETERMINATE;
    if (payload.len == 1u) {
        if (determinate) return CLEARTTY_INVALID_DATA;
    } else {
        if (payload.len < 3u || payload.len > 5u || payload.data[1] != ';') return CLEARTTY_INVALID_DATA;
        unsigned value = 0u;
        for (size_t i = 2u; i < payload.len; ++i) {
            unsigned digit = (unsigned)(unsigned char)payload.data[i]-(unsigned)'0';
            if (digit > 9u) return CLEARTTY_INVALID_DATA;
            value = value*10u+digit; /* At most three admitted digits. */
        }
        if (value > 100u) return CLEARTTY_INVALID_DATA;
        if (determinate) next.percent = (uint8_t)value;
    }
    *out = next; return CLEARTTY_OK;
}
