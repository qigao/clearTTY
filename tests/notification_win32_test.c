#include "../src/platform/win32/notification_win32.h"
#include <tinytest.h>
#include <shellapi.h>
#include <limits.h>

suite("native balloon notification ownership") {
    static win32_notification owner;
    static cleartty_notification value;
    before_each() {
        owner=(win32_notification){0};
        check_equal(cleartty_notification_decode(vstr_from_cstr("777;notify;ClearTTY test;\xe4\xb8\xad\xf0\x9f\x98\x80"),&value),CLEARTTY_OK);
    }
    after_each() {
        check_equal(win32_notification_close(&owner),CLEARTTY_OK);
        MSG message; while (PeekMessageW(&message,NULL,0u,0u,PM_REMOVE)) {}
    }
    it("owns one hidden receiver and one balloon without overwriting a live UID") {
        check_equal(win32_notification_open(&owner),CLEARTTY_OK); check_not_null(owner.window);
        check_false(IsWindowVisible(owner.window)!=0);
        check_equal(win32_notification_show(&owner,&value,100u),CLEARTTY_OK); check_true(owner.registered);
        UINT first=owner.uid; check_not_equal(first,0u); check_equal(owner.deadline_ms,UINT64_C(30100));
        check_equal(win32_notification_show(&owner,&value,200u),CLEARTTY_INVALID_STATE); check_equal(owner.uid,first);
        check_equal(win32_notification_clear(&owner),CLEARTTY_OK); check_false(owner.registered);
        check_equal(win32_notification_show(&owner,&value,200u),CLEARTTY_OK); check_greater(owner.uid,first);
        check_equal(win32_notification_close(&owner),CLEARTTY_OK); check_null(owner.window);
    }
    it("rejects invalid payload issuer exhaustion and deadline overflow before adding an icon") {
        check_equal(win32_notification_open(&owner),CLEARTTY_OK);
        value.body_length=0u;
        check_equal(win32_notification_show(&owner,&value,0u),CLEARTTY_INVALID_ARGUMENT); check_false(owner.registered);
        value.body_length=7u; /* Chinese3+emoji4. */
        owner.issued=UINT_MAX;
        check_equal(win32_notification_show(&owner,&value,0u),CLEARTTY_CAPACITY_EXCEEDED);
        owner.issued=0u;
        check_equal(win32_notification_show(&owner,&value,UINT64_MAX),CLEARTTY_CAPACITY_EXCEEDED); check_equal(owner.issued,0u);
    }
}
