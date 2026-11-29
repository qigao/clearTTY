#ifndef CLEARTTY_RENDER_SOURCE_POSIX_H
#define CLEARTTY_RENDER_SOURCE_POSIX_H

#include <cleartty/termio_posix_worker.h>
#include <cleartty/render_scene.h>

/* Complete native implementation of the existing six-method RenderSource
 * contract, independent of the graphics backend. The borrowed context must
 * be non-NULL and survive the scene; the source identity is the actual
 * gty_termio returned by gty_termio_launch (no cast or proxy owner).
 * All source calls use the worker's single serialized controller; scene
 * and host must not consume the same source's damage concurrently.
 * Dimensions/snapshot/metrics/theme/sync release are synchronous owner
 * requests. Resize uses the existing exact operation ACK. The worker
 * and all caller storage remain pinned through acknowledgement.
 * A scene may borrow several live or normally completed workers; their
 * destruction follows scene/renderer retirement. A Session can lend the same
 * identity to this source. This does not create a window or graphics device. */
gty_render_source_backend gty_posix_render_source_backend(void *context);

#endif
