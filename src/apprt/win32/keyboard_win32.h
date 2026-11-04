#ifndef CLEARTTY_APP_KEYBOARD_WIN32_H
#define CLEARTTY_APP_KEYBOARD_WIN32_H
#include <cleartty/input.h>
#include <windows.h>

/* Exact native ABI boundary, synchronous borrowed table; no erased calls or
 * retained provider. Tests can select a complete explicit provider. */
typedef struct gty_win32_keyboard_api {
    BOOL (WINAPI *state)(PBYTE);
    HKL (WINAPI *layout)(DWORD);
    int (WINAPI *translate)(UINT,UINT,const BYTE *,LPWSTR,int,UINT,HKL);
    UINT (WINAPI *map)(UINT,UINT,HKL);
} gty_win32_keyboard_api;

enum { GTY_WIN32_KEY_SLOTS = 768, GTY_WIN32_KEY_UNITS = 64 };
typedef struct gty_win32_key_slot {
    uint32_t key, shifted, base;
    uint32_t consumed;
    bool active, text_key;
} gty_win32_key_slot;
typedef struct gty_win32_keyboard {
    gty_win32_key_slot slots[GTY_WIN32_KEY_SLOTS];
    HKL layout; /* Borrowed native layout for pending translation state. */
    bool dead, alt_numeric, failed;
} gty_win32_keyboard;

/* Initially {0}, exclusive GUI thread. No live copies. Native provider is
 * immutable and owns no user keyboard/foreground state. */
const gty_win32_keyboard_api *gty_win32_keyboard_native(void);
/* Cancels transient press/dead-key state, never clears failed. No synthetic
 * input, retry or forwarded text. Provider is borrowed only through return. */
gty_status gty_win32_keyboard_cancel(gty_win32_keyboard *, const gty_win32_keyboard_api *);
/* KEYDOWN/SYSKEYDOWN/KEYUP/SYSKEYUP only. Successful handled=false delegates to
 * the OS/IME (PROCESSKEY/PACKET and native Alt+F4). Otherwise do NOT translate
 * the message again. out_packet initially zero; on OK caller owns selected bytes or
 * an absent owner for protocol-filtered events. Output is one <=65535-byte packet/batch.
 * After admitted processing failure outputs stay untouched and adapter is fenced;
 * only cancel remains. Invalid API/pointers reject before changing the adapter.
 * Caller fences failed=true if later queue/dispatch fails, then stops its owner.
 * lParam's repeat count0 denotes an explicit single software-dispatched event;
 * physical messages supply their native count. No character identity is guessed.
 * Example: process(...,&packet,&handled); dispatch(packet.bytes); gty_owned_bytes_destroy(&packet). */
gty_status gty_win32_keyboard_process(stl_allocator allocator,gty_win32_keyboard *, const gty_win32_keyboard_api *,
    const gty_vt_input_modes *, UINT message, WPARAM key, LPARAM detail,
    gty_owned_bytes *out_packet, bool *out_handled);
#endif
