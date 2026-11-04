#ifndef CLEARTTY_NOTIFICATION_WIN32_H
#define CLEARTTY_NOTIFICATION_WIN32_H
#include <cleartty/notification.h>
#include <windows.h>
enum { GTY_WIN32_NOTIFICATION_MESSAGE=WM_APP+27, GTY_WIN32_NOTIFICATION_LEASE_MS=30000 };
/* Private exclusive GUI owner. Open lazily; app subclasses receiver before show.
 * One active balloon, monotonically issued32-bit UID; no target pointer/data.
 * App keeps the Session token and receives version3 callback UID in WPARAM.
 * No worker/OS timer/queue/persistent COM/apartment/shortcut installation.
 * close only after native callbacks have unwound. Errors propagate, no retry;
 * failure preserves registered state for the owning shutdown boundary. */
typedef struct gty_win32_notification {
    HWND window;
    HICON icon; /* LoadIcon shared system resource, not DestroyIcon-owned. */
    DWORD thread;
    UINT restart_message,issued,uid;
    uint64_t generation,deadline_ms;
    bool registered,busy,delete_failed;
} gty_win32_notification;
gty_status gty_win32_notification_open(gty_win32_notification *owner);
gty_status gty_win32_notification_show(gty_win32_notification *owner,const gty_notification *value,uint64_t now_ms);
gty_status gty_win32_notification_clear(gty_win32_notification *owner);
/* Called ONLY on the registered TaskbarCreated message. Invalidates the shell's
 * lost icon/click capability without replaying the old notification. */
gty_status gty_win32_notification_restart(gty_win32_notification *owner);
gty_status gty_win32_notification_close(gty_win32_notification *owner);
#endif
