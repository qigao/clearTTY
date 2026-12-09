#include "keyboard_win32.h"
#include "../../common/owned_bytes_internal.h"
#include <string.h>

_Static_assert(sizeof(wchar_t) == sizeof(uint16_t),"Win32 UTF-16");
static bool key_api_valid(const win32_keyboard_api *api) {
    return api != NULL && api->state != NULL && api->layout != NULL && api->translate != NULL && api->map != NULL;
}
/* Imported function addresses are not constant C initializers with MSVC. Keep
 * exact native signatures at this adapter boundary, without casting imports. */
static BOOL WINAPI key_native_state(PBYTE state) { return GetKeyboardState(state); }
static HKL WINAPI key_native_layout(DWORD thread) { return GetKeyboardLayout(thread); }
static int WINAPI key_native_translate(UINT key, UINT scan, const BYTE *state, LPWSTR text,
    int capacity, UINT flags, HKL layout) {
    return ToUnicodeEx(key,scan,state,text,capacity,flags,layout);
}
static UINT WINAPI key_native_map(UINT key, UINT kind, HKL layout) { return MapVirtualKeyExW(key,kind,layout); }
const win32_keyboard_api *win32_keyboard_native(void) {
    static const win32_keyboard_api api = {key_native_state,key_native_layout,key_native_translate,key_native_map};
    return &api;
}
cleartty_status win32_keyboard_cancel(win32_keyboard *keyboard, const win32_keyboard_api *api) {
    if (keyboard == NULL || !key_api_valid(api)) return CLEARTTY_INVALID_ARGUMENT;
    if (keyboard->dead) {
        BYTE state[256] = {0}; wchar_t ignored[WIN32_KEY_UNITS];
        UINT scan = api->map(VK_SPACE,MAPVK_VK_TO_VSC,keyboard->layout);
        int count = api->translate(VK_SPACE,scan,state,ignored,WIN32_KEY_UNITS,0u,keyboard->layout);
        if (count < 0 || count > WIN32_KEY_UNITS) { keyboard->failed = true; return CLEARTTY_DEPENDENCY_ERROR; }
    }
    if (keyboard->alt_numeric) {
        BYTE state[256] = {0}; wchar_t ignored[WIN32_KEY_UNITS];
        int count = api->translate(VK_MENU,0x8000u,state,ignored,WIN32_KEY_UNITS,2u,keyboard->layout);
        if (count < 0 || count > WIN32_KEY_UNITS) { keyboard->failed = true; return CLEARTTY_DEPENDENCY_ERROR; }
    }
    memset(keyboard->slots,0,sizeof(keyboard->slots));
    keyboard->dead = keyboard->alt_numeric = false; keyboard->layout = NULL;
    return CLEARTTY_OK;
}
static uint32_t key_modifiers(const BYTE *state) {
    uint32_t mods = 0u;
    if ((state[VK_SHIFT] & 0x80u) != 0u) mods |= CLEARTTY_KBD_SHIFT;
    if ((state[VK_MENU] & 0x80u) != 0u) mods |= CLEARTTY_KBD_ALT;
    if ((state[VK_CONTROL] & 0x80u) != 0u) mods |= CLEARTTY_KBD_CONTROL;
    if (((state[VK_LWIN]|state[VK_RWIN]) & 0x80u) != 0u) mods |= CLEARTTY_KBD_SUPER;
    if ((state[VK_CAPITAL] & 1u) != 0u) mods |= CLEARTTY_KBD_CAPS_LOCK;
    if ((state[VK_NUMLOCK] & 1u) != 0u) mods |= CLEARTTY_KBD_NUM_LOCK;
    return mods;
}
static uint32_t key_shortcut_mods(uint32_t mods) {
    return ((mods & CLEARTTY_KBD_SHIFT) != 0u ? CLEARTTY_MOD_SHIFT : 0u) |
        ((mods & CLEARTTY_KBD_ALT) != 0u ? CLEARTTY_MOD_ALT : 0u) |
        ((mods & CLEARTTY_KBD_CONTROL) != 0u ? CLEARTTY_MOD_CONTROL : 0u) |
        ((mods & CLEARTTY_KBD_SUPER) != 0u ? CLEARTTY_MOD_SUPER : 0u);
}
static uint32_t key_function(UINT key, UINT scan, bool extended) {
    if (key >= VK_F1 && key <= VK_F24) return 57364u+key-VK_F1;
    if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9) return 57399u+key-VK_NUMPAD0;
    if (!extended) {
        static const struct { UINT vk, scan; uint32_t code; } pad[] = {
            {VK_INSERT,0x52u,57425u},{VK_END,0x4fu,57424u},{VK_DOWN,0x50u,57420u},
            {VK_NEXT,0x51u,57422u},{VK_LEFT,0x4bu,57417u},{VK_CLEAR,0x4cu,57427u},
            {VK_RIGHT,0x4du,57418u},{VK_HOME,0x47u,57423u},{VK_UP,0x48u,57419u},
            {VK_PRIOR,0x49u,57421u},{VK_DELETE,0x53u,57426u}
        };
        for (size_t i = 0u; i < sizeof(pad)/sizeof(*pad); ++i)
            if (key == pad[i].vk && scan == pad[i].scan) return pad[i].code;
    }
    switch (key) {
    case VK_ESCAPE: return 27u; case VK_RETURN: return extended ? 57414u : 13u;
    case VK_TAB: return 9u; case VK_BACK: return 127u;
    case VK_INSERT: return 57348u; case VK_DELETE: return 57349u;
    case VK_LEFT: return 57350u; case VK_RIGHT: return 57351u;
    case VK_UP: return 57352u; case VK_DOWN: return 57353u;
    case VK_PRIOR: return 57354u; case VK_NEXT: return 57355u;
    case VK_HOME: return 57356u; case VK_END: return 57357u;
    case VK_CAPITAL: return 57358u; case VK_SCROLL: return 57359u;
    case VK_NUMLOCK: return 57360u; case VK_SNAPSHOT: return 57361u;
    case VK_PAUSE: return 57362u; case VK_APPS: return 57363u;
    case VK_DECIMAL: return 57409u; case VK_DIVIDE: return 57410u;
    case VK_MULTIPLY: return 57411u; case VK_SUBTRACT: return 57412u;
    case VK_ADD: return 57413u; case VK_SEPARATOR: return 57416u;
    case VK_MEDIA_PLAY_PAUSE: return 57430u; case VK_MEDIA_STOP: return 57432u;
    case VK_MEDIA_NEXT_TRACK: return 57435u; case VK_MEDIA_PREV_TRACK: return 57436u;
    case VK_VOLUME_DOWN: return 57438u; case VK_VOLUME_UP: return 57439u; case VK_VOLUME_MUTE: return 57440u;
    case VK_LSHIFT: return 57441u; case VK_LCONTROL: return 57442u;
    case VK_LMENU: return 57443u; case VK_LWIN: return 57444u;
    case VK_RSHIFT: return 57447u; case VK_RCONTROL: return 57448u;
    case VK_RMENU: return 57449u; case VK_RWIN: return 57450u;
    default: return 0u;
    }
}
static uint32_t key_base(UINT scan, bool extended) {
    if (extended) return 0u;
    /* Protocol PC-101 physical identity, independent of active Windows layout. */
    static const char digits[] = "1234567890-=";
    static const char top[] = "qwertyuiop[]";
    static const char middle[] = "asdfghjkl;'`";
    static const char bottom[] = "zxcvbnm,./";
    if (scan >= 2u && scan <= 13u) return (uint8_t)digits[scan-2u];
    if (scan >= 16u && scan <= 27u) return (uint8_t)top[scan-16u];
    if (scan >= 30u && scan <= 41u) return (uint8_t)middle[scan-30u];
    if (scan >= 44u && scan <= 53u) return (uint8_t)bottom[scan-44u];
    if (scan == 43u) return '\\'; if (scan == 57u) return ' ';
    return 0u;
}
static cleartty_status key_probe(stl_allocator allocator,const win32_keyboard_api *api, UINT key, UINT scan,
    HKL layout, bool shift, uint32_t *out) {
    BYTE state[256] = {0}; wchar_t units[WIN32_KEY_UNITS];
    if (shift) state[VK_SHIFT] = state[VK_LSHIFT] = 0x80u;
    int count = api->translate(key,scan,state,units,WIN32_KEY_UNITS,4u,layout);
    if (count < 0) { *out = 0u; return CLEARTTY_OK; } /* A dead key is composition, not a scalar key. */
    if (count > WIN32_KEY_UNITS) return CLEARTTY_CAPACITY_EXCEEDED;
    if (count == 0) { *out = 0u; return CLEARTTY_OK; }
    cleartty_owned_bytes text = {0};
    cleartty_status status = cleartty_input_text16(allocator,(const uint16_t *)units,(size_t)count,false,&text);
    if (status == CLEARTTY_OK) {
        vstr rest = text.bytes; uint32_t scalar;
        if (!vstr_utf8_next(&rest,&scalar)) status = CLEARTTY_INVALID_DATA;
        else *out = rest.len == 0u ? scalar : 0u; /* A layout ligature has no single key identity. */
    }
    cleartty_owned_bytes_destroy(&text); return status;
}
static cleartty_status key_associated(vstr raw, char *bytes, size_t capacity, vstr *out) {
    size_t length = 0u;
    while (raw.len != 0u) {
        vstr before = raw; uint32_t scalar;
        if (!vstr_utf8_next(&raw,&scalar)) return CLEARTTY_INVALID_DATA;
        if (scalar < 0x20u || (scalar >= 0x7fu && scalar <= 0x9fu)) continue;
        size_t count = before.len-raw.len;
        if (count > capacity-length) return CLEARTTY_CAPACITY_EXCEEDED;
        memcpy(bytes+length,before.data,count); length += count;
    }
    *out = vstr_from_buf(bytes,length); return CLEARTTY_OK;
}
static cleartty_status key_legacy(stl_allocator allocator,const cleartty_vt_input_modes *modes, uint32_t modifiers,
    UINT vk, UINT scan, bool extended, vstr raw, UINT repeats, cleartty_owned_bytes *out) {
        cleartty_key_sequence special;
        uint32_t mods = key_shortcut_mods(modifiers);
        bool encoded = (mods == 0u && cleartty_input_keypad(vk,scan,extended,modes->application_keypad,
            (modifiers & CLEARTTY_KBD_NUM_LOCK) != 0u,&special)) ||
            cleartty_input_special(vk,mods,modes->application_cursor,&special);
        vstr value = encoded ? vstr_from_buf(special.bytes,special.length) : raw;
        bool alt = !encoded && value.len != 0u && (modifiers & CLEARTTY_KBD_ALT) != 0u;
        size_t one = value.len+(alt ? 1u : 0u);
        if (one == 0u) return CLEARTTY_OK; /* Unrepresented legacy functions have no bytes. */
        if (one > CLEARTTY_KBD_PACKET_MAX_BYTES/repeats) return CLEARTTY_CAPACITY_EXCEEDED;
        cleartty_status status=owned_bytes_allocate(allocator,one*repeats,CLEARTTY_KBD_PACKET_MAX_BYTES,out);
        if (status!=CLEARTTY_OK) return status;
        char *data=(char *)out->bytes.data;
        size_t offset = 0u;
        for (UINT i = 0u; i < repeats; ++i) {
            if (alt) data[offset++] = '\x1b';
            memcpy(data+offset,value.data,value.len); offset += value.len;
        }
        return CLEARTTY_OK;
}
static cleartty_status key_packet(stl_allocator allocator,const cleartty_vt_input_modes *modes, const cleartty_keyboard_event *event,
    UINT vk, UINT scan, bool extended, vstr raw, UINT repeats, cleartty_owned_bytes *out) {
    cleartty_keyboard_result result;
    cleartty_status status = cleartty_keyboard_encode_batch(allocator,modes->keyboard_flags,event,repeats,out,&result);
    if (status != CLEARTTY_OK || result.route != CLEARTTY_KBD_LEGACY) return status;
    return event->type == CLEARTTY_KBD_RELEASE ? CLEARTTY_OK :
        key_legacy(allocator,modes,event->modifiers,vk,scan,extended,raw,repeats,out);
}
static cleartty_status key_join(stl_allocator allocator,cleartty_owned_bytes *first,cleartty_owned_bytes second) {
    size_t head=first->bytes.len,tail=second.bytes.len;
    if (tail==0u) { cleartty_owned_bytes_destroy(&second); return CLEARTTY_OK; }
    if (head==0u) { cleartty_owned_bytes_destroy(first); *first=second; return CLEARTTY_OK; }
    if (head>CLEARTTY_KBD_PACKET_MAX_BYTES || tail>CLEARTTY_KBD_PACKET_MAX_BYTES-head) {
        cleartty_owned_bytes_destroy(&second); return CLEARTTY_CAPACITY_EXCEEDED;
    }
    cleartty_owned_bytes combined={0};
    cleartty_status status=owned_bytes_allocate(allocator,head+tail,CLEARTTY_KBD_PACKET_MAX_BYTES,&combined);
    if (status!=CLEARTTY_OK) { cleartty_owned_bytes_destroy(&second); return status; }
    memcpy((void *)combined.bytes.data,first->bytes.data,head);
    memcpy((char *)combined.bytes.data+head,second.bytes.data,tail);
    cleartty_owned_bytes_destroy(first); cleartty_owned_bytes_destroy(&second); *first=combined; return CLEARTTY_OK;
}

static cleartty_status key_process(stl_allocator allocator,win32_keyboard *keyboard, const win32_keyboard_api *api,
    const cleartty_vt_input_modes *modes, UINT message, WPARAM key_value, LPARAM detail,
    cleartty_owned_bytes *packet, bool *handled) {
    const bool up = message == WM_KEYUP || message == WM_SYSKEYUP;
    if (!up && message != WM_KEYDOWN && message != WM_SYSKEYDOWN) return CLEARTTY_INVALID_ARGUMENT;
    if (key_value > 255u) return CLEARTTY_INVALID_ARGUMENT;
    UINT vk = (UINT)key_value, scan = (UINT)(((ULONG_PTR)detail >> 16u)&255u);
    const bool extended = ((ULONG_PTR)detail & ((ULONG_PTR)1u << 24u)) != 0u;
    if (vk == VK_PROCESSKEY || vk == VK_PACKET) { *handled = false; return CLEARTTY_OK; }
    BYTE state[256];
    if (!api->state(state)) return CLEARTTY_DEPENDENCY_ERROR;
    HKL layout = api->layout(0u); if (layout == NULL) return CLEARTTY_DEPENDENCY_ERROR;
    if (keyboard->layout != NULL && keyboard->layout != layout) {
        cleartty_status status = win32_keyboard_cancel(keyboard,api); if (status != CLEARTTY_OK) return status;
    }
    keyboard->layout = layout;
    if (vk == VK_SHIFT) {
        vk = api->map(scan,MAPVK_VSC_TO_VK_EX,layout);
        if (vk != VK_LSHIFT && vk != VK_RSHIFT) return CLEARTTY_INVALID_DATA;
    } else if (vk == VK_CONTROL) vk = extended ? VK_RCONTROL : VK_LCONTROL;
    else if (vk == VK_MENU) vk = extended ? VK_RMENU : VK_LMENU;
    /* Post-transition state, including the other held side of a modifier. */
    if (up) state[vk] &= 0x7fu; else state[vk] |= 0x80u;
    if (vk == VK_LSHIFT || vk == VK_RSHIFT) state[VK_SHIFT] = (BYTE)((state[VK_LSHIFT]|state[VK_RSHIFT])&0x80u);
    if (vk == VK_LCONTROL || vk == VK_RCONTROL) state[VK_CONTROL] = (BYTE)((state[VK_LCONTROL]|state[VK_RCONTROL])&0x80u);
    if (vk == VK_LMENU || vk == VK_RMENU) state[VK_MENU] = (BYTE)((state[VK_LMENU]|state[VK_RMENU])&0x80u);
    /* SYS messages carry Alt context even for explicitly posted native input.
     * Alt's own release must retain the post-transition (released) state. */
    if ((message == WM_SYSKEYDOWN || message == WM_SYSKEYUP) &&
        ((ULONG_PTR)detail & ((ULONG_PTR)1u << 29u)) != 0u &&
        vk != VK_LMENU && vk != VK_RMENU) state[VK_MENU] |= 0x80u;
    uint32_t mods = key_modifiers(state);
    if (vk == VK_F4 && (mods & CLEARTTY_KBD_ALT) != 0u) { *handled = false; return CLEARTTY_OK; }
    *handled = true;
    size_t slot_index = scan != 0u ? (size_t)scan+(extended ? 256u : 0u) : 512u+vk;
    win32_key_slot *slot = &keyboard->slots[slot_index];
    if (up) {
        if ((vk == VK_LMENU || vk == VK_RMENU) && keyboard->alt_numeric) {
            wchar_t units[WIN32_KEY_UNITS];
            int count = api->translate(VK_MENU,scan|0x8000u,state,units,WIN32_KEY_UNITS,2u,layout);
            if (count > WIN32_KEY_UNITS) return CLEARTTY_CAPACITY_EXCEEDED;
            keyboard->alt_numeric = false;
            if (count < 0) keyboard->dead = true;
            else if (count > 0) {
                cleartty_owned_bytes raw = {0};
                cleartty_status status = cleartty_input_text16(allocator,(const uint16_t *)units,(size_t)count,false,&raw);
                char bytes[WIN32_KEY_UNITS*4u]; vstr text = {0};
                if (status == CLEARTTY_OK) status = key_associated(raw.bytes,bytes,sizeof(bytes),&text);
                cleartty_keyboard_event commit = {.type = CLEARTTY_KBD_PRESS,.text_key = true,.text = text};
                if (status == CLEARTTY_OK) status = modes->keyboard_flags == 0u ?
                    key_legacy(allocator,modes,0u,0u,0u,false,raw.bytes,1u,packet) :
                    text.len == 0u ? CLEARTTY_OK : key_packet(allocator,modes,&commit,0u,0u,false,raw.bytes,1u,packet);
                cleartty_owned_bytes_destroy(&raw); if (status != CLEARTTY_OK) return status;
            }
        }
        if (!slot->active) return CLEARTTY_OK;
        cleartty_keyboard_event event = {.key = slot->key,.shifted_key = slot->shifted,.base_key = slot->base,
            .modifiers = mods & ~slot->consumed,.type = CLEARTTY_KBD_RELEASE,.text_key = slot->text_key};
        slot->active = false;
        cleartty_owned_bytes release = {0};
        cleartty_status status = key_packet(allocator,modes,&event,vk,scan,extended,(vstr){0},1u,&release);
        return status == CLEARTTY_OK ? key_join(allocator,packet,release) : status;
    }
    UINT repeats = (UINT)((ULONG_PTR)detail&65535u); if (repeats == 0u) repeats = 1u;
    uint32_t identity = key_function(vk,scan,extended), shifted = 0u;
    cleartty_status status = CLEARTTY_OK;
    bool composed = keyboard->dead;
    if (identity == 0u && !composed && modes->keyboard_flags != 0u) {
        status = key_probe(allocator,api,vk,scan,layout,false,&identity);
        if (status == CLEARTTY_OK && (mods & CLEARTTY_KBD_SHIFT) != 0u && (modes->keyboard_flags & CLEARTTY_KBD_ALTERNATES) != 0u)
            status = key_probe(allocator,api,vk,scan,layout,true,&shifted);
        if (status != CLEARTTY_OK) return status;
    }
    wchar_t units[WIN32_KEY_UNITS];
    int count = api->translate((UINT)key_value,scan,state,units,WIN32_KEY_UNITS,0u,layout);
    if (count < 0) { keyboard->dead = true; slot->active = false; return CLEARTTY_OK; }
    if (count > WIN32_KEY_UNITS) return CLEARTTY_CAPACITY_EXCEEDED;
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9 && (mods & CLEARTTY_KBD_ALT) != 0u && (mods & CLEARTTY_KBD_CONTROL) == 0u)
        keyboard->alt_numeric = true;
    cleartty_owned_bytes raw = {0};
    if (count != 0) {
        keyboard->dead = false;
        status = cleartty_input_text16(allocator,(const uint16_t *)units,(size_t)count,false,&raw);
        if (status != CLEARTTY_OK) return status;
    }
    char associated[WIN32_KEY_UNITS*4u]; vstr text = {0};
    status = key_associated(raw.bytes,associated,sizeof(associated),&text);
    if (status != CLEARTTY_OK) { cleartty_owned_bytes_destroy(&raw); return status; }
    uint32_t consumed = 0u;
    if (text.len != 0u && (state[VK_RMENU]&0x80u) != 0u && (mods & CLEARTTY_KBD_CONTROL) != 0u) {
        consumed = CLEARTTY_KBD_ALT|CLEARTTY_KBD_CONTROL;
        mods &= ~consumed; /* AltGr consumed by the layout. */
    }
    bool text_key = text.len != 0u && (mods & (CLEARTTY_KBD_CONTROL|CLEARTTY_KBD_ALT|CLEARTTY_KBD_SUPER)) == 0u;
    if (composed) identity = shifted = 0u;
    bool pure_text = identity == 0u && text.len != 0u;
    if (identity == 0u && !pure_text && modes->keyboard_flags != 0u) { cleartty_owned_bytes_destroy(&raw); slot->active = false; return CLEARTTY_OK; }
    cleartty_keyboard_event event = {.key = identity,.shifted_key = shifted,
        .base_key = pure_text ? 0u : key_base(scan,extended),.modifiers = mods,
        .type = !pure_text && ((ULONG_PTR)detail & ((ULONG_PTR)1u << 30u)) != 0u ? CLEARTTY_KBD_REPEAT : CLEARTTY_KBD_PRESS,
        .text_key = text_key,.text = text};
    if (modes->keyboard_flags == 0u) {
        status = key_legacy(allocator,modes,mods,(UINT)key_value,scan,extended,raw.bytes,repeats,packet);
        cleartty_owned_bytes_destroy(&raw); slot->active = false; return status;
    }
    if (pure_text) event.modifiers = 0u;
    status = key_packet(allocator,modes,&event,(UINT)key_value,scan,extended,raw.bytes,repeats,packet);
    cleartty_owned_bytes_destroy(&raw);
    if (status == CLEARTTY_OK) {
        *slot = (win32_key_slot){identity,shifted,event.base_key,consumed,
            packet->bytes.data != NULL && identity != 0u && modes->keyboard_flags != 0u,text_key};
    }
    return status;
}
cleartty_status win32_keyboard_process(stl_allocator allocator,win32_keyboard *keyboard, const win32_keyboard_api *api,
    const cleartty_vt_input_modes *modes, UINT message, WPARAM key, LPARAM detail, cleartty_owned_bytes *out_packet, bool *out_handled) {
    if (!allocator_valid(allocator) || keyboard == NULL || modes == NULL || out_packet == NULL || out_handled == NULL ||
        !owned_bytes_empty(out_packet) || !key_api_valid(api)) return CLEARTTY_INVALID_ARGUMENT;
    if (keyboard->failed) return CLEARTTY_INVALID_STATE;
    cleartty_owned_bytes packet = {0}; bool handled = false;
    cleartty_status status = key_process(allocator,keyboard,api,modes,message,key,detail,&packet,&handled);
    if (status != CLEARTTY_OK) { keyboard->failed = true; cleartty_owned_bytes_destroy(&packet); return status; }
    *out_packet = packet; *out_handled = handled; return CLEARTTY_OK;
}
