#ifndef CLEARTTY_WORKSPACE_CAPTURE_FIXTURE_H
#define CLEARTTY_WORKSPACE_CAPTURE_FIXTURE_H
/* Include after the actual private app.c definitions. This invokes its native
 * source and the real Control capture; it does not duplicate capture logic. */
/* Snapshots deliberately outlive native process restart. The fixture chooses
 * that independent domain explicitly; production Save uses process retained. */
/* GUI owner freezes topology for this synchronous borrowed native adapter. */
static cleartty_status workspace_fixture_capture(stl_allocator allocator,win32_app *requester,cleartty_workspace **out) {
    if (requester == NULL || requester->process == NULL) return CLEARTTY_INVALID_ARGUMENT;
    app_capture capture = {.requester = requester};
    cleartty_status status = cleartty_workspace_capture(allocator, cleartty_workspace_source_bind(&capture, &app_workspace_source_vtable),
        CLEARTTY_WORKSPACE_MAX_BYTES, out);
    vec_alloc_destroy(capture.storage); if (capture.memory.bytes != 0u) abort();
    return status;
}
#endif
