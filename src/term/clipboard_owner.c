#include "clipboard_owner_internal.h"
#include "../common/owned_bytes_internal.h"
#include <stdlib.h>
#include <string.h>

cleartty_status clipboard_owner_enqueue(clipboard_owner *owner, stl_allocator allocator,
    const cleartty_osc52_request *request) {
    const size_t bytes = sizeof(clipboard_exchange_message) + request->text.len;
    if (owner->count == CLIPBOARD_QUEUE_COUNT ||
        bytes > CLIPBOARD_QUEUE_BYTES - owner->bytes)
        return CLEARTTY_CAPACITY_EXCEEDED;
    void *storage = NULL;
    size_t extent;
    const cleartty_status status = array_allocate(allocator, bytes, 1u, &storage, &extent);
    if (status != CLEARTTY_OK) return status;
    clipboard_exchange_message *message = storage;
    message->bytes = extent;
    message->length = request->text.len;
    message->query = request->query;
    message->selection = request->selection;
    if (request->text.len != 0u) memcpy(message + 1, request->text.data, request->text.len);
    owner->pending[(owner->head + owner->count) % CLIPBOARD_QUEUE_COUNT] = message;
    ++owner->count;
    owner->bytes += extent;
    return CLEARTTY_OK;
}

const clipboard_exchange_message *clipboard_owner_take(clipboard_owner *owner) {
    if (owner->active != NULL) abort(); /* Controller already has a borrow. */
    if (owner->count == 0u) return NULL;
    owner->active = owner->pending[owner->head];
    owner->pending[owner->head] = NULL;
    owner->head = (owner->head + 1u) % CLIPBOARD_QUEUE_COUNT;
    --owner->count;
    return owner->active;
}

void clipboard_owner_finish(clipboard_owner *owner, stl_allocator allocator) {
    clipboard_exchange_message *message = owner->active;
    if (message == NULL) abort();
    owner->bytes -= message->bytes;
    allocator.deallocate(allocator.context, message, message->bytes);
    owner->active = NULL;
}

void clipboard_owner_discard(clipboard_owner *owner, stl_allocator allocator) {
    if (owner->active != NULL) clipboard_owner_finish(owner, allocator);
    while (clipboard_owner_take(owner) != NULL)
        clipboard_owner_finish(owner, allocator);
}

cleartty_status clipboard_message_exchange(const clipboard_exchange_message *message,
    stl_allocator allocator, const cleartty_clipboard_port *port, cleartty_owned_bytes *reply) {
    cleartty_clipboard_port selected = *port;
    if (!message->query)
        return cleartty_clipboard_port_write(&selected, vstr_from_buf((const char *)(message + 1), message->length));
    cleartty_owned_bytes text = {0};
    cleartty_status status = cleartty_clipboard_port_read(&selected, allocator, CLEARTTY_OSC52_MAX_TEXT_BYTES, &text);
    if (status == CLEARTTY_OK && (text.bytes.data == NULL || !owned_bytes_matches(&text, allocator)))
        status = CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK) status = cleartty_osc52_reply(allocator, message->selection, text.bytes, reply);
    cleartty_owned_bytes_destroy(&text);
    return status;
}
