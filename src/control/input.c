#include <cleartty/input.h>
#include "../common/owned_bytes_internal.h"
#include <core/fmt.h>
#include <string.h>

static cmeta_status input_target(void *context, const cleartty_action_request *request,
                                    cleartty_action_response *response) {
    cleartty_input *input = context;
    response->handled = true;
    switch (request->action) {
    case CLEARTTY_ACTION_KEY_PREFIX:
        if (request->mods != CLEARTTY_MOD_CONTROL || request->key < 'A' || request->key > 'Z')
            input->host_status = CLEARTTY_INVALID_ARGUMENT;
        else {
            input->prefix_byte = (uint8_t)(request->key - 'A' + 1u);
            input->prefix_pending = true;
        }
        break;
    case CLEARTTY_ACTION_SEND_PREFIX:
        if (!input->prefix_pending) input->host_status = CLEARTTY_INVALID_STATE;
        else {
            /* Context cancellation is allowed inside the host. Its synchronous
             * text borrow must not alias the ephemeral field it can clear. */
            const char prefix = (char)input->prefix_byte;
            input->host_status = input->host.text(input->host.context,vstr_from_buf(&prefix,1u));
        }
        break;
    case CLEARTTY_ACTION_TEXT:
        input->host_status = input->host.text(input->host.context, request->text); break;
    case CLEARTTY_ACTION_TOGGLE_VI:
        input->host_status = input->host.toggle_vi != NULL ? input->host.toggle_vi(input->host.context) : CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_COPY:
        input->host_status = input->host.copy(input->host.context); break;
    case CLEARTTY_ACTION_PASTE:
        input->host_status = request->text.len==0u ? input->host.paste(input->host.context) :
            input->host.paste_text!=NULL ? input->host.paste_text(input->host.context,request->text) : CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_RELOAD_CONFIG:
        if (input->host.reload_config != NULL)
            input->host_status = input->host.reload_config(input->host.context);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_SEARCH:
        if (input->host.search != NULL)
            input->host_status = input->host.search(input->host.context);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_COMMAND_PALETTE:
        if (input->host.command_palette != NULL)
            input->host_status = input->host.command_palette(input->host.context);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_NEW_TAB:
        if (input->host.new_tab != NULL) input->host_status = input->host.new_tab(input->host.context);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_NEW_TAB_PROFILE:
        input->host_status = input->host.new_tab_profile != NULL ? input->host.new_tab_profile(input->host.context) : CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_SAVE_SESSION:
    case CLEARTTY_ACTION_SAVE_SESSION_AS:
        input->host_status = input->host.save_session != NULL ?
            input->host.save_session(input->host.context, request->action == CLEARTTY_ACTION_SAVE_SESSION_AS) : CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_CLOSE_TAB:
        if (input->host.close_tab != NULL) input->host_status = input->host.close_tab(input->host.context);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_NEXT_TAB:
    case CLEARTTY_ACTION_PREVIOUS_TAB:
        if (input->host.cycle_tab != NULL) input->host_status = input->host.cycle_tab(input->host.context,
            request->action == CLEARTTY_ACTION_PREVIOUS_TAB);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_SPLIT_HORIZONTAL:
    case CLEARTTY_ACTION_SPLIT_VERTICAL:
        if (input->host.split != NULL) input->host_status = input->host.split(input->host.context,
            request->action == CLEARTTY_ACTION_SPLIT_VERTICAL);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_MOVE_TAB_LEFT:
    case CLEARTTY_ACTION_MOVE_TAB_RIGHT:
        if (input->host.move_tab != NULL)
            input->host_status = input->host.move_tab(input->host.context, request->action == CLEARTTY_ACTION_MOVE_TAB_LEFT);
        else input->host_status = CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_DETACH_TAB:
    case CLEARTTY_ACTION_DETACH_PANE:
        input->host_status = input->host.detach != NULL ? input->host.detach(input->host.context,request->action == CLEARTTY_ACTION_DETACH_PANE) : CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_RENAME_TAB:
        if (input->host.rename_tab != NULL) input->host_status = input->host.rename_tab(input->host.context);
        else input->host_status = CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_CLOSE_PANE:
        if (input->host.close_pane != NULL) input->host_status = input->host.close_pane(input->host.context);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_NEXT_PANE:
    case CLEARTTY_ACTION_PREVIOUS_PANE:
        if (input->host.cycle_pane != NULL) input->host_status = input->host.cycle_pane(input->host.context,
            request->action == CLEARTTY_ACTION_PREVIOUS_PANE);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_FOCUS_PANE_LEFT:
    case CLEARTTY_ACTION_FOCUS_PANE_RIGHT:
    case CLEARTTY_ACTION_FOCUS_PANE_UP:
    case CLEARTTY_ACTION_FOCUS_PANE_DOWN:
        input->host_status = input->host.focus_pane != NULL ?
            input->host.focus_pane(input->host.context,
                request->action == CLEARTTY_ACTION_FOCUS_PANE_LEFT || request->action == CLEARTTY_ACTION_FOCUS_PANE_RIGHT,
                request->action == CLEARTTY_ACTION_FOCUS_PANE_RIGHT || request->action == CLEARTTY_ACTION_FOCUS_PANE_DOWN) : CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_PREVIOUS_PROMPT:
    case CLEARTTY_ACTION_NEXT_PROMPT:
    case CLEARTTY_ACTION_SELECT_PREVIOUS_OUTPUT:
    case CLEARTTY_ACTION_SELECT_NEXT_OUTPUT:
        input->host_status = input->host.shell != NULL ? input->host.shell(input->host.context,
            request->action == CLEARTTY_ACTION_SELECT_PREVIOUS_OUTPUT || request->action == CLEARTTY_ACTION_SELECT_NEXT_OUTPUT,
            request->action == CLEARTTY_ACTION_PREVIOUS_PROMPT || request->action == CLEARTTY_ACTION_SELECT_PREVIOUS_OUTPUT) : CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_RESIZE_PANE_LEFT:
    case CLEARTTY_ACTION_RESIZE_PANE_RIGHT:
    case CLEARTTY_ACTION_RESIZE_PANE_UP:
    case CLEARTTY_ACTION_RESIZE_PANE_DOWN:
        if (input->host.resize_pane != NULL) input->host_status = input->host.resize_pane(input->host.context,
            request->action == CLEARTTY_ACTION_RESIZE_PANE_LEFT || request->action == CLEARTTY_ACTION_RESIZE_PANE_RIGHT,
            request->action == CLEARTTY_ACTION_RESIZE_PANE_RIGHT || request->action == CLEARTTY_ACTION_RESIZE_PANE_DOWN);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_EQUALIZE_PANES:
        if (input->host.equalize_panes != NULL) input->host_status = input->host.equalize_panes(input->host.context);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_LINKS:
        if (input->host.links != NULL) input->host_status = input->host.links(input->host.context);
        else input->host_status = CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_TOGGLE_PANE_ZOOM:
        if (input->host.toggle_pane_zoom != NULL)
            input->host_status = input->host.toggle_pane_zoom(input->host.context);
        else input->host_status = CLEARTTY_INVALID_STATE;
        break;
    case CLEARTTY_ACTION_SCROLL_LINE_UP:
    case CLEARTTY_ACTION_SCROLL_LINE_DOWN:
        if (input->host.scroll != NULL)
            input->host_status = input->host.scroll(input->host.context,
                request->action == CLEARTTY_ACTION_SCROLL_LINE_UP ? 1 : -1);
        else response->handled = false;
        break;
    case CLEARTTY_ACTION_NONE: break; /* Explicitly disabled chord. */
    default: response->handled = false; break;
    }
    return input->host_status == CLEARTTY_OK ? CMETA_OK : CMETA_CALLBACK_ERROR;
}

cleartty_status cleartty_input_init(cleartty_input *input, cleartty_input_host host,
                          const cleartty_keybind *keys, size_t count) {
    cleartty_status status;
    if (input == NULL || host.text == NULL || host.copy == NULL || host.paste == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    *input = (cleartty_input){0};
    status = cleartty_keybind_table_init(&input->keys, keys, count);
    if (status != CLEARTTY_OK) return status;
    input->host = host;
    return cleartty_action_chain_init(&input->actions, input, input_target);
}

static cleartty_status input_dispatch(cleartty_input *input,
                                    const cleartty_action_request *request, bool *handled) {
    cleartty_action_response response = {false};
    cleartty_status status;
    if (input == NULL || handled == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (input->actions.invoking) return CLEARTTY_INVALID_STATE;
    input->host_status = CLEARTTY_OK;
    status = cleartty_action_chain_dispatch(&input->actions, request, &response);
    if (status != CLEARTTY_OK)
        return input->host_status != CLEARTTY_OK ? input->host_status : status;
    *handled = response.handled;
    return CLEARTTY_OK;
}

cleartty_status cleartty_input_action(cleartty_input *input, cleartty_action action, vstr text,
                            bool *handled) {
    if (action==CLEARTTY_ACTION_PASTE) {
        if (!vstr_is_valid(text)) return CLEARTTY_INVALID_ARGUMENT;
        if (text.len>CLEARTTY_INPUT_MAX_TEXT_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
        if (text.len!=0u && (!vstr_utf8_valid(text) || memchr(text.data,0,text.len)!=NULL)) return CLEARTTY_INVALID_DATA;
        if (input!=NULL && input->composing) return CLEARTTY_INVALID_STATE;
    }
    const cleartty_action_request request = {action, 0u, 0u, text};
    return input_dispatch(input, &request, handled);
}

cleartty_status cleartty_input_key(cleartty_input *input, uint32_t key, uint32_t mods, bool *handled) {
    cleartty_action action;
    cleartty_action_request request;
    if (input == NULL || handled == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (input->actions.invoking) return CLEARTTY_INVALID_STATE;
    if ((mods & ~UINT32_C(15)) != 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (input->composing) {
        input->prefix_pending = false;
        *handled = false; return CLEARTTY_OK;
    }
    const bool secondary = input->prefix_pending;
    if (secondary) {
        /* Modifier transitions must not consume the second chord. */
        if ((key >= 0x10u && key <= 0x12u) || (key >= 0xa0u && key <= 0xa5u) ||
            key == 0x5bu || key == 0x5cu) { *handled = true; return CLEARTTY_OK; }
        if (key == 27u || !cleartty_keybind_table_lookup(&input->keys, key, mods | CLEARTTY_MOD_PREFIX, &action)) {
            input->prefix_pending = false; *handled = true; return CLEARTTY_OK;
        }
    } else if (!cleartty_keybind_table_lookup(&input->keys, key, mods, &action)) {
        *handled = false; return CLEARTTY_OK;
    }
    request = (cleartty_action_request){action, key, mods, {NULL, 0u}};
    cleartty_status status = input_dispatch(input, &request, handled);
    if (status == CLEARTTY_OK && secondary) input->prefix_pending = false;
    return status;
}

static size_t input_encode(uint32_t value, char *bytes) {
    if (value < 0x80u) { bytes[0] = (char)value; return 1u; }
    if (value < 0x800u) {
        bytes[0] = (char)(0xc0u | (value >> 6u));
        bytes[1] = (char)(0x80u | (value & 0x3fu)); return 2u;
    }
    if (value < 0x10000u) {
        bytes[0] = (char)(0xe0u | (value >> 12u));
        bytes[1] = (char)(0x80u | ((value >> 6u) & 0x3fu));
        bytes[2] = (char)(0x80u | (value & 0x3fu)); return 3u;
    }
    bytes[0] = (char)(0xf0u | (value >> 18u));
    bytes[1] = (char)(0x80u | ((value >> 12u) & 0x3fu));
    bytes[2] = (char)(0x80u | ((value >> 6u) & 0x3fu));
    bytes[3] = (char)(0x80u | (value & 0x3fu)); return 4u;
}

bool cleartty_input_mouse(const cleartty_vt_input_modes *modes, const cleartty_mouse_event *event,
                      cleartty_mouse_sequence *out_sequence) {
    cleartty_mouse_sequence candidate = {{0}, 0u};
    unsigned code;
    uint32_t limit;
    int length;
    if (modes == NULL || event == NULL || out_sequence == NULL ||
        (event->mods & ~(uint32_t)(CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_CONTROL | CLEARTTY_MOD_ALT)) != 0u ||
        event->kind < CLEARTTY_MOUSE_PRESS || event->kind > CLEARTTY_MOUSE_WHEEL ||
        event->button > 3u ||
        ((event->kind == CLEARTTY_MOUSE_PRESS || event->kind == CLEARTTY_MOUSE_RELEASE) && event->button == 3u))
        return false;
    if (modes->mouse_tracking != CLEARTTY_MOUSE_X10 && modes->mouse_tracking != CLEARTTY_MOUSE_NORMAL &&
        modes->mouse_tracking != CLEARTTY_MOUSE_BUTTON && modes->mouse_tracking != CLEARTTY_MOUSE_ANY) return false;
    if (modes->mouse_tracking == CLEARTTY_MOUSE_X10 && event->kind != CLEARTTY_MOUSE_PRESS) return false;
    if (event->kind == CLEARTTY_MOUSE_MOVE &&
        (modes->mouse_tracking == CLEARTTY_MOUSE_NORMAL ||
         (modes->mouse_tracking == CLEARTTY_MOUSE_BUTTON && event->button == 3u))) return false;
    limit = modes->mouse_sgr ? 4096u : (modes->mouse_utf8 ? 2015u : 223u);
    if (event->row >= limit || event->col >= limit) return false;
    code = event->button;
    if (event->kind == CLEARTTY_MOUSE_WHEEL) code += 64u;
    else if (event->kind == CLEARTTY_MOUSE_MOVE) code += 32u;
    else if (event->kind == CLEARTTY_MOUSE_RELEASE && !modes->mouse_sgr) code = 3u;
    if (modes->mouse_tracking != CLEARTTY_MOUSE_X10) {
        if ((event->mods & CLEARTTY_MOD_SHIFT) != 0u) code |= 4u;
        if ((event->mods & CLEARTTY_MOD_ALT) != 0u) code |= 8u;
        if ((event->mods & CLEARTTY_MOD_CONTROL) != 0u) code |= 16u;
    }
    if (modes->mouse_sgr) {
        length = fmt(candidate.bytes, sizeof(candidate.bytes), "\x1b[<{};{};{}{}", code,
            event->col + 1u, event->row + 1u, event->kind == CLEARTTY_MOUSE_RELEASE ? "m" : "M");
        if (length <= 0 || (size_t)length >= sizeof(candidate.bytes)) return false;
        candidate.length = (size_t)length;
    } else {
        memcpy(candidate.bytes, "\x1b[M", 3u);
        candidate.length = 3u;
        if (modes->mouse_utf8) {
            candidate.length += input_encode(code + 32u, candidate.bytes + candidate.length);
            candidate.length += input_encode(event->col + 33u, candidate.bytes + candidate.length);
            candidate.length += input_encode(event->row + 33u, candidate.bytes + candidate.length);
        } else {
            candidate.bytes[candidate.length++] = (char)(code + 32u);
            candidate.bytes[candidate.length++] = (char)(event->col + 33u);
            candidate.bytes[candidate.length++] = (char)(event->row + 33u);
        }
    }
    *out_sequence = candidate;
    return true;
}

cleartty_status cleartty_input_utf16(cleartty_input *input, uint16_t unit) {
    char bytes[7];
    size_t length = 0u;
    uint16_t pending = 0u;
    bool handled;
    cleartty_status status;
    if (input == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (input->actions.interceptor.target == NULL) return CLEARTTY_INVALID_STATE;
    if (input->actions.invoking) return CLEARTTY_INVALID_STATE;
    if (input->high_surrogate != 0u) {
        if (unit >= 0xdc00u && unit <= 0xdfffu) {
            length = input_encode(0x10000u +
                (((uint32_t)input->high_surrogate - 0xd800u) << 10u) + unit - 0xdc00u, bytes);
            goto dispatch;
        }
        input->high_surrogate = 0u;
        return CLEARTTY_INVALID_DATA;
    }
    if (unit >= 0xd800u && unit <= 0xdbffu) pending = unit;
    else {
        if (unit >= 0xdc00u && unit <= 0xdfffu) return CLEARTTY_INVALID_DATA;
        length += input_encode(unit, bytes + length);
    }
dispatch:
    status = length == 0u ? CLEARTTY_OK : cleartty_input_action(input, CLEARTTY_ACTION_TEXT,
        vstr_from_buf(bytes, length), &handled);
    if (status == CLEARTTY_OK) input->high_surrogate = pending;
    return status;
}

void cleartty_input_cancel(cleartty_input *input) {
    if (input == NULL) return;
    input->high_surrogate = 0u;
    input->composing = false;
    input->prefix_pending = false;
    input->prefix_byte = 0u;
}

bool cleartty_input_navigation(uint32_t key, bool application_cursor, vstr *out_sequence) {
    const char *normal, *application;
    if (out_sequence == NULL) return false;
    switch (key) {
    case 0x26u: normal = "\x1b[A"; application = "\x1bOA"; break;
    case 0x28u: normal = "\x1b[B"; application = "\x1bOB"; break;
    case 0x27u: normal = "\x1b[C"; application = "\x1bOC"; break;
    case 0x25u: normal = "\x1b[D"; application = "\x1bOD"; break;
    case 0x24u: normal = "\x1b[H"; application = "\x1bOH"; break;
    case 0x23u: normal = "\x1b[F"; application = "\x1bOF"; break;
    case 0x2du: normal = application = "\x1b[2~"; break;
    case 0x2eu: normal = application = "\x1b[3~"; break;
    case 0x21u: normal = application = "\x1b[5~"; break;
    case 0x22u: normal = application = "\x1b[6~"; break;
    default: return false;
    }
    *out_sequence = vstr_from_cstr(application_cursor ? application : normal);
    return true;
}

bool cleartty_input_special(uint32_t key, uint32_t mods, bool application_cursor,
                        cleartty_key_sequence *out_sequence) {
    static const char *const function_keys[] = {
        "\x1bOP", "\x1bOQ", "\x1bOR", "\x1bOS", "\x1b[15~", "\x1b[17~",
        "\x1b[18~", "\x1b[19~", "\x1b[20~", "\x1b[21~", "\x1b[23~", "\x1b[24~"
    };
    cleartty_key_sequence candidate = {0};
    vstr base;
    unsigned modifier;
    int length;
    if (out_sequence == NULL || (mods & ~(uint32_t)(CLEARTTY_MOD_SHIFT | CLEARTTY_MOD_ALT | CLEARTTY_MOD_CONTROL)) != 0u)
        return false;
    if (key == 9u) {
        if (mods != CLEARTTY_MOD_SHIFT) return false;
        base = vstr_from_cstr("\x1b[Z");
        mods = 0u;
    } else if (key >= 0x70u && key <= 0x7bu) base = vstr_from_cstr(function_keys[key - 0x70u]);
    else if (!cleartty_input_navigation(key, application_cursor, &base)) return false;
    if (mods == 0u) {
        if (base.len >= sizeof(candidate.bytes)) return false;
        memcpy(candidate.bytes, base.data, base.len);
        candidate.length = base.len;
    } else {
        modifier = 1u + ((mods & CLEARTTY_MOD_SHIFT) != 0u ? 1u : 0u) +
            ((mods & CLEARTTY_MOD_ALT) != 0u ? 2u : 0u) + ((mods & CLEARTTY_MOD_CONTROL) != 0u ? 4u : 0u);
        if (base.data[base.len - 1u] == '~') {
            vstr number = vstr_from_buf(base.data + 2u, base.len - 3u);
            length = fmt(candidate.bytes, sizeof(candidate.bytes), "\x1b[{};{}~", number, modifier);
        } else {
            vstr final = vstr_from_buf(base.data + base.len - 1u, 1u);
            length = fmt(candidate.bytes, sizeof(candidate.bytes), "\x1b[1;{}{}", modifier, final);
        }
        if (length <= 0 || (size_t)length >= sizeof(candidate.bytes)) return false;
        candidate.length = (size_t)length;
    }
    *out_sequence = candidate;
    return true;
}

bool cleartty_input_keypad(uint32_t key, uint32_t scan, bool extended,
                       bool application_keypad, bool num_lock, cleartty_key_sequence *out_sequence) {
    static const struct { uint32_t key, scan; char final; } aliases[] = {
        {0x2du, 0x52u, 'p'}, {0x23u, 0x4fu, 'q'}, {0x28u, 0x50u, 'r'},
        {0x22u, 0x51u, 's'}, {0x25u, 0x4bu, 't'}, {0x0cu, 0x4cu, 'u'},
        {0x27u, 0x4du, 'v'}, {0x24u, 0x47u, 'w'}, {0x26u, 0x48u, 'x'},
        {0x21u, 0x49u, 'y'}, {0x2eu, 0x53u, 'n'}
    };
    size_t index;
    char final = '\0';
    cleartty_key_sequence candidate = {0};
    if (out_sequence == NULL || !application_keypad || scan > 255u) return false;
    /* Windows' translated VK already reflects NumLock/Shift for digit keys.
     * Only physical non-extended aliases belong to this application keypad. */
    if (!extended) {
        for (index = 0u; index < sizeof(aliases) / sizeof(aliases[0]); ++index)
            if (key == aliases[index].key && scan == aliases[index].scan) final = aliases[index].final;
    }
    if (final == '\0' && !num_lock) {
        switch (key) {
        case 0x6au: final = 'j'; break;
        case 0x6bu: final = 'k'; break;
        case 0x6cu: final = 'l'; break;
        case 0x6du: final = 'm'; break;
        case 0x6fu: final = 'o'; break;
        case 13u: if (extended && scan == 0x1cu) final = 'M'; break;
        default: break;
        }
    }
    if (final == '\0') return false;
    candidate.bytes[0] = '\x1b';
    candidate.bytes[1] = 'O';
    candidate.bytes[2] = final;
    candidate.length = 3u;
    *out_sequence = candidate;
    return true;
}

static cleartty_status input_convert16(const uint16_t *units, size_t count, bool paste,
                                     char *destination, size_t *out_length) {
    size_t index, length = 0u;
    bool previous_cr = false;
    for (index = 0u; index < count; ++index) {
        uint32_t scalar = units[index];
        char bytes[4];
        size_t encoded;
        if (scalar >= 0xd800u && scalar <= 0xdbffu) {
            if (index + 1u == count || units[index + 1u] < 0xdc00u ||
                units[index + 1u] > 0xdfffu) return CLEARTTY_INVALID_DATA;
            scalar = 0x10000u + ((scalar - 0xd800u) << 10u) + units[++index] - 0xdc00u;
        } else if (scalar >= 0xdc00u && scalar <= 0xdfffu) return CLEARTTY_INVALID_DATA;
        if (paste && scalar == '\n') {
            if (previous_cr) { previous_cr = false; continue; }
            scalar = '\r';
            previous_cr = false;
        } else previous_cr = scalar == '\r';
        encoded = input_encode(scalar, bytes);
        if (length > CLEARTTY_INPUT_MAX_TEXT_BYTES - encoded) return CLEARTTY_CAPACITY_EXCEEDED;
        if (destination != NULL) memcpy(destination + length, bytes, encoded);
        length += encoded;
    }
    *out_length = length;
    return CLEARTTY_OK;
}

cleartty_status cleartty_input_text16(stl_allocator allocator,const uint16_t *units, size_t count, bool paste, cleartty_owned_bytes *out_text) {
    size_t length;
    cleartty_status status;
    cleartty_owned_bytes text={0};
    if (!allocator_valid(allocator) || out_text == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out_text)) return CLEARTTY_INVALID_STATE;
    if (count != 0u && units == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (count > CLEARTTY_INPUT_MAX_TEXT_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    status = input_convert16(units, count, paste, NULL, &length);
    if (status != CLEARTTY_OK) return status;
    status=owned_bytes_allocate(allocator,length,CLEARTTY_INPUT_MAX_TEXT_BYTES,&text);
    if (status!=CLEARTTY_OK) return status;
    status = input_convert16(units, count, paste, (char *)text.bytes.data, &length);
    if (status != CLEARTTY_OK) { cleartty_owned_bytes_destroy(&text); return status; }
    *out_text = text;
    return CLEARTTY_OK;
}

static vstr key_trim(vstr value) {
    while (value.len && (value.data[0] == ' ' || value.data[0] == '\t' || value.data[0] == '\r')) {
        ++value.data; --value.len;
    }
    while (value.len && (value.data[value.len - 1u] == ' ' ||
        value.data[value.len - 1u] == '\t' || value.data[value.len - 1u] == '\r')) --value.len;
    return value;
}

static bool key_equal(vstr value, const char *literal) {
    size_t length = strlen(literal);
    return value.len == length && memcmp(value.data, literal, length) == 0;
}

static uint32_t key_code(vstr name) {
    static const struct { const char *name; uint32_t code; } names[] = {
        {"Insert", 0x2du}, {"Delete", 0x2eu}, {"Home", 0x24u}, {"End", 0x23u},
        {"Up", 0x26u}, {"Down", 0x28u}, {"Left", 0x25u}, {"Right", 0x27u},
        {"PageUp", 0x21u}, {"PageDown", 0x22u}, {"Enter", 13u}, {"Tab", 9u},
        {"Escape", 27u}, {"Space", 0x20u}, {"Quote", 0xdeu},
        {"Comma", 0xbcu}, {"Period", 0xbeu}, {"Minus", 0xbdu}, {"Equals", 0xbbu},
        {"Semicolon", 0xbau}, {"Slash", 0xbfu}, {"Backslash", 0xdcu},
        {"LeftBracket", 0xdbu}, {"RightBracket", 0xddu}, {"Backtick", 0xc0u}
    };
    size_t index;
    if (name.len == 1u && ((name.data[0] >= 'A' && name.data[0] <= 'Z') ||
        (name.data[0] >= '0' && name.data[0] <= '9'))) return (uint32_t)name.data[0];
    if (name.len >= 2u && name.len <= 3u && name.data[0] == 'F') {
        unsigned number = 0u;
        for (index = 1u; index < name.len; ++index) {
            if (name.data[index] < '0' || name.data[index] > '9') return 0u;
            number = number * 10u + (unsigned)(name.data[index] - '0');
        }
        if (number >= 1u && number <= 12u && name.data[1] != '0') return 0x6fu + number;
    }
    for (index = 0u; index < sizeof(names) / sizeof(names[0]); ++index)
        if (key_equal(name, names[index].name)) return names[index].code;
    return 0u;
}

cleartty_status cleartty_input_parse_chord(vstr source, cleartty_key_chord *out) {
    if (!vstr_is_valid(source) || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_key_chord candidate = {0}; size_t part = 0u;
    while (part < source.len) {
        size_t end = part; uint32_t mod = 0u;
        while (end < source.len && source.data[end] != '+') ++end;
        vstr token = key_trim(vstr_from_buf(source.data+part,end-part));
        if (end == source.len) { candidate.key = key_code(token); break; }
        if (key_equal(token,"Ctrl")) mod = CLEARTTY_MOD_CONTROL;
        else if (key_equal(token,"Shift")) mod = CLEARTTY_MOD_SHIFT;
        else if (key_equal(token,"Alt")) mod = CLEARTTY_MOD_ALT;
        else if (key_equal(token,"Super")) mod = CLEARTTY_MOD_SUPER;
        else if (key_equal(token,"Prefix")) mod = CLEARTTY_MOD_PREFIX;
        if (mod == 0u || (candidate.mods & mod) != 0u) return CLEARTTY_INVALID_DATA;
        candidate.mods |= mod; part = end+1u;
    }
    if (candidate.key == 0u) return CLEARTTY_INVALID_DATA;
    *out = candidate; return CLEARTTY_OK;
}

cleartty_status cleartty_input_parse_keys(vstr source, cleartty_keybind_table *out_table) {
    cleartty_keybind entries[CLEARTTY_KEYBIND_MAX_ENTRIES];
    cleartty_keybind_table candidate;
    size_t offset = 0u, count = 0u;
    cleartty_status status;
    if (!vstr_is_valid(source) || out_table == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (source.len > CLEARTTY_INPUT_MAX_KEY_SOURCE_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (source.len >= 3u && memcmp(source.data, "\xef\xbb\xbf", 3u) == 0) offset = 3u;
    while (offset < source.len) {
        size_t start = offset, equal = 0u;
        vstr line, chord, action;
        cleartty_keybind entry = {0};
        while (offset < source.len && source.data[offset] != '\n') ++offset;
        line = key_trim(vstr_from_buf(source.data + start, offset - start));
        if (offset < source.len) ++offset;
        if (line.len == 0u || line.data[0] == '#') continue;
        if (count == CLEARTTY_KEYBIND_MAX_ENTRIES) return CLEARTTY_CAPACITY_EXCEEDED;
        while (equal < line.len && line.data[equal] != '=') ++equal;
        if (equal == line.len) return CLEARTTY_INVALID_DATA;
        chord = key_trim(vstr_from_buf(line.data, equal));
        action = key_trim(vstr_from_buf(line.data + equal + 1u, line.len - equal - 1u));
        if (key_equal(action, "copy")) entry.action = CLEARTTY_ACTION_COPY;
        else if (key_equal(action, "paste")) entry.action = CLEARTTY_ACTION_PASTE;
        else if (key_equal(action, "reload_config")) entry.action = CLEARTTY_ACTION_RELOAD_CONFIG;
        else if (key_equal(action, "search")) entry.action = CLEARTTY_ACTION_SEARCH;
        else if (key_equal(action, "command_palette")) entry.action = CLEARTTY_ACTION_COMMAND_PALETTE;
        else if (key_equal(action, "new_tab")) entry.action = CLEARTTY_ACTION_NEW_TAB;
        else if (key_equal(action, "new_window")) entry.action = CLEARTTY_ACTION_NEW_WINDOW;
        else if (key_equal(action, "open_settings")) entry.action = CLEARTTY_ACTION_OPEN_SETTINGS;
        else if (key_equal(action, "close_tab")) entry.action = CLEARTTY_ACTION_CLOSE_TAB;
        else if (key_equal(action, "next_tab")) entry.action = CLEARTTY_ACTION_NEXT_TAB;
        else if (key_equal(action, "previous_tab")) entry.action = CLEARTTY_ACTION_PREVIOUS_TAB;
        else if (key_equal(action, "split_horizontal")) entry.action = CLEARTTY_ACTION_SPLIT_HORIZONTAL;
        else if (key_equal(action, "split_vertical")) entry.action = CLEARTTY_ACTION_SPLIT_VERTICAL;
        else if (key_equal(action, "close_pane")) entry.action = CLEARTTY_ACTION_CLOSE_PANE;
        else if (key_equal(action, "next_pane")) entry.action = CLEARTTY_ACTION_NEXT_PANE;
        else if (key_equal(action, "previous_pane")) entry.action = CLEARTTY_ACTION_PREVIOUS_PANE;
        else if (key_equal(action, "focus_pane_left")) entry.action = CLEARTTY_ACTION_FOCUS_PANE_LEFT;
        else if (key_equal(action, "focus_pane_right")) entry.action = CLEARTTY_ACTION_FOCUS_PANE_RIGHT;
        else if (key_equal(action, "focus_pane_up")) entry.action = CLEARTTY_ACTION_FOCUS_PANE_UP;
        else if (key_equal(action, "focus_pane_down")) entry.action = CLEARTTY_ACTION_FOCUS_PANE_DOWN;
        else if (key_equal(action, "previous_prompt")) entry.action = CLEARTTY_ACTION_PREVIOUS_PROMPT;
        else if (key_equal(action, "next_prompt")) entry.action = CLEARTTY_ACTION_NEXT_PROMPT;
        else if (key_equal(action, "select_previous_output")) entry.action = CLEARTTY_ACTION_SELECT_PREVIOUS_OUTPUT;
        else if (key_equal(action, "select_next_output")) entry.action = CLEARTTY_ACTION_SELECT_NEXT_OUTPUT;
        else if (key_equal(action, "toggle_vi")) entry.action = CLEARTTY_ACTION_TOGGLE_VI;
        else if (key_equal(action, "prefix")) entry.action = CLEARTTY_ACTION_KEY_PREFIX;
        else if (key_equal(action, "send_prefix")) entry.action = CLEARTTY_ACTION_SEND_PREFIX;
        else if (key_equal(action, "resize_pane_left")) entry.action = CLEARTTY_ACTION_RESIZE_PANE_LEFT;
        else if (key_equal(action, "resize_pane_right")) entry.action = CLEARTTY_ACTION_RESIZE_PANE_RIGHT;
        else if (key_equal(action, "resize_pane_up")) entry.action = CLEARTTY_ACTION_RESIZE_PANE_UP;
        else if (key_equal(action, "resize_pane_down")) entry.action = CLEARTTY_ACTION_RESIZE_PANE_DOWN;
        else if (key_equal(action, "equalize_panes")) entry.action = CLEARTTY_ACTION_EQUALIZE_PANES;
        else if (key_equal(action, "links")) entry.action = CLEARTTY_ACTION_LINKS;
        else if (key_equal(action, "toggle_pane_zoom")) entry.action = CLEARTTY_ACTION_TOGGLE_PANE_ZOOM;
        else if (key_equal(action, "move_tab_left")) entry.action = CLEARTTY_ACTION_MOVE_TAB_LEFT;
        else if (key_equal(action, "move_tab_right")) entry.action = CLEARTTY_ACTION_MOVE_TAB_RIGHT;
        else if (key_equal(action, "rename_tab")) entry.action = CLEARTTY_ACTION_RENAME_TAB;
        else if (key_equal(action, "detach_tab")) entry.action = CLEARTTY_ACTION_DETACH_TAB;
        else if (key_equal(action, "detach_pane")) entry.action = CLEARTTY_ACTION_DETACH_PANE;
        else if (key_equal(action, "new_tab_profile")) entry.action = CLEARTTY_ACTION_NEW_TAB_PROFILE;
        else if (key_equal(action, "save_session")) entry.action = CLEARTTY_ACTION_SAVE_SESSION;
        else if (key_equal(action, "save_session_as")) entry.action = CLEARTTY_ACTION_SAVE_SESSION_AS;
        else if (key_equal(action, "none")) entry.action = CLEARTTY_ACTION_NONE;
        else if (key_equal(action, "scroll_line_up")) entry.action = CLEARTTY_ACTION_SCROLL_LINE_UP;
        else if (key_equal(action, "scroll_line_down")) entry.action = CLEARTTY_ACTION_SCROLL_LINE_DOWN;
        else return CLEARTTY_INVALID_DATA;
        cleartty_key_chord parsed;
        status = cleartty_input_parse_chord(chord,&parsed); if (status != CLEARTTY_OK) return status;
        entry.key = parsed.key; entry.mods = parsed.mods;
        entries[count++] = entry;
    }
    status = cleartty_keybind_table_init(&candidate, entries, count);
    if (status == CLEARTTY_OK) *out_table = candidate;
    return status;
}
