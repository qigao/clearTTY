#ifndef CLEARTTY_COLORS_INTERNAL_H
#define CLEARTTY_COLORS_INTERNAL_H
#include <cleartty/vt_parser.h>
#include <core/vstr.h>
/* Complete OSC payload, no introducer/terminator. Single parser owner; copies
 * candidate state and synchronously borrows the final reply through parser sink.
 * Reply owns one exact selected Screen-allocator extent; allocation/sink failure
 * destroys it without committing colors, override provenance or damage. */
gty_status gty_osc_colors(gty_vt_parser *parser, vstr command, bool bel);
#endif
