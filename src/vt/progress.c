#include <cleartty/progress.h>

bool gty_progress_valid(const gty_progress *value) {
    return value != NULL && (unsigned)value->state <= (unsigned)GTY_PROGRESS_PAUSED &&
        value->percent <= 100u && ((value->state != GTY_PROGRESS_HIDDEN && value->state != GTY_PROGRESS_INDETERMINATE) || value->percent == 0u);
}

gty_status gty_progress_parse(vstr payload, gty_progress *out) {
    if (!vstr_is_valid(payload) || out == NULL) return GTY_INVALID_ARGUMENT;
    if (payload.len == 0u || payload.data[0] < '0' || payload.data[0] > '4') return GTY_INVALID_DATA;
    gty_progress next = {.state = (gty_progress_state)(payload.data[0]-'0')};
    bool determinate = next.state != GTY_PROGRESS_HIDDEN && next.state != GTY_PROGRESS_INDETERMINATE;
    if (payload.len == 1u) {
        if (determinate) return GTY_INVALID_DATA;
    } else {
        if (payload.len < 3u || payload.len > 5u || payload.data[1] != ';') return GTY_INVALID_DATA;
        unsigned value = 0u;
        for (size_t i = 2u; i < payload.len; ++i) {
            unsigned digit = (unsigned)(unsigned char)payload.data[i]-(unsigned)'0';
            if (digit > 9u) return GTY_INVALID_DATA;
            value = value*10u+digit; /* At most three admitted digits. */
        }
        if (value > 100u) return GTY_INVALID_DATA;
        if (determinate) next.percent = (uint8_t)value;
    }
    *out = next; return GTY_OK;
}
