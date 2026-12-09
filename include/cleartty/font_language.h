#ifndef CLEARTTY_FONT_LANGUAGE_H
#define CLEARTTY_FONT_LANGUAGE_H
#include <cleartty/allocation.h>
#include <cleartty/status.h>
#include <stdbool.h>

/* Process-wide canonical language scope. Initially {0}; address-stable, no live
 * copy/move. _allocator is private state. Open/close require quiescence of ALL
 * language/Font/Face/plan/Buffer borrowers; no handles cross close/reopen. The
 * allocator/context support concurrent/nested requests and survive close. */
typedef struct cleartty_font_language_owner { stl_allocator _allocator; } cleartty_font_language_owner;
/* Reject invalid/occupied owners or an existing native-heap language list.
 * Open and admit the current locale's default language on this thread before
 * workers start. No replacement locale/heap. Original OOM/CAP/provider error
 * propagates; failed admission rolls back. Example: open(a,&owner); create/use/
 * destroy all Fonts and workers; close(&owner). */
cleartty_status cleartty_font_language_open(stl_allocator allocator,cleartty_font_language_owner *owner);
/* Release canonical strings/nodes, clear default cache and owner. NULL =>
 * INVALID_ARGUMENT; zero owner => OK. Wrong identity/state => INVALID_STATE,
 * preserving ownership. No selected atexit callback survives the context.
 * New Font/language queries require another explicit open after close. */
cleartty_status cleartty_font_language_close(cleartty_font_language_owner *owner);
bool cleartty_font_language_active(const cleartty_font_language_owner *owner);
/* First selected failure is terminal until close. Independent mode reports OK;
 * closed selected mode reports INVALID_STATE, without implicit heap selection. */
cleartty_status cleartty_font_language_status(void);
#endif
