#include <cleartty/workspace_save.h>
#include <string.h>
#include "workspace_storage.h"

static gty_status validate_previous(void *context, vstr previous) {
    const stl_allocator *allocator = context;
    gty_workspace *saved = NULL;
    gty_status status = gty_workspace_decode(*allocator, previous, &saved);
    gty_workspace_destroy(saved);
    return status;
}

gty_status gty_workspace_save(stl_allocator allocator, gty_workspace_source source, gty_workspace_writer writer,
    vstr path, size_t max_transcript_bytes, gty_owned_bytes *out_path) {
    if (!gty_allocator_valid(allocator) || out_path == NULL || !gty_workspace_source_valid(&source) || !gty_workspace_writer_valid(&writer) ||
        !vstr_is_valid(path) || path.len == 0u || max_transcript_bytes > GTY_WORKSPACE_MAX_BYTES)
        return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out_path)) return GTY_INVALID_STATE;
    if (path.len > GTY_CONFIG_MAX_PATH_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (!vstr_utf8_valid(path) || memchr(path.data, 0, path.len) != NULL) return GTY_INVALID_DATA;
    gty_owned_bytes destination={0},bytes={0};
    gty_workspace *saved = NULL;
    gty_status status = gty_workspace_source_resolve_path(&source, allocator, &path, &destination);
    if (status==GTY_OK && !gty_owned_bytes_matches(&destination,allocator)) status=GTY_INVALID_DATA;
    size_t length = destination.bytes.len;
    if (status == GTY_OK && length > GTY_CONFIG_MAX_PATH_BYTES) status = GTY_CAPACITY_EXCEEDED;
    if (status == GTY_OK && (length == 0u || !vstr_utf8_valid(destination.bytes) ||
        memchr(destination.bytes.data, 0, length) != NULL)) status = GTY_INVALID_DATA;
    if (status == GTY_OK) status = gty_workspace_capture(allocator, source, max_transcript_bytes, &saved);
    if (status == GTY_OK) status = gty_workspace_encode(allocator,saved, &bytes);
    gty_workspace_destroy(saved);
    if (status == GTY_OK) {
        const gty_workspace_write request = {destination.bytes, bytes.bytes,
            GTY_WORKSPACE_MAX_BYTES, validate_previous, &allocator};
        status = gty_workspace_writer_prepare(&writer, &request);
        /* prepare has consumed every borrowed byte. Neither snapshot nor its
         * encoded storage needs to stay pinned during the native commit. */
        gty_owned_bytes_destroy(&bytes);
        if (status == GTY_OK) {
            cmeta_fs_replace_state_t state = SALTS_FS_REPLACE_NOT_PUBLISHED;
            status = gty_workspace_writer_commit(&writer, &state);
            if (status == GTY_OK && state != SALTS_FS_REPLACE_PUBLISHED_DURABLE) status = GTY_INVALID_DATA;
        }
        gty_workspace_writer_release(&writer);
    }
    gty_owned_bytes_destroy(&bytes);
    if (status == GTY_OK) { *out_path=destination; destination=(gty_owned_bytes){0}; }
    gty_owned_bytes_destroy(&destination);
    return status;
}
