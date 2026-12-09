#ifndef CLEARTTY_OSC52_INTERNAL_H
#define CLEARTTY_OSC52_INTERNAL_H
#include <cleartty/osc52.h>
#include <cleartty/allocation.h>
/* Complete Pc;Pd, no framing. Malformed text/selectors are consumed without a
 * callback; allocator owns decode scratch through the synchronous sink.
 * Resource and sink failures propagate, including sink INVALID_DATA. */
cleartty_status osc52_dispatch(stl_allocator allocator,vstr parameters, unsigned permissions,
    cleartty_vt_clipboard_fn sink, void *context);
#endif
