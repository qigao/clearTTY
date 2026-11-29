#ifndef CLEARTTY_CLIPBOARD_OWNER_INTERNAL_H
#define CLEARTTY_CLIPBOARD_OWNER_INTERNAL_H

#include <cleartty/clipboard.h>

enum { GTY_CLIPBOARD_QUEUE_COUNT = 31, GTY_CLIPBOARD_QUEUE_BYTES = 65536 };
typedef struct gty_clipboard_message {
    size_t bytes, length;
    char selection;
    bool query;
    /* UTF-8 payload immediately follows the fixed header in this block. */
} gty_clipboard_message;

/* Initially zero, exclusive terminal owner access (Win32 lock or POSIX
 * worker). The active message is borrowed by the serialized controller
 * until finish, but remains charged and owned here. No callback under
 * the terminal owner lock, no controller access to the queue itself. */
typedef struct gty_clipboard_owner {
    gty_clipboard_message *pending[GTY_CLIPBOARD_QUEUE_COUNT];
    gty_clipboard_message *active;
    size_t head, count, bytes;
} gty_clipboard_owner;

gty_status gty_clipboard_owner_enqueue(gty_clipboard_owner *owner, stl_allocator allocator,
    const gty_osc52_request *request);
const gty_clipboard_message *gty_clipboard_owner_take(gty_clipboard_owner *owner);
void gty_clipboard_owner_finish(gty_clipboard_owner *owner, stl_allocator allocator);
/* After all producer and controller borrows end, including failed ACK. */
void gty_clipboard_owner_discard(gty_clipboard_owner *owner, stl_allocator allocator);
/* Controller only; synchronous port call. On successful read, returns a
 * selected owned raw OSC52 reply; write returns no reply. Always retires
 * the port's result using its actual allocator, including partial failure.
 * Caller supplies empty reply; native input admission remains separate. */
gty_status gty_clipboard_message_exchange(const gty_clipboard_message *message,
    stl_allocator allocator, const gty_clipboard_port *port, gty_owned_bytes *reply);
#endif
