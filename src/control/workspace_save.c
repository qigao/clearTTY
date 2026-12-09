#include <cleartty/workspace_save.h>
#include <string.h>
#include "workspace_storage.h"

static cleartty_status validate_previous(void *context, vstr previous) {
    const stl_allocator *allocator = context;
    cleartty_workspace *saved = NULL;
    cleartty_status status = cleartty_workspace_decode(*allocator, previous, &saved);
    cleartty_workspace_destroy(saved);
    return status;
}

cleartty_status cleartty_workspace_save(stl_allocator allocator, cleartty_workspace_source source, cleartty_workspace_writer writer,
    vstr path, size_t max_transcript_bytes, cleartty_owned_bytes *out_path) {
    if (!allocator_valid(allocator) || out_path == NULL || !cleartty_workspace_source_valid(&source) || !cleartty_workspace_writer_valid(&writer) ||
        !vstr_is_valid(path) || path.len == 0u || max_transcript_bytes > CLEARTTY_WORKSPACE_MAX_BYTES)
        return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out_path)) return CLEARTTY_INVALID_STATE;
    if (path.len > CLEARTTY_CONFIG_MAX_PATH_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (!vstr_utf8_valid(path) || memchr(path.data, 0, path.len) != NULL) return CLEARTTY_INVALID_DATA;
    cleartty_owned_bytes destination={0},bytes={0};
    cleartty_workspace *saved = NULL;
    cleartty_status status = cleartty_workspace_source_resolve_path(&source, allocator, &path, &destination);
    if (status==CLEARTTY_OK && !owned_bytes_matches(&destination,allocator)) status=CLEARTTY_INVALID_DATA;
    size_t length = destination.bytes.len;
    if (status == CLEARTTY_OK && length > CLEARTTY_CONFIG_MAX_PATH_BYTES) status = CLEARTTY_CAPACITY_EXCEEDED;
    if (status == CLEARTTY_OK && (length == 0u || !vstr_utf8_valid(destination.bytes) ||
        memchr(destination.bytes.data, 0, length) != NULL)) status = CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK) status = cleartty_workspace_capture(allocator, source, max_transcript_bytes, &saved);
    if (status == CLEARTTY_OK) status = cleartty_workspace_encode(allocator,saved, &bytes);
    cleartty_workspace_destroy(saved);
    if (status == CLEARTTY_OK) {
        const cleartty_workspace_write request = {destination.bytes, bytes.bytes,
            CLEARTTY_WORKSPACE_MAX_BYTES, validate_previous, &allocator};
        status = cleartty_workspace_writer_prepare(&writer, &request);
        /* prepare has consumed every borrowed byte. Neither snapshot nor its
         * encoded storage needs to stay pinned during the native commit. */
        cleartty_owned_bytes_destroy(&bytes);
        if (status == CLEARTTY_OK) {
            fs_replace_state_t state = SALTS_FS_REPLACE_NOT_PUBLISHED;
            status = cleartty_workspace_writer_commit(&writer, &state);
            if (status == CLEARTTY_OK && state != SALTS_FS_REPLACE_PUBLISHED_DURABLE) status = CLEARTTY_INVALID_DATA;
        }
        cleartty_workspace_writer_release(&writer);
    }
    cleartty_owned_bytes_destroy(&bytes);
    if (status == CLEARTTY_OK) { *out_path=destination; destination=(cleartty_owned_bytes){0}; }
    cleartty_owned_bytes_destroy(&destination);
    return status;
}
