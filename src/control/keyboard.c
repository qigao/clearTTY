#include <cleartty/keyboard.h>
#include "../common/owned_bytes_internal.h"
#include <core/fmt.h>
#include <string.h>

static bool gty_keyboard_scalar(uint32_t value) {
    return value <= UINT32_C(0x10ffff) && !(value >= 0xd800u && value <= 0xdfffu);
}

static bool gty_keyboard_text_scalar(uint32_t value) {
    return gty_keyboard_scalar(value) && value >= 0x20u && !(value >= 0x7fu && value <= 0x9fu);
}

typedef struct gty_keyboard_plan {
    gty_keyboard_route route;
    uint32_t number, modifiers, event;
    char final;
    bool alternate, associated;
} gty_keyboard_plan;

static gty_status gty_keyboard_plan_event(uint32_t flags, const gty_keyboard_event *event,
    gty_keyboard_plan *out) {
    if (event == NULL || (flags & ~(uint32_t)GTY_KBD_FLAGS) != 0u ||
        (event->modifiers & ~(uint32_t)GTY_KBD_MODIFIERS) != 0u ||
        event->type < GTY_KBD_PRESS || event->type > GTY_KBD_RELEASE ||
        !gty_keyboard_scalar(event->key) || !gty_keyboard_scalar(event->shifted_key) ||
        !gty_keyboard_scalar(event->base_key) || !vstr_is_valid(event->text)) return GTY_INVALID_ARGUMENT;
    if (event->text.len > GTY_KBD_PACKET_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
    if ((event->key == 0u && (event->text.len == 0u || event->type != GTY_KBD_PRESS)) ||
        (event->key != 0u && event->key != 9u && event->key != 13u && event->key != 27u &&
         event->key != 127u && !gty_keyboard_text_scalar(event->key)) ||
        (event->shifted_key != 0u && !gty_keyboard_text_scalar(event->shifted_key)) ||
        (event->base_key != 0u && !gty_keyboard_text_scalar(event->base_key))) return GTY_INVALID_DATA;
    vstr remaining = event->text;
    while (remaining.len != 0u) {
        uint32_t scalar;
        if (!vstr_utf8_next(&remaining,&scalar) || !gty_keyboard_text_scalar(scalar)) return GTY_INVALID_DATA;
    }
    const bool all = (flags & GTY_KBD_ALL) != 0u;
    const bool events = (flags & GTY_KBD_EVENTS) != 0u;
    const bool functional = event->key >= 57348u && event->key <= 57454u;
    if (functional && event->text.len != 0u && !(event->key >= 57399u && event->key <= 57416u))
        return GTY_INVALID_DATA;
    const bool modifier = event->key >= 57441u && event->key <= 57454u;
    const bool reserved = event->key == 13u || event->key == 9u || event->key == 127u;
    gty_keyboard_plan plan = {.route = GTY_KBD_LEGACY,.number = event->key,.final = 'u'};
    if ((!all && modifier) || (event->type == GTY_KBD_RELEASE &&
        (!events || (!all && (reserved || event->text_key))))) {
        plan.route = GTY_KBD_SUPPRESS; *out = plan; return GTY_OK;
    }
    /* Ordinary text and the three reserved controls stay on the explicit
     * existing path unless ALL was negotiated. Alternate/text flags alone
     * must not change whether an event is an escape sequence. */
    if (!all && (reserved || event->key == 0u || event->text_key)) {
        *out = plan; return GTY_OK;
    }
    const bool disambiguate = (flags & GTY_KBD_DISAMBIGUATE) != 0u;
    if (!all && !disambiguate && !(events && event->type != GTY_KBD_PRESS)) {
        *out = plan; return GTY_OK;
    }
    if (!all && !functional && event->key != 27u &&
        (event->modifiers & (GTY_KBD_ALT|GTY_KBD_CONTROL|GTY_KBD_SUPER|GTY_KBD_HYPER|GTY_KBD_META)) == 0u &&
        event->type != GTY_KBD_RELEASE) {
        *out = plan; return GTY_OK;
    }
    plan.route = GTY_KBD_PACKET;
    plan.modifiers = event->modifiers;
    plan.event = events ? (uint32_t)event->type : (uint32_t)GTY_KBD_PRESS;
    plan.alternate = (flags & GTY_KBD_ALTERNATES) != 0u && !functional && !reserved && event->key != 27u;
    plan.associated = all && (flags & GTY_KBD_TEXT) != 0u &&
        event->type != GTY_KBD_RELEASE && event->text.len != 0u;
    /* Functional keys retain the protocol's canonical CSI letter/tilde forms,
     * including report-all. F3 uses13~ to avoid collision with CPR. */
    static const struct { uint32_t key, number; char final; } forms[] = {
        {57348u,2u,'~'},{57349u,3u,'~'},{57350u,1u,'D'},{57351u,1u,'C'},
        {57352u,1u,'A'},{57353u,1u,'B'},{57354u,5u,'~'},{57355u,6u,'~'},
        {57356u,1u,'H'},{57357u,1u,'F'},
        {57364u,1u,'P'},{57365u,1u,'Q'},{57366u,13u,'~'},{57367u,1u,'S'},
        {57368u,15u,'~'},{57369u,17u,'~'},{57370u,18u,'~'},{57371u,19u,'~'},
        {57372u,20u,'~'},{57373u,21u,'~'},{57374u,23u,'~'},{57375u,24u,'~'},
        {57427u,1u,'E'}
    };
    for (size_t i = 0u; i < sizeof(forms)/sizeof(*forms); ++i)
        if (event->key == forms[i].key) { plan.number = forms[i].number; plan.final = forms[i].final; break; }
    /* Lock bits belong to every CSI-encoded key. Legacy text paths above do
     * not see them. The native adapter supplies the post-transition state. */
    *out = plan; return GTY_OK;
}

typedef struct gty_keyboard_writer {
    char *output;
    size_t length;
} gty_keyboard_writer;

static gty_status gty_keyboard_token(gty_keyboard_writer *writer, vstr text) {
    if (text.len > GTY_KBD_PACKET_MAX_BYTES-writer->length) return GTY_CAPACITY_EXCEEDED;
    if (writer->output != NULL) memcpy(writer->output+writer->length,text.data,text.len);
    writer->length += text.len; return GTY_OK;
}

static gty_status gty_keyboard_number(gty_keyboard_writer *writer, uint32_t value) {
    /* Compute wire size only; actual decimal conversion is the shared fmt. */
    size_t digits = 1u;
    for (uint32_t rest = value; rest >= 10u; rest /= 10u) ++digits;
    if (digits > GTY_KBD_PACKET_MAX_BYTES-writer->length) return GTY_CAPACITY_EXCEEDED;
    if (writer->output != NULL) {
        int written = fmt(writer->output+writer->length,digits+1u,"{}",value);
        if (written != (int)digits) return GTY_DEPENDENCY_ERROR;
    }
    writer->length += digits; return GTY_OK;
}

static gty_status gty_keyboard_write(const gty_keyboard_plan *plan, const gty_keyboard_event *event,
    gty_keyboard_writer *writer) {
    gty_status status = gty_keyboard_token(writer,vstr_from_cstr("\x1b["));
    bool modifier_field = plan->modifiers != 0u || plan->event != GTY_KBD_PRESS || plan->associated;
    if (status == GTY_OK && (plan->final == 'u' || plan->final == '~' || modifier_field))
        status = gty_keyboard_number(writer,plan->number);
    if (status == GTY_OK && plan->alternate) {
        bool shifted = (event->modifiers & GTY_KBD_SHIFT) != 0u && event->shifted_key != 0u &&
            event->shifted_key != event->key;
        bool base = event->base_key != 0u && event->base_key != event->key;
        if (shifted || base) {
            status = gty_keyboard_token(writer,vstr_from_cstr(":"));
            if (status == GTY_OK && shifted) status = gty_keyboard_number(writer,event->shifted_key);
            if (status == GTY_OK && base) {
                status = gty_keyboard_token(writer,vstr_from_cstr(":"));
                if (status == GTY_OK) status = gty_keyboard_number(writer,event->base_key);
            }
        }
    }
    if (status == GTY_OK && modifier_field) {
        status = gty_keyboard_token(writer,vstr_from_cstr(";"));
        if (status == GTY_OK) status = gty_keyboard_number(writer,plan->modifiers+1u);
        if (status == GTY_OK && plan->event != GTY_KBD_PRESS) {
            status = gty_keyboard_token(writer,vstr_from_cstr(":"));
            if (status == GTY_OK) status = gty_keyboard_number(writer,plan->event);
        }
    }
    if (status == GTY_OK && plan->associated) {
        status = gty_keyboard_token(writer,vstr_from_cstr(";"));
        vstr remaining = event->text;
        bool first = true;
        while (status == GTY_OK && remaining.len != 0u) {
            uint32_t scalar;
            if (!vstr_utf8_next(&remaining,&scalar)) return GTY_INVALID_DATA;
            if (!first) status = gty_keyboard_token(writer,vstr_from_cstr(":"));
            if (status == GTY_OK) status = gty_keyboard_number(writer,scalar);
            first = false;
        }
    }
    if (status == GTY_OK) status = gty_keyboard_token(writer,vstr_from_buf(&plan->final,1u));
    return status;
}

gty_status gty_keyboard_measure(uint32_t flags, const gty_keyboard_event *event,
    gty_keyboard_result *out_result) {
    if (out_result == NULL) return GTY_INVALID_ARGUMENT;
    gty_keyboard_plan plan;
    gty_status status = gty_keyboard_plan_event(flags,event,&plan);
    if (status != GTY_OK) return status;
    gty_keyboard_writer writer = {0};
    if (plan.route == GTY_KBD_PACKET) status = gty_keyboard_write(&plan,event,&writer);
    if (status == GTY_OK) *out_result = (gty_keyboard_result){plan.route,writer.length};
    return status;
}

gty_status gty_keyboard_encode(uint32_t flags, const gty_keyboard_event *event,
    char *output, size_t capacity, gty_keyboard_result *out_result) {
    if (out_result == NULL) return GTY_INVALID_ARGUMENT;
    gty_keyboard_result measured;
    gty_status status = gty_keyboard_measure(flags,event,&measured);
    if (status != GTY_OK) return status;
    if (measured.route != GTY_KBD_PACKET) { *out_result = measured; return GTY_OK; }
    if (output == NULL) return GTY_INVALID_ARGUMENT;
    if (capacity <= measured.length) return GTY_CAPACITY_EXCEEDED;
    gty_keyboard_plan plan;
    status = gty_keyboard_plan_event(flags,event,&plan);
    if (status != GTY_OK) return status;
    gty_keyboard_writer writer = {.output = output};
    status = gty_keyboard_write(&plan,event,&writer);
    if (status == GTY_OK) { output[writer.length] = '\0'; *out_result = measured; }
    return status;
}

gty_status gty_keyboard_encode_batch(stl_allocator allocator,uint32_t flags,
    const gty_keyboard_event *event,uint32_t count,gty_owned_bytes *out,
    gty_keyboard_result *out_result) {
    if (!gty_allocator_valid(allocator) || out == NULL || out_result == NULL ||
        event == NULL || count == 0u || count > GTY_KBD_PACKET_MAX_BYTES ||
        (event->type == GTY_KBD_RELEASE && count != 1u)) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;

    gty_keyboard_plan first;
    gty_status status = gty_keyboard_plan_event(flags,event,&first);
    if (status != GTY_OK) return status;
    if (first.route != GTY_KBD_PACKET) {
        *out_result = (gty_keyboard_result){first.route,0u};
        return GTY_OK;
    }

    /* Measure the actual plans once; the normalized event and associated text
     * are shared across the complete native repeat batch. */
    gty_keyboard_writer measured_first = {0};
    status = gty_keyboard_write(&first,event,&measured_first);
    if (status != GTY_OK) return status;
    gty_keyboard_plan following = first;
    if (event->type == GTY_KBD_PRESS && event->key != 0u &&
        (flags & GTY_KBD_EVENTS) != 0u) following.event = GTY_KBD_REPEAT;
    size_t tail_count = (size_t)count-1u;
    gty_keyboard_writer measured_tail = {0};
    if (tail_count != 0u) {
        status = gty_keyboard_write(&following,event,&measured_tail);
        if (status != GTY_OK) return status;
        if (measured_tail.length > (GTY_KBD_PACKET_MAX_BYTES-measured_first.length)/tail_count)
            return GTY_CAPACITY_EXCEEDED;
    }
    size_t total = measured_first.length+tail_count*measured_tail.length;
    gty_owned_bytes packet = {0};
    status = gty_owned_bytes_allocate(allocator,total,GTY_KBD_PACKET_MAX_BYTES,&packet);
    if (status != GTY_OK) return status;
    char *bytes = (char *)packet.bytes.data;
    gty_keyboard_writer first_writer = {.output = bytes};
    status = gty_keyboard_write(&first,event,&first_writer);
    if (status == GTY_OK && tail_count != 0u) {
        gty_keyboard_writer tail_writer = {.output = bytes+measured_first.length};
        status = gty_keyboard_write(&following,event,&tail_writer);
        if (status == GTY_OK) {
            /* Every following event is identical. Copy its already encoded
             * bytes rather than repeatedly running validation/formatting. */
            for (size_t i = 1u; i < tail_count; ++i)
                memcpy(bytes+measured_first.length+i*measured_tail.length,
                       bytes+measured_first.length,measured_tail.length);
        }
    }
    if (status != GTY_OK) {
        gty_owned_bytes_destroy(&packet);
        return status;
    }
    bytes[total] = '\0';
    *out = packet;
    *out_result = (gty_keyboard_result){GTY_KBD_PACKET,total};
    return GTY_OK;
}
