#ifndef CLEARTTY_RENDER_SOURCE_NATIVE_H
#define CLEARTTY_RENDER_SOURCE_NATIVE_H

#include <cleartty/render_scene.h>

/* The single native RenderSource implementation is compiled into the
 * selected native transport library, independent of any GPU/window host.
 * A non-NULL borrowed context survives all scenes using this provider.
 * Every source is the actual cleartty_termio borrowed from its live Session
 * (or returned by cleartty_termio_launch), never a cast or proxy.
 * All operations obey the native TermIO ownership contracts. POSIX scene
 * calls run on its serialized controller and acknowledge the worker;
 * Windows retains the existing synchronized native render-owner calls.
 * One damage consumer per source; end all renderer/source borrows before
 * Session retirement. No context creation, frame presentation or GPU
 * completion is implied by a source operation ACK. */
cleartty_render_source_backend cleartty_native_render_source_backend(void *context);

#endif
