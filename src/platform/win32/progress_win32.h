#ifndef CLEARTTY_PROGRESS_WIN32_H
#define CLEARTTY_PROGRESS_WIN32_H
#include <cleartty/progress.h>
#include <windows.h>

/* Unique GUI owner embedded in a stable app until native callbacks unwind.
 * No retained COM object, allocation, worker or Session/HWND borrow elsewhere.
 * Only the last successful presentation is cached; Session remains the truth.
 * prepare BEFORE CreateWindow. ready only on the actual registered shell message.
 * publish is latest-value presentation, not an event queue. Nested publish is
 * deferred; close invalidates in-flight work. All COM borrows release before
 * publish returns, including reentrant destruction. */
typedef struct win32_progress {
    UINT message;
    DWORD thread;
    HWND window;
    cleartty_progress presented;
    bool published, busy;
    uint64_t generation;
} win32_progress;
cleartty_status win32_progress_prepare(win32_progress *owner);
cleartty_status win32_progress_ready(win32_progress *owner, HWND window);
/* desired validated before OS calls. No taskbar message yet => no OS write.
 * Reentrant close => CLOSED, new shell generation => no cache commit; next
 * publication uses latest Session state. Native errors => DEPENDENCY_ERROR,
 * cache unchanged; caller stops the window, never retries a partial write.
 * Cancellation takes precedence over the canceled native call's HRESULT;
 * live-window failures still propagate unchanged. Scoped cleanup always runs.
 * Identical successful value => no OS call. Hidden initial value needs no COM.
 * Example: publish(owner, enabled ? session_progress : hidden). */
cleartty_status win32_progress_publish(win32_progress *owner, cleartty_progress desired);
cleartty_status win32_progress_close(win32_progress *owner);
#endif
