#ifndef CLEARTTY_NOTIFICATION_OWNER_INTERNAL_H
#define CLEARTTY_NOTIFICATION_OWNER_INTERNAL_H

#include <cleartty/notification.h>
#include <cleartty/allocation.h>

enum { GTY_NOTIFICATION_QUEUE_COUNT = GTY_NOTIFICATION_QUEUE_SLOTS - 1 };

/* Zero-initialized private owner. Allocate one typed block only when the
 * immutable launch policy admits notifications. All queue access belongs to
 * the terminal owner (Win32 terminal lock or POSIX worker), never concurrently.
 * Records are complete values; no per-message allocation or borrowed slot. */
typedef struct gty_notification_owner {
    gty_notification *records;
    size_t head, count;
} gty_notification_owner;

gty_status gty_notification_owner_init(gty_notification_owner *owner, stl_allocator allocator);
gty_status gty_notification_owner_enqueue(gty_notification_owner *owner, const gty_notification *value);
/* Disabled/empty returns TIMEOUT, preserving output. Accepted records were
 * validated at admission, and are transferred exactly once in FIFO order. */
gty_status gty_notification_owner_take(gty_notification_owner *owner, gty_notification *out);
/* Exclusive teardown after owner retirement, or unpublished launch failure. */
void gty_notification_owner_discard(gty_notification_owner *owner, stl_allocator allocator);
#endif
