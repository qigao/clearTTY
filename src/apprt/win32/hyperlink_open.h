#ifndef CLEARTTY_WIN32_HYPERLINK_OPEN_H
#define CLEARTTY_WIN32_HYPERLINK_OPEN_H
#include <cleartty/hyperlink.h>
/* Synchronous native adapter, called only after gty_hyperlink_open admission.
 * context is the owner HWND; uri is borrowed until return. */
gty_status gty_win32_open_uri(void *context, vstr uri);
/* Current pointer relative to owner HWND, only when directly over its surface.
 * No cursor movement. Outputs unchanged on error; outside returns (0,0,false). */
gty_status gty_win32_link_pointer(void *context, int *out_x, int *out_y, bool *out_inside);
#endif
