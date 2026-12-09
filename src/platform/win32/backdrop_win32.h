#ifndef CLEARTTY_WIN32_BACKDROP_H
#define CLEARTTY_WIN32_BACKDROP_H
#include <cleartty/status.h>
#include <windows.h>

/* Private native adapter for application window appearance.
 * The sole GUI controller owns the top-level HWND throughout each call. No
 * callbacks, threads, retained references or independent native owner. */
typedef enum win32_backdrop {
    WIN32_BACKDROP_OPAQUE,
    WIN32_BACKDROP_TRANSPARENT,
    WIN32_BACKDROP_ACRYLIC
} win32_backdrop;
/* Read-only admission, without window mutation/allocation. Invalid HWND/mode or
 * child -> INVALID_ARGUMENT; foreign GUI thread or layered surface ->
 * INVALID_STATE. Nonopaque modes require DWM composition; Acrylic additionally
 * requires the system-backdrop attribute (Windows11 22621+). Unavailable/native
 * API failure -> DEPENDENCY_ERROR, with no substituted effect. Opaque admission
 * does not query DWM. Example: check(hwnd, requested_mode) before preparation. */
cleartty_status win32_backdrop_check(HWND window, win32_backdrop mode);
/* before is the last successful requested mode (OPAQUE for a new plain HWND).
 * Checks before/after before mutation; temporary region is always released.
 * An opaque->opaque no-op does not call DWM. Otherwise explicit reapplication
 * is supported even when before==after, e.g. compositor-change notification.
 * A native failure after writes begin may leave partial OS state: the HWND
 * owner must stop/destroy it, not retry or claim rollback. DestroyWindow owns
 * final effect cleanup; this adapter has no persistent handle to release.
 * Example: apply(hwnd, committed_mode, requested_mode), publish on success. */
cleartty_status win32_backdrop_apply(HWND window, win32_backdrop before,
    win32_backdrop after);
#endif
