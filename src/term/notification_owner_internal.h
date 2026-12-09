#ifndef CLEARTTY_NOTIFICATION_OWNER_INTERNAL_H
#define CLEARTTY_NOTIFICATION_OWNER_INTERNAL_H

#include <cleartty/notification.h>
#include <cleartty/allocation.h>

enum { NOTIFICATION_QUEUE_COUNT = CLEARTTY_NOTIFICATION_QUEUE_SLOTS - 1 };

/* Zero-initialized private owner. Allocate one typed block only when the
 * immutable launch policy admits notifications. All queue access belongs to
 * the terminal owner (Win32 terminal lock or POSIX worker), never concurrently.
 * Records are complete values; no per-message allocation or borrowed slot. */
typedef struct notification_queue_owner {
    cleartty_notification *records;
    size_t head, count;
} notification_queue_owner;

cleartty_status notification_owner_init(notification_queue_owner *owner, stl_allocator allocator);
cleartty_status notification_owner_enqueue(notification_queue_owner *owner, const cleartty_notification *value);
/* Disabled/empty returns TIMEOUT, preserving output. Accepted records were
 * validated at admission, and are transferred exactly once in FIFO order. */
cleartty_status notification_owner_take(notification_queue_owner *owner, cleartty_notification *out);
/* Exclusive teardown after owner retirement, or unpublished launch failure. */
void notification_owner_discard(notification_queue_owner *owner, stl_allocator allocator);
#endif
