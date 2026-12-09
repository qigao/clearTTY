#include "notification_owner_internal.h"
#include "../common/allocation_internal.h"

cleartty_status notification_owner_init(notification_queue_owner *owner, stl_allocator allocator) {
    void *storage = NULL;
    size_t bytes;
    const cleartty_status status = array_allocate(allocator, NOTIFICATION_QUEUE_COUNT,
        sizeof(cleartty_notification), &storage, &bytes);
    if (status == CLEARTTY_OK) owner->records = storage;
    return status;
}

cleartty_status notification_owner_enqueue(notification_queue_owner *owner, const cleartty_notification *value) {
    if (!cleartty_notification_valid(value)) return CLEARTTY_INVALID_DATA;
    if (owner->records == NULL) return CLEARTTY_INVALID_STATE;
    if (owner->count == NOTIFICATION_QUEUE_COUNT) return CLEARTTY_CAPACITY_EXCEEDED;
    owner->records[(owner->head + owner->count) % NOTIFICATION_QUEUE_COUNT] = *value;
    ++owner->count;
    return CLEARTTY_OK;
}

cleartty_status notification_owner_take(notification_queue_owner *owner, cleartty_notification *out) {
    if (owner->count == 0u) return CLEARTTY_TIMEOUT;
    *out = owner->records[owner->head];
    owner->head = (owner->head + 1u) % NOTIFICATION_QUEUE_COUNT;
    --owner->count;
    return CLEARTTY_OK;
}

void notification_owner_discard(notification_queue_owner *owner, stl_allocator allocator) {
    if (owner->records != NULL)
        allocator.deallocate(allocator.context, owner->records,
            NOTIFICATION_QUEUE_COUNT * sizeof(cleartty_notification));
    *owner = (notification_queue_owner){0};
}
