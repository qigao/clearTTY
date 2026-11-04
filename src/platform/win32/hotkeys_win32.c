#include "hotkeys_win32.h"
#include <stdbool.h>

static bool gty_hotkey_valid(gty_win32_hotkey key) {
    if (key.key == 0u) return key.modifiers == 0u;
    if (key.key < VK_BACK || key.key > 0xfeu || key.key == VK_F12 ||
        key.key == VK_SHIFT || key.key == VK_CONTROL || key.key == VK_MENU ||
        (key.key >= VK_LWIN && key.key <= VK_RWIN) ||
        (key.key >= VK_LSHIFT && key.key <= VK_RMENU) ||
        key.key == VK_PROCESSKEY || key.key == VK_PACKET) return false;
    return (key.modifiers & ~(UINT)(MOD_ALT|MOD_CONTROL|MOD_SHIFT|MOD_WIN)) == 0u &&
        (key.modifiers & (MOD_ALT|MOD_CONTROL|MOD_WIN)) != 0u;
}
gty_status gty_win32_hotkeys_close(gty_win32_hotkeys *owner) {
    if (owner == NULL) return GTY_INVALID_ARGUMENT;
    if (owner->window == NULL) return owner->mask == 0u && owner->thread == 0u ? GTY_OK : GTY_INVALID_STATE;
    if (owner->thread != GetCurrentThreadId() ||
        GetWindowThreadProcessId(owner->window,NULL) != owner->thread ||
        (owner->mask & ~((1u<<GTY_WIN32_HOTKEY_COUNT)-1u)) != 0u) return GTY_INVALID_STATE;
    for (unsigned i = 0u; i < GTY_WIN32_HOTKEY_COUNT; ++i) if ((owner->mask & (1u<<i)) != 0u) {
        if (!UnregisterHotKey(owner->window,(int)i)) { owner->error = GetLastError(); return GTY_DEPENDENCY_ERROR; }
        owner->mask &= ~(1u<<i);
    }
    MSG pending;
    while (PeekMessageW(&pending,owner->window,WM_HOTKEY,WM_HOTKEY,PM_REMOVE)) {}
    if (!DestroyWindow(owner->window)) { owner->error = GetLastError(); return GTY_DEPENDENCY_ERROR; }
    *owner = (gty_win32_hotkeys){.error=owner->error}; return GTY_OK;
}
gty_status gty_win32_hotkeys_open(gty_win32_hotkeys *owner,
    const gty_win32_hotkey keys[GTY_WIN32_HOTKEY_COUNT]) {
    if (owner == NULL || keys == NULL) return GTY_INVALID_ARGUMENT;
    if (owner->window != NULL || owner->thread != 0u || owner->mask != 0u) return GTY_INVALID_STATE;
    unsigned requested = 0u;
    gty_win32_hotkey plan[GTY_WIN32_HOTKEY_COUNT];
    for (unsigned i = 0u; i < GTY_WIN32_HOTKEY_COUNT; ++i) {
        plan[i] = keys[i];
        if (!gty_hotkey_valid(plan[i])) return GTY_INVALID_DATA;
        if (plan[i].key == 0u) continue;
        for (unsigned j = 0u; j < i; ++j)
            if (plan[i].key == plan[j].key && plan[i].modifiers == plan[j].modifiers) return GTY_INVALID_DATA;
        requested |= 1u<<i;
    }
    if (requested == 0u) return GTY_OK;
    HWND window = CreateWindowExW(0u,L"STATIC",L"ClearTTY hotkeys",0u,0,0,0,0,HWND_MESSAGE,NULL,GetModuleHandleW(NULL),NULL);
    if (window == NULL) { owner->error = GetLastError(); return GTY_DEPENDENCY_ERROR; }
    *owner = (gty_win32_hotkeys){.window=window,.thread=GetCurrentThreadId()};
    for (unsigned i = 0u; i < GTY_WIN32_HOTKEY_COUNT; ++i) owner->keys[i] = plan[i];
    for (unsigned i = 0u; i < GTY_WIN32_HOTKEY_COUNT; ++i) if ((requested & (1u<<i)) != 0u) {
        if (!RegisterHotKey(window,(int)i,plan[i].modifiers|MOD_NOREPEAT,plan[i].key)) {
            owner->error = GetLastError();
            gty_status cleanup = gty_win32_hotkeys_close(owner);
            return cleanup == GTY_OK ? GTY_DEPENDENCY_ERROR : cleanup;
        }
        owner->mask |= 1u<<i;
    }
    return GTY_OK;
}
gty_status gty_win32_hotkeys_decode(const gty_win32_hotkeys *owner,
    WPARAM id, LPARAM payload, unsigned *slot) {
    if (owner == NULL || slot == NULL) return GTY_INVALID_ARGUMENT;
    if (owner->window == NULL || owner->thread != GetCurrentThreadId()) return GTY_INVALID_STATE;
    if (id >= GTY_WIN32_HOTKEY_COUNT || (owner->mask & (1u<<(unsigned)id)) == 0u) return GTY_INVALID_DATA;
    const gty_win32_hotkey *key = &owner->keys[id];
    if (LOWORD(payload) != key->modifiers || HIWORD(payload) != key->key) return GTY_INVALID_DATA;
    *slot = (unsigned)id; return GTY_OK;
}
