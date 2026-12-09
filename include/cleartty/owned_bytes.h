#ifndef CLEARTTY_OWNED_BYTES_H
#define CLEARTTY_OWNED_BYTES_H
#include <cleartty/allocation.h>
#include <cleartty/status.h>
#include <core/vstr.h>

/* Exclusive immutable bytes and copied original allocator. No live owner copies
 * or separate free of bytes.data; views borrow until destroy. Context/code must
 * survive destruction, including after the producer has retired. */
typedef struct cleartty_owned_bytes { vstr bytes; stl_allocator allocator; } cleartty_owned_bytes;
/* Copies arbitrary0..maximum payload bytes plus NUL in one selected allocation.
 * Required valid allocator/view/output, output entirely zero. Resource owners
 * supply maximum explicitly; this primitive does not select protocol limits.
 * INVALID_ARGUMENT for invalid inputs, INVALID_STATE for nonempty output,
 * CAPACITY_EXCEEDED for maximum/len+1 overflow or selected refusal, OUT_OF_MEMORY
 * for selected OOM. Errors preserve output; no retry or allocator substitution.
 * Example: copy(allocator,view,limit,&owned); use owned.bytes; destroy(&owned). */
cleartty_status cleartty_owned_bytes_copy(stl_allocator allocator,vstr bytes,size_t maximum,cleartty_owned_bytes *out);
void cleartty_owned_bytes_destroy(cleartty_owned_bytes *bytes); /* NULL/empty allowed; clears owner. */
#endif
