#ifndef CLEARTTY_CONTROL_H
#define CLEARTTY_CONTROL_H

#include <cleartty/config.h>
#include <cleartty/allocation.h>
#include <cleartty/render.h>
#include <cmeta/interface.h>

#define CLEARTTY_RENDER_SERVICE_METHODS(X, I) \
    X(I, R0, bool, begin_frame, _) \
    X(I, V1, void, submit, const cleartty_pass *, pass) \
    X(I, V0, void, present, _)

CMETA_INTERFACE(cleartty_render_service, CLEARTTY_RENDER_SERVICE_METHODS);

typedef struct cleartty_control_runtime cleartty_control_runtime;

/* One synchronous owner. Required allocator owns the fixed typed service root;
 * copied context/code and borrowed backend survive stop/destroy. Config is copied.
 * Failure returns NULL and sets required out_status, preserving allocation/native
 * status and releasing partial root. No default allocator. Service views require
 * quiescence before stop/destroy; never copy live owner or use views after stop.
 * Example: create(allocator,&recording,&config,&status). */
cleartty_control_runtime *cleartty_control_create(stl_allocator allocator,cleartty_recording_backend *backend,
                                        const cleartty_renderer_config *config,
                                        cleartty_status *out_status);
/* Returned service borrows runtime and is invalidated by stop/destroy. */
cleartty_render_service *cleartty_control_render_service(cleartty_control_runtime *runtime);
cleartty_status cleartty_control_stop(cleartty_control_runtime *runtime);
/* NULL is OK. Success stops and releases through the copied descriptor.
 * Failure keeps ownership with caller; no live service storage is freed. */
cleartty_status cleartty_control_destroy(cleartty_control_runtime *runtime);

#endif
