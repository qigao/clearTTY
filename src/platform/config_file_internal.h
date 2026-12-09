#ifndef CLEARTTY_CONFIG_FILE_INTERNAL_H
#define CLEARTTY_CONFIG_FILE_INTERNAL_H

#include <cleartty/config_source.h>

/* cleartty_config_reader compatible, context borrows the selected allocator. */
cleartty_status native_config_read(void *context, vstr parent, vstr name,
    size_t max_bytes, cleartty_config_file *out);

/* Check the loaded file identity and bytes, then publish a sibling stage.
 * A stale snapshot is rejected. Success consumes the staging file. */
cleartty_status native_config_replace(stl_allocator allocator, const cleartty_config_file *expected,
    vstr contents, bool *published);

#endif
