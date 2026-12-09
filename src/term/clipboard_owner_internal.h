#ifndef CLEARTTY_CLIPBOARD_OWNER_INTERNAL_H
#define CLEARTTY_CLIPBOARD_OWNER_INTERNAL_H

#include <cleartty/clipboard.h>

enum { CLIPBOARD_QUEUE_COUNT = 31, CLIPBOARD_QUEUE_BYTES = 65536 };
typedef struct clipboard_exchange_message {
    size_t bytes, length;
    char selection;
    bool query;
    /* UTF-8 payload immediately follows the fixed header in this block. */
} clipboard_exchange_message;

/* Initially zero, exclusive terminal owner access (Win32 lock or POSIX
 * worker). The active message is borrowed by the serialized controller
 * until finish, but remains charged and owned here. No callback under
 * the terminal owner lock, no controller access to the queue itself. */
typedef struct clipboard_owner {
    clipboard_exchange_message *pending[CLIPBOARD_QUEUE_COUNT];
    clipboard_exchange_message *active;
    size_t head, count, bytes;
} clipboard_owner;

cleartty_status clipboard_owner_enqueue(clipboard_owner *owner, stl_allocator allocator,
    const cleartty_osc52_request *request);
const clipboard_exchange_message *clipboard_owner_take(clipboard_owner *owner);
void clipboard_owner_finish(clipboard_owner *owner, stl_allocator allocator);
/* After all producer and controller borrows end, including failed ACK. */
void clipboard_owner_discard(clipboard_owner *owner, stl_allocator allocator);
/* Controller only; synchronous port call. On successful read, returns a
 * selected owned raw OSC52 reply; write returns no reply. Always retires
 * the port's result using its actual allocator, including partial failure.
 * Caller supplies empty reply; native input admission remains separate. */
cleartty_status clipboard_message_exchange(const clipboard_exchange_message *message,
    stl_allocator allocator, const cleartty_clipboard_port *port, cleartty_owned_bytes *reply);
#endif
