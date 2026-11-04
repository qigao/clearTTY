#ifndef CLEARTTY_WIN32_FILE_H
#define CLEARTTY_WIN32_FILE_H
#include <cleartty/status.h>
#include <cleartty/allocation.h>
#include <vstr.h>
#include <cmeta_fs.h>
#include <stddef.h>

/* Shared native ordinary-path admission used by publication and notification
 * adapters. Copies a canonical absolute UTF16 path into selected aligned storage;
 * caller deallocates with out_bytes. Parent is the position after its last slash.
 * Native error output receives a failing OS code, otherwise remains unchanged.
 * No search/device namespace/ADS/ambiguous leaf. Outputs initially empty. */
gty_status gty_win32_full_path(stl_allocator allocator, vstr path, wchar_t **out,
    size_t *out_bytes, size_t *out_parent, uint32_t *native_error);

typedef struct gty_win32_file { vstr bytes; stl_allocator allocator; } gty_win32_file;
/* Synchronous exact UTF-8 path with W APIs, at most32768 UTF16 units incl NUL.
 * Required allocator owns path scratch and returned length+1 bytes (even empty
 * files), NUL beyond view length. max_bytes bounds content. Context/code outlive
 * result borrows and destroy; no live copies, moves clear source. Output must be
 * completely zero/empty. Only complete size/EOF/close success transfers storage;
 * failures preserve output and OOM/CAPACITY, retiring unpublished bytes. No native
 * handle survives, alternate encoding/path/allocator or retry. Example:
 * gty_win32_file f={0}; read_file(a,path,limit,&f); consume(f.bytes); destroy(&f). */
gty_status gty_win32_read_file(stl_allocator allocator,const char *path,size_t max_bytes,gty_win32_file *out);
/* Exclusive retirement of a valid or zero result after all consumers stop. */
void gty_win32_file_destroy(gty_win32_file *file);
typedef struct gty_win32_source {
    vstr path, text;
    uint64_t device, object, object_high;
    stl_allocator allocator;
} gty_win32_source;
/* Selected immutable path/text owner, plus canonical absolute logical path and stable
 * physical ID queried from the SAME open handle. No symlink/alias substitution
 * after failure. out must be zero/empty; only success transfers both length+1
 * allocations, with NUL beyond each view. Context/code outlive result/destroy.
 * No live copies, moves clear source; scratch retires before publication.
 * Example: read_source(a,path,limit,&source); borrow; source_destroy(&source). */
gty_status gty_win32_read_source(stl_allocator allocator, const char *path, size_t max_bytes, gty_win32_source *out);
void gty_win32_source_destroy(gty_win32_source *source);
typedef struct gty_win32_publication {
    cmeta_fs_replace_state_t state;
    bool staging_owned; /* May remain after publication/cleanup failure. */
    uint32_t native_error; /* Zero for validation/success; failing Win32 code. */
} gty_win32_publication;
/* Synchronous exact-path staged write, exclusive namespace owner required.
 * Required explicit allocator owns path/security scratch until return. Context/
 * callbacks must survive the call; exact failures propagate without substitution.
 * UTF8/NUL/path/size validation precedes filesystem mutation. Distinct ordinary
 * names in the same directory; stage must not exist. Existing target security
 * (owner/group/DACL/protection) must be reproduced before any sensitive write.
 * New files inherit the chosen directory's access controls. Flush+close, then
 * one same-volume MoveFileExW WRITE_THROUGH; no retry/alternate target/ACL bypass.
 * out is always initialized NOT_PUBLISHED/false. Success means PUBLISHED_DURABLE
 * under the native write-through contract. Follows the SDK Windows replace
 * state contract: move failure remains NOT_PUBLISHED and removes only staging
 * created by this call. No retry. Cleanup failure leaves staging ownership
 * true. No handle survives. Caller may inspect retained staging and owns any
 * later cleanup; unrelated collision files never become caller-owned.
 * Example: replace_file(allocator,path,path+unique_suffix,bytes,quota,&publication). */
gty_status gty_win32_replace_file(stl_allocator allocator, vstr path, vstr staging, vstr contents,
    size_t max_bytes, gty_win32_publication *out);

typedef struct gty_win32_checkpoint gty_win32_checkpoint;
typedef gty_status (*gty_win32_checkpoint_validator)(void *context, vstr previous);
typedef struct gty_win32_checkpoint_result {
    cmeta_fs_replace_state_t state;
    uint32_t native_error;
} gty_win32_checkpoint_result;
/* Local TxF-capable NTFS only. No alternate writer on unsupported filesystems.
 * Required explicit allocator is copied; context/callbacks survive destroy.
 * Owns path scratch and exact previous-file bytes+NUL through prepare, and
 * checkpoint metadata through destroy. All use the selected allocator; previous
 * bytes remain charged through the synchronous validator, then retire before
 * returning a prepared owner or any failure.
 * OOM/capacity failures leave out unchanged, without allocator substitution.
 * Preparation writes a private transactional version; existing file identity,
 * security descriptor and other streams are not replaced. EFS-encrypted files
 * are not supported by TxF and return an error. Existing
 * bytes (bounded by max_bytes) borrow synchronously to the required validator;
 * rejection aborts without publication. out must initially be NULL; only success
 * transfers a prepared owner. Errors retain no owner and report native status.
 * GUI/single owner; no copying or concurrent commit/abort. Views/context borrow
 * only through prepare. Commit or explicit abort retires the prepared owner,
 * then destroy releases it. Destroying an active owner or failing to release
 * its private valid KTM handle is a fatal ownership invariant violation.
 * Commit is synchronous; any native failure returns error, never retries or
 * selects another path. Unknown commit outcome is reported, never called OK.
 * Example: prepare(allocator,...,&tx,&result); commit(tx,&result); destroy(tx). */
gty_status gty_win32_checkpoint_prepare(stl_allocator allocator, vstr path, vstr contents, size_t max_bytes,
    gty_win32_checkpoint_validator validator, void *context,
    gty_win32_checkpoint **out, gty_win32_checkpoint_result *result);
gty_status gty_win32_checkpoint_commit(gty_win32_checkpoint *checkpoint,
    gty_win32_checkpoint_result *result);
gty_status gty_win32_checkpoint_abort(gty_win32_checkpoint *checkpoint,
    gty_win32_checkpoint_result *result);
void gty_win32_checkpoint_destroy(gty_win32_checkpoint *checkpoint);
#endif
