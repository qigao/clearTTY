#include "clipboard_owner_internal.h"
#include "../common/owned_bytes_internal.h"
#include <stdlib.h>
#include <string.h>

gty_status gty_clipboard_owner_enqueue(gty_clipboard_owner *owner, stl_allocator allocator,
    const gty_osc52_request *request) {
    const size_t bytes = sizeof(gty_clipboard_message) + request->text.len;
    if (owner->count == GTY_CLIPBOARD_QUEUE_COUNT ||
        bytes > GTY_CLIPBOARD_QUEUE_BYTES - owner->bytes)
        return GTY_CAPACITY_EXCEEDED;
    void *storage = NULL;
    size_t extent;
    const gty_status status = gty_array_allocate(allocator, bytes, 1u, &storage, &extent);
    if (status != GTY_OK) return status;
    gty_clipboard_message *message = storage;
    message->bytes = extent;
    message->length = request->text.len;
    message->query = request->query;
    message->selection = request->selection;
    if (request->text.len != 0u) memcpy(message + 1, request->text.data, request->text.len);
    owner->pending[(owner->head + owner->count) % GTY_CLIPBOARD_QUEUE_COUNT] = message;
    ++owner->count;
    owner->bytes += extent;
    return GTY_OK;
}

const gty_clipboard_message *gty_clipboard_owner_take(gty_clipboard_owner *owner) {
    if (owner->active != NULL) abort(); /* Controller already has a borrow. */
    if (owner->count == 0u) return NULL;
    owner->active = owner->pending[owner->head];
    owner->pending[owner->head] = NULL;
    owner->head = (owner->head + 1u) % GTY_CLIPBOARD_QUEUE_COUNT;
    --owner->count;
    return owner->active;
}

void gty_clipboard_owner_finish(gty_clipboard_owner *owner, stl_allocator allocator) {
    gty_clipboard_message *message = owner->active;
    if (message == NULL) abort();
    owner->bytes -= message->bytes;
    allocator.deallocate(allocator.context, message, message->bytes);
    owner->active = NULL;
}

void gty_clipboard_owner_discard(gty_clipboard_owner *owner, stl_allocator allocator) {
    if (owner->active != NULL) gty_clipboard_owner_finish(owner, allocator);
    while (gty_clipboard_owner_take(owner) != NULL)
        gty_clipboard_owner_finish(owner, allocator);
}

gty_status gty_clipboard_message_exchange(const gty_clipboard_message *message,
    stl_allocator allocator, const gty_clipboard_port *port, gty_owned_bytes *reply) {
    gty_clipboard_port selected = *port;
    if (!message->query)
        return gty_clipboard_port_write(&selected, vstr_from_buf((const char *)(message + 1), message->length));
    gty_owned_bytes text = {0};
    gty_status status = gty_clipboard_port_read(&selected, allocator, GTY_OSC52_MAX_TEXT_BYTES, &text);
    if (status == GTY_OK && (text.bytes.data == NULL || !gty_owned_bytes_matches(&text, allocator)))
        status = GTY_INVALID_DATA;
    if (status == GTY_OK) status = gty_osc52_reply(allocator, message->selection, text.bytes, reply);
    gty_owned_bytes_destroy(&text);
    return status;
}
