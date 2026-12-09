#ifndef CLEARTTY_IMAGE_MEDIA_WIN32_H
#define CLEARTTY_IMAGE_MEDIA_WIN32_H
#include <cleartty/image.h>
#include <cleartty/allocation.h>

/* Native parser adapter. Uses only the requested medium, no alternate paths.
 * Required allocator is copied by value; context is unused (NULL allowed).
 * Callbacks/context survive output destruction. UTF-16 name/path/
 * temporary-directory scratch releases through the selected allocator at its
 * exact original size before return. Result owns selected binary bytes and
 * is released with cleartty_owned_bytes_destroy. OOM/capacity errors preserve out and do not consume
 * a temporary source. No allocator substitution/retry. Implements the existing
 * cleartty_image_read_fn contract; regular-file identity and temporary deletion are
 * checked on open handles. Example: read_image_source(a,NULL,&source,&bytes). */
cleartty_status win32_read_image_source(stl_allocator allocator, void *context,
    const cleartty_image_source *source, cleartty_owned_bytes *out);
#endif
