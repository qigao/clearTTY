#ifndef CLEARTTY_TERMIO_SELECTION_INTERNAL_H
#define CLEARTTY_TERMIO_SELECTION_INTERNAL_H

#include <cleartty/termio.h>

/* Copies only the selected logical range under the native selection owner.
 * An absent selection produces empty text. Capacity includes the final NUL. */
cleartty_status termio_copy_selection(cleartty_termio *io, char *destination,
    size_t capacity, size_t *out_length);

#endif
