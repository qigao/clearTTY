#ifndef CLEARTTY_DROP_WIN32_H
#define CLEARTTY_DROP_WIN32_H
#include <cleartty/drop.h>
#include <cleartty/allocation.h>
#include <windows.h>
#include <shellapi.h>
/* GUI-thread synchronous HDROP borrow. Does NOT call DragFinish; the message
 * owner must finish exactly once, including when this fails. Unicode DROPFILES
 * only, at most128 paths/64KiB UTF8. Scratch uses the selected allocator and
 * expires before return. On success owns selected output bytes; requires zero owner, unchanged on failure. */
gty_status gty_win32_drop_text(stl_allocator allocator, HDROP drop, gty_drop_mode mode, gty_owned_bytes *out);
#endif
