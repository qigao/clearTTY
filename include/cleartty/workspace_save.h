#ifndef CLEARTTY_WORKSPACE_SAVE_H
#define CLEARTTY_WORKSPACE_SAVE_H

#include <cleartty/workspace_capture.h>
#include <cmeta_fs.h>

/* Exact synchronous callback accepted by native checkpoint preparation. */
typedef gty_status (*gty_workspace_previous_validator)(void *context, vstr previous);
typedef struct gty_workspace_write {
    vstr path, contents;
    size_t max_bytes;
    gty_workspace_previous_validator validate_previous;
    void *validation_context;
} gty_workspace_write;

#define GTY_WORKSPACE_WRITER_METHODS(X, I) \
    X(I, R1, gty_status, prepare, const gty_workspace_write *, request) \
    X(I, R1, gty_status, commit, cmeta_fs_replace_state_t *, out_state) \
    X(I, V0, void, release, _)
CMETA_INTERFACE(gty_workspace_writer, GTY_WORKSPACE_WRITER_METHODS);

/* Single exclusive, synchronous save. The explicit allocator
 * is copied and its context/callbacks must survive the synchronous invocation,
 * including capture/encode and previous-file validation scratch.
 * Caller freezes source topology and both
 * borrowed providers through return, excludes reentrant saves/native teardown,
 * and supplies an idle writer. No provider is retained or destroyed here.
 * prepare borrows all request fields only through its return; it must validate
 * existing bytes with validate_previous before changing the destination, obey
 * max_bytes and copy/consume contents. Failure must retire partial active work.
 * Successful prepare is always followed by commit; encoded storage is freed
 * before commit. commit retires the transaction even on error/unknown outcome.
 * release runs exactly once after every prepare attempt (including failure),
 * and is no-fail cleanup of inactive metadata, never another commit/rollback.
 * Earlier admission/resolution/capture/encode errors never call writer methods.
 * Only OK plus PUBLISHED_DURABLE publishes the saved path. Inconsistent OK is
 * INVALID_DATA; errors propagate unchanged. Native diagnostics stay in writer.
 * There is no retry/alternate writer or claim of rollback after uncertain commit.
 * path is nonempty UTF-8, <=CONFIG_MAX_PATH_BYTES; the resolver returns an owned
 * absolute path on success and transfers any partial owner on error. Request
 * views expire at prepare return.
 * max_transcript_bytes<=WORKSPACE_MAX_BYTES, zero permits only empty transcripts;
 * encoded/prior file bounds remain WORKSPACE_MAX_BYTES. out_path entirely zero;
 * success transfers its selected immutable data owner, failure preserves it.
 * Allocator context/code survive returned path destruction. No controller
 * allocation follows successful prepare; the returned path is already owned.
 * Format stays4.
 * Example: gty_workspace_save(allocator, source, writer, vstr_from_cstr("workspace.ctty"),
 *     GTY_WORKSPACE_MAX_BYTES, &committed_path). */
gty_status gty_workspace_save(stl_allocator allocator, gty_workspace_source source, gty_workspace_writer writer,
    vstr path, size_t max_transcript_bytes, gty_owned_bytes *out_path);

#endif
