#ifndef CLEARTTY_WORKSPACE_CAPTURE_FIXTURE_H
#define CLEARTTY_WORKSPACE_CAPTURE_FIXTURE_H
/* Include after the actual private app.c definitions. This invokes its native
 * source and the real Control capture; it does not duplicate capture logic. */
/* Snapshots deliberately outlive native process restart. The fixture chooses
 * that independent domain explicitly; production Save uses process retained. */
/* GUI owner freezes topology for this synchronous borrowed native adapter. */
static gty_status workspace_fixture_capture(stl_allocator allocator,gty_app *requester,gty_workspace **out) {
    if (requester == NULL || requester->process == NULL) return GTY_INVALID_ARGUMENT;
    gty_app_capture capture = {.requester = requester};
    gty_status status = gty_workspace_capture(allocator, gty_workspace_source_bind(&capture, &gty_app_workspace_source_vtable),
        GTY_WORKSPACE_MAX_BYTES, out);
    vec_alloc_destroy(capture.storage); if (capture.memory.bytes != 0u) abort();
    return status;
}
#endif
