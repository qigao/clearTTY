#ifndef CLEARTTY_FILE_WATCH_H
#define CLEARTTY_FILE_WATCH_H
#include <cleartty/allocation.h>
#include <cleartty/status.h>
#include <core/vstr.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct cleartty_file_watch cleartty_file_watch;
typedef struct cleartty_file_watch_input { vstr path; size_t maximum_bytes; } cleartty_file_watch_input;
typedef struct cleartty_file_watch_snapshot {
    vstr path, text;
    uint64_t device, object, object_high;
} cleartty_file_watch_snapshot;
/* Single exclusive controller. Copies input snapshots after arming native
 * notifications for all local parent/ancestor directories. Relative paths resolve
 * once against the current directory; no search. Win32 ordinary local paths only;
 * remote/device/ADS paths reject. Exact input order (including repeats) is kept.
 * Positive directory_limit bounds unique notification handles; maximum_bytes
 * bounds aggregate text and each input has a positive <=maximum_bytes cap.
 * Selected allocator owns metadata, native/request paths and immutable source
 * path/text payloads; its context/code outlive close. No extra thread.
 * out initially NULL. After owner allocation, EVERY non-NULL output transfers
 * even on error; caller must close it. Invalid input before allocation preserves
 * out. No retry/recovery. Example: create(a,inputs,n,128,limit,&watch); close(&watch).
 * Initial captured contents describe disk at activation, not archived settings. */
cleartty_status cleartty_file_watch_create(stl_allocator allocator, const cleartty_file_watch_input *inputs,
    size_t count, size_t directory_limit, size_t maximum_bytes, cleartty_file_watch **out);
/* Nonblocking native-event observation only, with no source-file IO. Rearm each
 * signaled handle; out_notified means directory activity and may be unrelated.
 * Failure latches the error and preserves output. Poll returns that error on
 * subsequent calls without IO. Caller coalesces/debounces before refresh, so a
 * save's transient sharing/partial-write state isn't read before its deadline. */
cleartty_status cleartty_file_watch_poll(cleartty_file_watch *watch, bool *out_notified);
/* Explicit synchronous comparison after a coalesced notification or activation
 * reconciliation. Read complete bounded same-handle snapshots of exact inputs.
 * Unrelated activity/unchanged bytes return OK/false; replacement identity counts
 * as change. Success replaces snapshots; failure preserves them, latches the
 * error and preserves out_changed. No retry after an unreadable/bad source.
 * Peak text includes old+candidate aggregates plus one capped read before refusal.
 * Source views must not be retained across poll/refresh/close. Example: refresh(w,&changed). */
cleartty_status cleartty_file_watch_refresh(cleartty_file_watch *watch, bool *out_changed);
/* Borrowed current activation/comparison snapshot. Valid only after successful
 * create and while the owner remains healthy. No IO/allocation; invalid arguments
 * preserve output. Borrow ends at next poll/refresh/close. Example: snapshot(w,0,&file). */
cleartty_status cleartty_file_watch_snapshot_at(const cleartty_file_watch *watch, size_t index, cleartty_file_watch_snapshot *out);
/* Stops every notification exactly once, releases all storage and clears owner.
 * NULL slot is INVALID_ARGUMENT; empty slot is OK. Native close failure still
 * consumes the owner and reports IO_ERROR: its handle cannot be reused/retried.
 * No callbacks/buffers survive close. Required after partial construction too. */
cleartty_status cleartty_file_watch_close(cleartty_file_watch **owner);
#endif
