#ifndef CLEARTTY_FONT_REFS_INTERNAL_H
#define CLEARTTY_FONT_REFS_INTERNAL_H

#include <atomic/atomic.h>

/* The typed atomic API declares a family of inline operations in a header. */
SALTS_ATOMIC_TYPE(font_refs, uint32_t);

#endif
