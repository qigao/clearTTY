#include "../src/platform/win32/hotkeys_win32.h"
#include <tinytest.h>

typedef struct hotkey_thread {
    gty_win32_hotkeys *owner;
    gty_status close,decode;
    unsigned slot;
} hotkey_thread;
static DWORD WINAPI hotkey_foreign(void *context) {
    hotkey_thread *request = context;
    request->close = gty_win32_hotkeys_close(request->owner);
    request->decode = gty_win32_hotkeys_decode(request->owner,0u,MAKELPARAM(MOD_CONTROL|MOD_ALT|MOD_SHIFT,VK_F11),&request->slot);
    return 0u;
}
suite("native global hotkey ownership") {
    static gty_win32_hotkeys owner,blocker,probe;
    static gty_win32_hotkey keys[GTY_WIN32_HOTKEY_COUNT];
    static HANDLE thread;
    static bool removed_registration;
    static hotkey_thread request;
    before_each() {
        owner = (gty_win32_hotkeys){0}; blocker = (gty_win32_hotkeys){0}; probe = (gty_win32_hotkeys){0};
        for (unsigned i = 0u; i < GTY_WIN32_HOTKEY_COUNT; ++i)
            keys[i] = (gty_win32_hotkey){VK_F11-i,MOD_CONTROL|MOD_ALT|MOD_SHIFT};
    }
    after_each() {
        if (thread != NULL) { check_equal(WaitForSingleObject(thread,5000u),(DWORD)WAIT_OBJECT_0); check_true(CloseHandle(thread) != 0); thread = NULL; }
        /* Restore this fixture's deliberate native-registration loss before
         * teardown. Production close never repairs or retries a failed release. */
        if (removed_registration && owner.window != NULL && (owner.mask&2u) != 0u)
            check_true(RegisterHotKey(owner.window,1,keys[1].modifiers|MOD_NOREPEAT,keys[1].key) != 0);
        removed_registration = false;
        check_equal(gty_win32_hotkeys_close(&owner),GTY_OK);
        check_equal(gty_win32_hotkeys_close(&blocker),GTY_OK);
        check_equal(gty_win32_hotkeys_close(&probe),GTY_OK);
    }
    it("acquires no native receiver when all slots are explicitly disabled") {
        gty_win32_hotkey disabled[GTY_WIN32_HOTKEY_COUNT] = {0};
        check_equal(gty_win32_hotkeys_open(&owner,disabled),GTY_OK);
        check_null(owner.window); check_equal(owner.mask,0u); check_equal(owner.thread,(DWORD)0u);
        check_equal(gty_win32_hotkeys_close(&owner),GTY_OK);
    }
    it("rejects malformed and duplicate requests before acquiring a registration") {
        const gty_win32_hotkey bad[] = {{0,MOD_CONTROL},{VK_F12,MOD_CONTROL},{'A',0},{'A',MOD_SHIFT},
            {'A',MOD_CONTROL|MOD_NOREPEAT},{256,MOD_CONTROL},{VK_CONTROL,MOD_ALT}};
        check_equal(gty_win32_hotkeys_open(NULL,keys),GTY_INVALID_ARGUMENT);
        check_equal(gty_win32_hotkeys_open(&owner,NULL),GTY_INVALID_ARGUMENT);
        for (size_t i = 0u; i < sizeof(bad)/sizeof(*bad); ++i) {
            gty_win32_hotkey saved = keys[1]; keys[1] = bad[i];
            check_equal(gty_win32_hotkeys_open(&owner,keys),GTY_INVALID_DATA); keys[1] = saved;
            check_null(owner.window); check_equal(owner.mask,0u); check_equal(owner.error,(DWORD)0u);
        }
        keys[2] = keys[0]; check_equal(gty_win32_hotkeys_open(&owner,keys),GTY_INVALID_DATA); check_null(owner.window);
    }
    it("copies three registrations and decodes only live exact message payloads") {
        check_equal(gty_win32_hotkeys_open(&owner,keys),GTY_OK); check_not_null(owner.window);
        check_equal(owner.mask,7u); check_equal(GetWindowThreadProcessId(owner.window,NULL),GetCurrentThreadId());
        check_false(IsWindowVisible(owner.window) != 0);
        for (unsigned i = 0u; i < GTY_WIN32_HOTKEY_COUNT; ++i) {
            unsigned slot = 99u;
            check_equal(gty_win32_hotkeys_decode(&owner,i,MAKELPARAM(keys[i].modifiers,keys[i].key),&slot),GTY_OK);
            check_equal(slot,i); keys[i] = (gty_win32_hotkey){0};
        }
        unsigned slot = 99u;
        check_equal(gty_win32_hotkeys_decode(&owner,3u,0,&slot),GTY_INVALID_DATA); check_equal(slot,99u);
        check_equal(gty_win32_hotkeys_decode(&owner,0u,MAKELPARAM(MOD_ALT,VK_F11),&slot),GTY_INVALID_DATA); check_equal(slot,99u);
        check_equal(gty_win32_hotkeys_decode(&owner,0u,MAKELPARAM(MOD_CONTROL|MOD_ALT|MOD_SHIFT,VK_F10),&slot),GTY_INVALID_DATA);
        check_equal(gty_win32_hotkeys_decode(&owner,0u,0,NULL),GTY_INVALID_ARGUMENT);
        HWND previous = owner.window; check_equal(gty_win32_hotkeys_open(&owner,keys),GTY_INVALID_STATE);
        check_true(owner.window == previous); check_equal(owner.mask,7u);
    }
    it("copies an aliased request and rejects decoding disabled slots") {
        owner.keys[0] = keys[0]; owner.keys[2] = keys[2];
        check_equal(gty_win32_hotkeys_open(&owner,owner.keys),GTY_OK);
        check_equal(owner.mask,5u); check_equal(owner.keys[0].key,keys[0].key); check_equal(owner.keys[2].key,keys[2].key);
        unsigned slot = 99u;
        check_equal(gty_win32_hotkeys_decode(&owner,1u,0,&slot),GTY_INVALID_DATA); check_equal(slot,99u);
    }
    for (unsigned conflict = 0u; conflict < GTY_WIN32_HOTKEY_COUNT; ++conflict) {
    it("unwinds only acquired keys on an actual registration conflict at slot=%u",conflict) {
        gty_win32_hotkey held[GTY_WIN32_HOTKEY_COUNT] = {keys[conflict]};
        check_equal(gty_win32_hotkeys_open(&blocker,held),GTY_OK);
        check_equal(gty_win32_hotkeys_open(&owner,keys),GTY_DEPENDENCY_ERROR);
        info("RegisterHotKey conflict slot=%u error=%lu",conflict,(unsigned long)owner.error);
        check_not_equal(owner.error,(DWORD)0u); check_null(owner.window); check_equal(owner.mask,0u);
        check_equal(gty_win32_hotkeys_open(&probe,held),GTY_DEPENDENCY_ERROR); check_null(probe.window);
        /* The first owner is still registered, and failed open leaked none of
         * its earlier successful slots. Reacquisition follows explicit close. */
        check_equal(gty_win32_hotkeys_close(&blocker),GTY_OK);
        check_equal(gty_win32_hotkeys_open(&probe,keys),GTY_OK); check_equal(probe.mask,7u);
    }
    }
    it("rejects release and decode from another GUI thread without changing the live owner") {
        check_equal(gty_win32_hotkeys_open(&owner,keys),GTY_OK); HWND previous = owner.window;
        request = (hotkey_thread){.owner=&owner,.slot=99u};
        thread = CreateThread(NULL,0u,hotkey_foreign,&request,0u,NULL); check_not_null(thread);
        check_equal(WaitForSingleObject(thread,5000u),(DWORD)WAIT_OBJECT_0);
        check_equal(request.close,GTY_INVALID_STATE); check_equal(request.decode,GTY_INVALID_STATE); check_equal(request.slot,99u);
        check_true(owner.window == previous); check_equal(owner.mask,7u);
    }
    it("drains only its receiver messages before destruction and releases bindings for a new owner") {
        check_equal(gty_win32_hotkeys_open(&owner,keys),GTY_OK);
        gty_win32_hotkey other[GTY_WIN32_HOTKEY_COUNT] = {{VK_F8,MOD_CONTROL|MOD_ALT|MOD_SHIFT}};
        check_equal(gty_win32_hotkeys_open(&blocker,other),GTY_OK);
        check_true(PostMessageW(owner.window,WM_HOTKEY,0u,MAKELPARAM(keys[0].modifiers,keys[0].key)) != 0);
        check_true(PostMessageW(blocker.window,WM_HOTKEY,0u,MAKELPARAM(other[0].modifiers,other[0].key)) != 0);
        HWND previous = owner.window; check_equal(gty_win32_hotkeys_close(&owner),GTY_OK); check_false(IsWindow(previous) != 0);
        MSG message; check_true(PeekMessageW(&message,NULL,WM_HOTKEY,WM_HOTKEY,PM_REMOVE) != 0);
        check_true(message.hwnd == blocker.window); check_false(PeekMessageW(&message,NULL,WM_HOTKEY,WM_HOTKEY,PM_REMOVE) != 0);
        check_equal(gty_win32_hotkeys_open(&probe,keys),GTY_OK);
    }
    it("stops native release at the first failure while retaining later registrations and the receiver") {
        check_equal(gty_win32_hotkeys_open(&owner,keys),GTY_OK); HWND previous = owner.window;
        check_true(UnregisterHotKey(owner.window,1) != 0); removed_registration = true;
        check_equal(gty_win32_hotkeys_close(&owner),GTY_DEPENDENCY_ERROR);
        check_equal(owner.mask,6u); check_true(owner.window == previous); check_true(IsWindow(previous) != 0);
        check_not_equal(owner.error,(DWORD)0u);
        gty_win32_hotkey last[GTY_WIN32_HOTKEY_COUNT] = {keys[2]};
        check_equal(gty_win32_hotkeys_open(&probe,last),GTY_DEPENDENCY_ERROR); check_null(probe.window);
        gty_win32_hotkey first[GTY_WIN32_HOTKEY_COUNT] = {keys[0]};
        check_equal(gty_win32_hotkeys_open(&probe,first),GTY_OK);
    }
    it("keeps native GUI resource usage stable across explicit owner lifetimes") {
        gty_win32_hotkey held[GTY_WIN32_HOTKEY_COUNT] = {{VK_F8,MOD_CONTROL|MOD_ALT|MOD_SHIFT}};
        check_equal(gty_win32_hotkeys_open(&blocker,held),GTY_OK);
        DWORD before = GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS); check_not_equal(before,(DWORD)0u);
        for (unsigned i = 0u; i < 32u; ++i) {
            check_equal(gty_win32_hotkeys_open(&owner,keys),GTY_OK);
            check_equal(gty_win32_hotkeys_close(&owner),GTY_OK); check_null(owner.window); check_equal(owner.mask,0u);
        }
        check_equal(GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS),before);
    }
}
