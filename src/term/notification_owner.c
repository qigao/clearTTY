#include "notification_owner_internal.h"
#include "../common/allocation_internal.h"

gty_status gty_notification_owner_init(gty_notification_owner *owner, stl_allocator allocator) {
    void *storage = NULL;
    size_t bytes;
    const gty_status status = gty_array_allocate(allocator, GTY_NOTIFICATION_QUEUE_COUNT,
        sizeof(gty_notification), &storage, &bytes);
    if (status == GTY_OK) owner->records = storage;
    return status;
}

gty_status gty_notification_owner_enqueue(gty_notification_owner *owner, const gty_notification *value) {
    if (!gty_notification_valid(value)) return GTY_INVALID_DATA;
    if (owner->records == NULL) return GTY_INVALID_STATE;
    if (owner->count == GTY_NOTIFICATION_QUEUE_COUNT) return GTY_CAPACITY_EXCEEDED;
    owner->records[(owner->head + owner->count) % GTY_NOTIFICATION_QUEUE_COUNT] = *value;
    ++owner->count;
    return GTY_OK;
}

gty_status gty_notification_owner_take(gty_notification_owner *owner, gty_notification *out) {
    if (owner->count == 0u) return GTY_TIMEOUT;
    *out = owner->records[owner->head];
    owner->head = (owner->head + 1u) % GTY_NOTIFICATION_QUEUE_COUNT;
    --owner->count;
    return GTY_OK;
}

void gty_notification_owner_discard(gty_notification_owner *owner, stl_allocator allocator) {
    if (owner->records != NULL)
        allocator.deallocate(allocator.context, owner->records,
            GTY_NOTIFICATION_QUEUE_COUNT * sizeof(gty_notification));
    *owner = (gty_notification_owner){0};
}
