#ifndef CLEARTTY_WIN32_HOTKEYS_H
#define CLEARTTY_WIN32_HOTKEYS_H
#include <cleartty/status.h>
#include <windows.h>

enum { GTY_WIN32_HOTKEY_COUNT = 3 };
typedef struct gty_win32_hotkey { UINT key, modifiers; } gty_win32_hotkey;
typedef struct gty_win32_hotkeys {
    HWND window;
    DWORD thread, error; /* Most recent native failure; diagnostic only. */
    unsigned mask;
    gty_win32_hotkey keys[GTY_WIN32_HOTKEY_COUNT];
} gty_win32_hotkeys;

/* Private adapter for the process-owned quick-terminal global bindings.
 * One GUI owner, no copies/concurrent/reentrant mutation. Exactly three copied
 * slots: toggle/show/hide; key0/modifiers0 disables a slot. At least Ctrl/Alt/Win
 * is required; Shift is optional. Unknown flags, F12, modifier keys, invalid VK
 * and duplicate chords reject before acquisition. Empty owner required.
 * No keys -> no HWND/registration. Otherwise one owned message-only receiver,
 * MOD_NOREPEAT, IDs0..2 scoped to that HWND. No allocator/worker/retained view.
 * Conflict/native failure -> DEPENDENCY_ERROR and error=GetLastError; acquired
 * registrations unwind. If release itself fails, remaining obligations stay in
 * owner for shutdown/reporting; do not retry or substitute another binding.
 * Admission failures preserve owner. Example: open(&owner, copied_keys). */
gty_status gty_win32_hotkeys_open(gty_win32_hotkeys *owner,
    const gty_win32_hotkey keys[GTY_WIN32_HOTKEY_COUNT]);
/* Sole owning GUI thread only. Releases each acquired registration once, then
 * drains this receiver's queued WM_HOTKEY and destroys it. First failure stops
 * later release/destroy; remaining mask/HWND stay owned. Empty owner is inert.
 * Success empties ownership, retaining the diagnostic error code. */
gty_status gty_win32_hotkeys_close(gty_win32_hotkeys *owner);
/* Process-loop caller has already matched message.hwnd==owner.window. Validates
 * current registration ID and exact key/modifier payload; copies action slot.
 * Unknown/disabled ID or stale/mismatched payload -> INVALID_DATA; wrong thread
 * or empty owner -> INVALID_STATE. Invalid args -> INVALID_ARGUMENT. No mutation,
 * allocation or output change on failure. Example: decode(&owner,wParam,lParam,&slot). */
gty_status gty_win32_hotkeys_decode(const gty_win32_hotkeys *owner,
    WPARAM id, LPARAM payload, unsigned *slot);
#endif
