#include "../src/platform/file_internal.h"
#include "../src/platform/win32/file_win32.h"
#include <tinytest.h>
#include <core/fmt.h>
#include <windows.h>
#include <sddl.h>
#include <aclapi.h>
#include <string.h>
#include "allocation_fixture.h"

static cleartty_status accept_previous(void *context, vstr previous) {
    if (context != NULL) ++*(unsigned *)context;
    return vstr_eq(previous, vstr_from_cstr("previous")) ? CLEARTTY_OK : CLEARTTY_INVALID_DATA;
}
static cleartty_status reject_previous(void *context, vstr previous) {
    (void)context; (void)previous; return CLEARTTY_INVALID_DATA;
}

typedef struct previous_probe {
    allocation_probe *memory;
    size_t length,used,live,calls;
    bool accept,selected,terminated;
} previous_probe;
static cleartty_status observe_previous(void *context,vstr bytes) {
    previous_probe *probe=context; ++probe->calls; probe->length=bytes.len;
    probe->used=probe->memory->used; probe->live=probe->memory->live;
    for (size_t i=0u;i<ALLOCATION_TEST_BLOCKS;++i) {
        if (probe->memory->blocks[i].data==bytes.data && probe->memory->blocks[i].bytes==bytes.len+1u) {
            probe->selected=true; probe->terminated=bytes.data[bytes.len]=='\0'; break;
        }
    }
    return probe->accept?CLEARTTY_OK:CLEARTTY_INVALID_DATA;
}

suite("native isolated checkpoint publication") {
    static char path[4096], stream_path[4096];
    static wchar_t wide[1024], stream_wide[1024];
    static bool created, pending, contender_pending;
    static HANDLE file;
    static win32_checkpoint *checkpoint, *contender;
    static win32_checkpoint_result result;
    static win32_source before, after;
    static cleartty_owned_bytes text;
    static PSECURITY_DESCRIPTOR security;
    static allocation_probe probe;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        file = INVALID_HANDLE_VALUE;
        int length = fmt(path, sizeof(path), CLEARTTY_TEST_DUMP_DIR "/checkpoint-\xe4\xb8\xad\xf0\x9f\x98\x80-{}-{}.ctty", GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, 1024) > 0);
        file = CreateFileW(wide, GENERIC_WRITE, 0u, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        check_true(file != INVALID_HANDLE_VALUE); created = true;
        DWORD written; check_true(WriteFile(file, "previous", 8u, &written, NULL) != 0); check_equal(written, (DWORD)8u);
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
    }
    after_each() {
        if (file != INVALID_HANDLE_VALUE) { check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE; }
        if (pending) {
            cleartty_status status = win32_checkpoint_abort(checkpoint, &result); pending = false;
            win32_checkpoint_destroy(checkpoint); checkpoint = NULL; check_equal(status, CLEARTTY_OK);
        }
        win32_checkpoint_destroy(checkpoint); checkpoint = NULL;
        if (contender_pending) {
            cleartty_status status = win32_checkpoint_abort(contender, &result); contender_pending = false;
            win32_checkpoint_destroy(contender); contender = NULL; check_equal(status, CLEARTTY_OK);
        }
        win32_checkpoint_destroy(contender); contender = NULL;
        cleartty_owned_bytes_destroy(&text);
        win32_source_destroy(&before);
        win32_source_destroy(&after);
        if (security != NULL) { check_null(LocalFree(security)); security = NULL; }
        if (created) { check_true(SetFileAttributesW(wide, FILE_ATTRIBUTE_NORMAL) != 0); check_true(DeleteFileW(wide) != 0); created = false; }
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
    }
    for (unsigned empty=0u;empty<2u;++empty) {
    for (unsigned accept=0u;accept<2u;++accept) {
    it("charges previous-file validation payload alongside native metadata and retires it before publication empty=%u accept=%u",empty,accept) {
        if (empty) {
            file=CreateFileW(wide,GENERIC_WRITE,0u,NULL,TRUNCATE_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
            check_true(file!=INVALID_HANDLE_VALUE); check_true(CloseHandle(file)!=0); file=INVALID_HANDLE_VALUE;
        }
        previous_probe observed={.memory=&probe,.accept=accept!=0u};
        cleartty_status status=win32_checkpoint_prepare(allocation_probe_allocator(&probe),vstr_from_cstr(path),vstr_from_cstr("new"),64u,
            observe_previous,&observed,&checkpoint,&result); pending=status==CLEARTTY_OK;
        check_equal(status,accept?CLEARTTY_OK:CLEARTTY_INVALID_DATA); check_equal(observed.calls,(size_t)1u);
        check_equal(observed.length,empty?(size_t)0u:(size_t)8u); check_true(observed.selected); check_true(observed.terminated);
        check_equal(observed.live,(size_t)2u); check_equal(probe.calls,(size_t)4u);
        if (accept) {
            check_equal(probe.live,(size_t)1u); check_equal(observed.used,probe.used+observed.length+1u);
            /* Snapshot reads intentionally exclude writers. Retire this
             * prepared private version before checking unchanged source bytes. */
            status=win32_checkpoint_abort(checkpoint,&result); pending=false; check_equal(status,CLEARTTY_OK);
            win32_checkpoint_destroy(checkpoint); checkpoint=NULL;
        } else { check_null(checkpoint); check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u); }
        check_equal(read_regular_file(cleartty_heap_allocator(),path,64u,&text),CLEARTTY_OK); check_equal(text.bytes.data,empty?"":"previous");
    }
    }
    }
    it("rejects an absent allocator before creating any transaction owner") {
        stl_allocator absent = {0}; unsigned validations = 0u;
        check_equal(win32_checkpoint_prepare(absent, vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
            accept_previous, &validations, &checkpoint, &result), CLEARTTY_INVALID_ARGUMENT);
        check_null(checkpoint); check_equal(validations, 0u); check_equal(result.native_error, UINT32_C(0));
        check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED);
    }
    for (unsigned native = 0u; native < 2u; ++native) {
    it("releases selected metadata after transaction creation when validation or native open fails native=%lu", native) {
        if (native != 0u) check_true(SetFileAttributesW(wide, FILE_ATTRIBUTE_READONLY) != 0);
        cleartty_status status = win32_checkpoint_prepare(allocation_probe_allocator(&probe),
            vstr_from_cstr(path), vstr_from_cstr("new"), 64u, reject_previous, NULL, &checkpoint, &result);
        pending = status == CLEARTTY_OK;
        check_equal(status, native != 0u ? CLEARTTY_IO_ERROR : CLEARTTY_INVALID_DATA);
        check_null(checkpoint); check_equal(probe.calls,native!=0u?(size_t)3u:(size_t)4u);
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
        check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED);
        if (native != 0u) check_not_equal(result.native_error, UINT32_C(0));
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, "previous");
    }
    }
    for (unsigned commit = 0u; commit < 2u; ++commit) {
    it("copies the allocator and retains only checkpoint metadata through retirement commit=%u", commit) {
        stl_allocator allocator = allocation_probe_allocator(&probe);
        cleartty_status status = win32_checkpoint_prepare(allocator, vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
            accept_previous, NULL, &checkpoint, &result); pending = status == CLEARTTY_OK;
        check_equal(status, CLEARTTY_OK); allocator = (stl_allocator){0}; check_null(allocator.allocate);
        check_equal(probe.calls,(size_t)4u); check_equal(probe.live, (size_t)1u);
        size_t retained = probe.used; check_greater(retained, (size_t)0u); check_greater(probe.peak, retained);
        status = commit != 0u ? win32_checkpoint_commit(checkpoint, &result) : win32_checkpoint_abort(checkpoint, &result);
        pending = false; check_equal(status, CLEARTTY_OK); check_equal(probe.used, retained);
        check_equal(probe.live, (size_t)1u);
        win32_checkpoint_destroy(checkpoint); checkpoint = NULL;
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, commit != 0u ? "new" : "previous");
    }
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (unsigned missing = 0u; missing < 2u; ++missing) {
    it("rejects every selected preparation point before file mutation capacity=%u missing=%u", capacity, missing) {
        if (missing != 0u) { check_true(DeleteFileW(wide) != 0); created = false; }
        stl_allocator allocator = allocation_probe_allocator(&probe);
        for (size_t i=1u;i<=(missing!=0u?3u:4u);++i) {
            probe = (allocation_probe){.limit = SIZE_MAX, .fail_at = i,
                .failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            unsigned validations = 0u;
            cleartty_status status = win32_checkpoint_prepare(allocator, vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
                accept_previous, &validations, &checkpoint, &result); pending = status == CLEARTTY_OK;
            check_equal(status, capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_null(checkpoint); check_equal(validations, 0u); check_equal(probe.calls, i);
            check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
            check_equal(result.native_error, UINT32_C(0)); check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED);
            if (missing != 0u) check_equal(GetFileAttributesW(wide), INVALID_FILE_ATTRIBUTES);
            else {
                check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, "previous");
                cleartty_owned_bytes_destroy(&text);
            }
        }
    }
    }
    }
    it("admits exact preparation peak and rejects one byte less with no published owner") {
        stl_allocator allocator = allocation_probe_allocator(&probe);
        cleartty_status status = win32_checkpoint_prepare(allocator, vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
            accept_previous, NULL, &checkpoint, &result); pending = status == CLEARTTY_OK;
        check_equal(status, CLEARTTY_OK); size_t peak = probe.peak;
        status = win32_checkpoint_abort(checkpoint, &result); pending = false; check_equal(status, CLEARTTY_OK);
        win32_checkpoint_destroy(checkpoint); checkpoint = NULL;
        probe = (allocation_probe){.limit = peak};
        status = win32_checkpoint_prepare(allocator, vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
            accept_previous, NULL, &checkpoint, &result); pending = status == CLEARTTY_OK;
        check_equal(status, CLEARTTY_OK); check_equal(probe.peak, peak);
        status = win32_checkpoint_abort(checkpoint, &result); pending = false; check_equal(status, CLEARTTY_OK);
        win32_checkpoint_destroy(checkpoint); checkpoint = NULL;
        probe = (allocation_probe){.limit = peak-1u};
        status = win32_checkpoint_prepare(allocator, vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
            accept_previous, NULL, &checkpoint, &result); pending = status == CLEARTTY_OK;
        check_equal(status, CLEARTTY_CAPACITY_EXCEEDED); check_null(checkpoint); check_equal(probe.used, (size_t)0u);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, "previous");
    }
    it("isolates prepared bytes and commits a shorter version without replacing file identity") {
        unsigned validations = 0u;
        check_equal(win32_read_source(cleartty_heap_allocator(), path, 64u, &before), CLEARTTY_OK);
        cleartty_status status = win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
            accept_previous, &validations, &checkpoint, &result); pending = status == CLEARTTY_OK;
        info("Prepare native=%u", result.native_error); check_equal(status, CLEARTTY_OK); check_equal(validations, 1u);
        /* Source/config reads deliberately exclude writers. This reader instead
         * shares the transacted writer and observes its committed version. */
        file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        check_true(file != INVALID_HANDLE_VALUE);
        char committed[8]; DWORD count;
        check_true(ReadFile(file, committed, sizeof(committed), &count, NULL) != 0);
        check_equal(count, (DWORD)sizeof(committed)); check_equal(memcmp(committed, "previous", sizeof(committed)), 0);
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        status = win32_checkpoint_commit(checkpoint, &result); pending = false;
        info("Commit native=%u", result.native_error); check_equal(status, CLEARTTY_OK);
        check_equal(result.state, SALTS_FS_REPLACE_PUBLISHED_DURABLE);
        check_equal(win32_read_source(cleartty_heap_allocator(), path, 64u, &after), CLEARTTY_OK); check_equal(after.text.data, "new");
        check_equal(before.device, after.device); check_equal(before.object, after.object); check_equal(before.object_high, after.object_high);
        check_equal(win32_checkpoint_commit(checkpoint, &result), CLEARTTY_INVALID_STATE);
        check_equal(win32_checkpoint_abort(checkpoint, &result), CLEARTTY_INVALID_STATE);
    }
    it("aborts a fully written private version and retains the original bytes") {
        cleartty_status status = win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("uncommitted replacement"), 64u,
            accept_previous, NULL, &checkpoint, &result); pending = status == CLEARTTY_OK; check_equal(status, CLEARTTY_OK);
        status = win32_checkpoint_abort(checkpoint, &result); pending = false; check_equal(status, CLEARTTY_OK);
        check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, "previous");
    }
    it("does not expose a new file until commit and removes an aborted creation") {
        check_true(DeleteFileW(wide) != 0); created = false;
        unsigned validations = 0u;
        cleartty_status status = win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("new file"), 64u,
            accept_previous, &validations, &checkpoint, &result); pending = status == CLEARTTY_OK; check_equal(status, CLEARTTY_OK);
        check_equal(validations, 0u); check_equal(GetFileAttributesW(wide), INVALID_FILE_ATTRIBUTES);
        status = win32_checkpoint_abort(checkpoint, &result); pending = false; check_equal(status, CLEARTTY_OK);
        win32_checkpoint_destroy(checkpoint); checkpoint = NULL;
        check_equal(GetFileAttributesW(wide), INVALID_FILE_ATTRIBUTES);
        status = win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr(""), 64u,
            accept_previous, NULL, &checkpoint, &result); pending = status == CLEARTTY_OK; check_equal(status, CLEARTTY_OK);
        status = win32_checkpoint_commit(checkpoint, &result); pending = false;
        created = result.state == SALTS_FS_REPLACE_PUBLISHED_DURABLE;
        check_equal(status, CLEARTTY_OK); check_true(created);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.len, (size_t)0u);
    }
    it("rejects unrecognized existing bytes without publishing or returning a prepared owner") {
        check_equal(win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
            reject_previous, NULL, &checkpoint, &result), CLEARTTY_INVALID_DATA);
        check_null(checkpoint); check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, "previous");
    }
    it("rejects candidate and existing byte quotas before publishing") {
        check_equal(win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("too long"), 4u,
            accept_previous, NULL, &checkpoint, &result), CLEARTTY_CAPACITY_EXCEEDED); check_null(checkpoint);
        check_equal(win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("new"), 4u,
            accept_previous, NULL, &checkpoint, &result), CLEARTTY_CAPACITY_EXCEEDED); check_null(checkpoint);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, "previous");
    }
    it("rejects an existing read-only target before mutation and returns no owner") {
        check_true(SetFileAttributesW(wide, FILE_ATTRIBUTE_READONLY) != 0);
        check_equal(win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
            accept_previous, NULL, &checkpoint, &result), CLEARTTY_IO_ERROR);
        check_null(checkpoint); check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED);
        check_equal(result.native_error, (uint32_t)ERROR_ACCESS_DENIED);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, "previous");
    }
    it("rejects a conflicting writer without retry while the first version stays committable") {
        cleartty_status status = win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("winner"), 64u,
            accept_previous, NULL, &checkpoint, &result); pending = status == CLEARTTY_OK; check_equal(status, CLEARTTY_OK);
        win32_checkpoint_result rejected;
        status = win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("loser"), 64u,
            accept_previous, NULL, &contender, &rejected); contender_pending = status == CLEARTTY_OK;
        check_equal(status, CLEARTTY_IO_ERROR); check_null(contender);
        status = win32_checkpoint_commit(checkpoint, &result); pending = false; check_equal(status, CLEARTTY_OK);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, "winner");
    }
    it("preserves a protected DACL mandatory label and named stream without copying security metadata") {
        check_true(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;OW)S:(ML;;NW;;;LW)",
            SDDL_REVISION_1, &security, NULL) != 0);
        PACL dacl, label; BOOL present, defaulted;
        check_true(GetSecurityDescriptorDacl(security, &present, &dacl, &defaulted) != 0); check_true(present != FALSE);
        check_true(GetSecurityDescriptorSacl(security, &present, &label, &defaulted) != 0); check_true(present != FALSE);
        DWORD security_status = SetNamedSecurityInfoW(wide, SE_FILE_OBJECT,
            DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, NULL, NULL, dacl, NULL);
        info("Set DACL native=%lu", security_status); check_equal(security_status, (DWORD)ERROR_SUCCESS);
        /* The inherited test-directory ACL need not grant WRITE_OWNER, which
         * label changes require. Establish the owned file's DACL first. */
        security_status = SetNamedSecurityInfoW(wide, SE_FILE_OBJECT,
            LABEL_SECURITY_INFORMATION, NULL, NULL, NULL, label);
        info("Set security native=%lu", security_status); check_equal(security_status, (DWORD)ERROR_SUCCESS);
        int length = fmt(stream_path, sizeof(stream_path), "{}:retained", path);
        check_true(length > 0 && (size_t)length < sizeof(stream_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, stream_path, -1, stream_wide, 1024) > 0);
        file = CreateFileW(stream_wide, GENERIC_WRITE, 0u, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        check_true(file != INVALID_HANDLE_VALUE); DWORD count;
        check_true(WriteFile(file, "metadata", 8u, &count, NULL) != 0); check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        unsigned char previous_security[4096], current_security[4096]; DWORD previous_size, current_size;
        SECURITY_INFORMATION fields = OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION;
        check_true(GetFileSecurityW(wide, fields, previous_security, sizeof(previous_security), &previous_size) != 0);
        PACL actual_label;
        check_true(GetSecurityDescriptorSacl(previous_security, &present, &actual_label, &defaulted) != 0);
        check_true(present != FALSE); check_not_null(actual_label); check_equal(actual_label->AceCount, (WORD)1u);
        SYSTEM_MANDATORY_LABEL_ACE *ace;
        check_true(GetAce(actual_label, 0u, (void **)&ace) != 0);
        check_equal(ace->Header.AceType, (BYTE)SYSTEM_MANDATORY_LABEL_ACE_TYPE);
        check_equal(ace->Mask, (DWORD)SYSTEM_MANDATORY_LABEL_NO_WRITE_UP);
        PSID integrity = &ace->SidStart;
        check_true(IsValidSid(integrity) != 0);
        check_equal(*GetSidSubAuthority(integrity, (DWORD)*GetSidSubAuthorityCount(integrity)-1u), (DWORD)SECURITY_MANDATORY_LOW_RID);
        cleartty_status status = win32_checkpoint_prepare(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("new"), 64u,
            accept_previous, NULL, &checkpoint, &result); pending = status == CLEARTTY_OK; check_equal(status, CLEARTTY_OK);
        status = win32_checkpoint_commit(checkpoint, &result); pending = false; check_equal(status, CLEARTTY_OK);
        check_true(GetFileSecurityW(wide, fields, current_security, sizeof(current_security), &current_size) != 0);
        check_equal(current_size, previous_size); check_equal(memcmp(current_security, previous_security, current_size), 0);
        check_equal(read_regular_file(cleartty_heap_allocator(), stream_path, 64u, &text), CLEARTTY_OK); check_equal(text.bytes.data, "metadata");
    }
}
