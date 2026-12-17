#include "../src/platform/file_internal.h"
#include "../src/platform/win32/file_win32.h"
#include <tinytest.h>
#include <core/fmt.h>
#include <windows.h>
#include <sddl.h>
#include "allocation_fixture.h"

suite("bounded Win32 UTF-8 file input") {
    static char path[4096];
    static wchar_t wide[1024];
    static HANDLE file;
    static bool created;
    static tstr long_path;
    static cleartty_owned_bytes bytes,binary,moved;

    static win32_source original, alias;
    static wchar_t alias_path[1024];
    static bool alias_created;
    static char stage_path[4096];
    static wchar_t stage_wide[1024];
    static bool stage_created;
    static PSECURITY_DESCRIPTOR private_security;
    static allocation_probe probe;
    before_each() {
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        file = INVALID_HANDLE_VALUE;
        int length = fmt(path, sizeof(path), CLEARTTY_TEST_DUMP_DIR "/file-\xe4\xb8\xad\xf0\x9f\x98\x80-{}-{}.dat",
            GetCurrentProcessId(), GetTickCount64());
        check_true(length > 0 && (size_t)length < sizeof(path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, 1024) > 0);
        file = CreateFileW(wide, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        check_true(file != INVALID_HANDLE_VALUE); created = true;
        length = fmt(stage_path, sizeof(stage_path), "{}.staging", path);
        check_true(length > 0 && (size_t)length < sizeof(stage_path));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, stage_path, -1, stage_wide, 1024) > 0);
    }
    after_each() {
        if (file != INVALID_HANDLE_VALUE) { check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE; }
        cleartty_owned_bytes_destroy(&bytes); tstr_free(long_path); long_path = NULL;
        cleartty_owned_bytes_destroy(&binary); cleartty_owned_bytes_destroy(&moved);
        win32_source_destroy(&original);
        win32_source_destroy(&alias);
        if (alias_created) { check_true(DeleteFileW(alias_path) != 0); alias_created = false; }
        if (stage_created) { check_true(DeleteFileW(stage_wide) != 0); stage_created = false; }
        if (created) { check_true(SetFileAttributesW(wide, FILE_ATTRIBUTE_NORMAL) != 0); check_true(DeleteFileW(wide) != 0); created = false; }
        if (private_security != NULL) { check_null(LocalFree(private_security)); private_security = NULL; }
        check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
    }
    for (unsigned empty=0u;empty<2u;++empty) {
    it("retains exact selected binary bytes after input file removal empty=%u",empty) {
        const uint8_t data[]={'A',0u,0xffu,'Z'}; DWORD count; size_t length=empty!=0u?0u:sizeof(data);
        check_true(WriteFile(file,data,(DWORD)length,&count,NULL)!=0); check_equal((size_t)count,length);
        check_true(CloseHandle(file)!=0); file=INVALID_HANDLE_VALUE;
        stl_allocator allocator=allocation_probe_allocator(&probe);
        check_equal(read_regular_file(allocator,path,sizeof(data),&binary),CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        check_equal(binary.bytes.len,length); check_equal(binary.bytes.data,data,length); check_equal(binary.bytes.data[length],'\0');
        check_equal(probe.calls,(size_t)1u); check_equal(probe.used,length+1u); check_equal(probe.live,(size_t)1u);
        check_true(DeleteFileW(wide)!=0); created=false; check_equal(binary.bytes.data,data,length);
    }
    it("moves a file result and retires it through the copied allocator empty=%u",empty) {
        const uint8_t data[]={'A',0u,0xffu,'Z'}; DWORD count; size_t length=empty!=0u?0u:sizeof(data);
        check_true(WriteFile(file,data,(DWORD)length,&count,NULL)!=0);
        check_true(CloseHandle(file)!=0); file=INVALID_HANDLE_VALUE;
        stl_allocator allocator=allocation_probe_allocator(&probe);
        check_equal(read_regular_file(allocator,path,sizeof(data),&binary),CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        moved=binary; binary=(cleartty_owned_bytes){0}; cleartty_owned_bytes_destroy(&binary);
        check_equal(probe.used,length+1u); check_equal(probe.live,(size_t)1u);
        check_true(moved.allocator.context==&probe); check_true(moved.allocator.deallocate==allocation_probe_deallocate);
        check_equal(moved.bytes.data,data,length); check_equal(moved.bytes.data[length],'\0');
        cleartty_owned_bytes_destroy(&moved); check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
        check_null(moved.bytes.data); check_equal(moved.bytes.len,(size_t)0u);
        check_null(moved.allocator.context); check_null(moved.allocator.allocate); check_null(moved.allocator.deallocate);
        cleartty_owned_bytes_destroy(&moved);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates every selected binary payload refusal empty=%u capacity=%u",empty,capacity) {
        const uint8_t data[]={'A',0u,0xffu,'Z'}; DWORD count;
        check_true(WriteFile(file,data,empty!=0u?0u:(DWORD)sizeof(data),&count,NULL)!=0);
        check_true(CloseHandle(file)!=0); file=INVALID_HANDLE_VALUE;
        const size_t point = 1u;
        probe=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
        check_equal(read_regular_file(allocation_probe_allocator(&probe),path,sizeof(data),&binary),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_null(binary.bytes.data); check_equal(binary.bytes.len,(size_t)0u); check_equal(probe.calls,point);
        check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
    }
    }
    it("admits exact selected binary peak and rejects one byte less empty=%u",empty) {
        const uint8_t data[]={'A',0u,0xffu,'Z'}; DWORD count;
        check_true(WriteFile(file,data,empty!=0u?0u:(DWORD)sizeof(data),&count,NULL)!=0);
        check_true(CloseHandle(file)!=0); file=INVALID_HANDLE_VALUE;
        stl_allocator allocator=allocation_probe_allocator(&probe);
        check_equal(read_regular_file(allocator,path,sizeof(data),&binary),CLEARTTY_OK);
        size_t peak=probe.peak;
        cleartty_owned_bytes_destroy(&binary);
        probe=(allocation_probe){.limit=peak}; check_equal(read_regular_file(allocator,path,sizeof(data),&binary),CLEARTTY_OK);
        check_equal(probe.peak,peak);
        cleartty_owned_bytes_destroy(&binary);
        probe=(allocation_probe){.limit=peak-1u};
        check_equal(read_regular_file(allocator,path,sizeof(data),&binary),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(binary.bytes.data); check_equal(probe.used,(size_t)0u);
    }
    }
    it("preserves nonempty binary output and rejects missing output or allocator before IO") {
        stl_allocator allocator=allocation_probe_allocator(&probe),absent={0};
        cleartty_owned_bytes occupied={.bytes=vstr_from_cstr("existing")}; const char *identity=occupied.bytes.data;
        check_equal(read_regular_file(allocator,path,4u,&occupied),CLEARTTY_INVALID_STATE);
        check_true(occupied.bytes.data==identity); check_equal(occupied.bytes.len,(size_t)8u);
        check_equal(read_regular_file(allocator,path,4u,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(read_regular_file(absent,path,4u,&binary),CLEARTTY_INVALID_ARGUMENT);
        occupied=(cleartty_owned_bytes){.bytes={NULL,1u}}; check_equal(read_regular_file(allocator,path,4u,&occupied),CLEARTTY_INVALID_STATE);
        check_equal(occupied.bytes.len,(size_t)1u); check_equal(probe.calls,(size_t)0u);
    }
    it("rejects absent read allocators and overlong paths before allocation") {
        stl_allocator absent = {0};
        check_equal(read_regular_file(absent, path, 4u, &bytes), CLEARTTY_INVALID_ARGUMENT);
        check_equal(win32_read_source(absent, path, 4u, &original), CLEARTTY_INVALID_ARGUMENT);
        long_path = tstr_new_len(NULL, 32768u); check_not_null(long_path); memset(long_path, 'a', 32768u);
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(read_regular_file(allocator, long_path, 4u, &bytes), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(win32_read_source(allocator, long_path, 4u, &original), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.calls, (size_t)0u); check_null(bytes.bytes.data); check_null(original.path.data); check_null(original.text.data);
    }
    for (unsigned source = 0u; source < 2u; ++source) {
    it("releases read scratch before returning independent Unicode binary content source=%u", source) {
        const uint8_t data[] = {'A',0u,0xffu,'Z'}; DWORD count;
        check_true(WriteFile(file, data, sizeof(data), &count, NULL) != 0); check_equal(count, (DWORD)sizeof(data));
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(source != 0u ? win32_read_source(allocator, path, 4u, &original) :
            read_regular_file(allocator, path, 4u, &bytes), CLEARTTY_OK);
        allocator = (stl_allocator){0}; check_null(allocator.allocate);
        check_equal(probe.calls, source != 0u ? (size_t)4u : (size_t)1u);
        check_equal(probe.used,source != 0u?original.path.len+original.text.len+2u:bytes.bytes.len+1u);
        check_equal(probe.live,source != 0u?(size_t)2u:(size_t)1u);
        check_true(DeleteFileW(wide) != 0); created = false;
        const char *result = source != 0u ? original.text.data : bytes.bytes.data;
        check_equal((source != 0u ? original.text.len : bytes.bytes.len), sizeof(data)); check_equal(result, data, sizeof(data));
        if (source != 0u) { check_not_null(original.path.data); check_true(strstr(original.path.data, "file-") != NULL); }
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("propagates each UTF-16 canonical and nested-read allocation rejection source=%u capacity=%u", source, capacity) {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        stl_allocator allocator = allocation_probe_allocator(&probe);
        size_t count = source != 0u ? 4u : 1u;
        for (size_t i = 1u; i <= count; ++i) {
            probe = (allocation_probe){.limit = SIZE_MAX, .fail_at = i,
                .failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            check_equal(source != 0u ? win32_read_source(allocator, path, 4u, &original) :
                read_regular_file(allocator, path, 4u, &bytes), capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_equal(probe.calls, i); check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
            check_null(bytes.bytes.data); check_null(original.path.data); check_null(original.text.data);
            check_equal(original.device, UINT64_C(0)); check_equal(original.object, UINT64_C(0)); check_equal(original.object_high, UINT64_C(0));
        }
    }
    }
    it("admits the exact read scratch peak and rejects one byte less source=%u", source) {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(source != 0u ? win32_read_source(allocator, path, 4u, &original) :
            read_regular_file(allocator, path, 4u, &bytes), CLEARTTY_OK);
        size_t peak = probe.peak; check_greater(peak, (size_t)0u); check_equal(probe.used,source != 0u?original.path.len+original.text.len+2u:bytes.bytes.len+1u);
        cleartty_owned_bytes_destroy(&bytes); win32_source_destroy(&original);
        probe = (allocation_probe){.limit = peak};
        check_equal(source != 0u ? win32_read_source(allocator, path, 4u, &original) :
            read_regular_file(allocator, path, 4u, &bytes), CLEARTTY_OK);
        check_equal(probe.peak, peak); check_equal(probe.used,source != 0u?original.path.len+original.text.len+2u:bytes.bytes.len+1u);
        cleartty_owned_bytes_destroy(&bytes); win32_source_destroy(&original);
        probe = (allocation_probe){.limit = peak-1u};
        check_equal(source != 0u ? win32_read_source(allocator, path, 4u, &original) :
            read_regular_file(allocator, path, 4u, &bytes), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(bytes.bytes.data); check_null(original.path.data); check_null(original.text.data); check_equal(probe.used, (size_t)0u);
    }
    for (unsigned fault = 0u; fault < 3u; ++fault) {
    it("releases scratch on native open encoding and content-bound failure source=%u fault=%u", source, fault) {
        const char *input = path;
        if (fault == 1u) input = "\xff";
        if (fault == 2u) {
            DWORD count; check_true(WriteFile(file, "ab", 2u, &count, NULL) != 0); check_equal(count, (DWORD)2u);
            check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        }
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(source != 0u ? win32_read_source(allocator, input, 1u, &original) :
            read_regular_file(allocator, input, 1u, &bytes),
            fault == 0u ? CLEARTTY_IO_ERROR : fault == 1u ? CLEARTTY_INVALID_DATA : CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(probe.calls, fault != 1u && source != 0u ? (size_t)3u : (size_t)0u);
        check_equal(probe.used, (size_t)0u); check_null(bytes.bytes.data); check_null(original.path.data); check_null(original.text.data);
    }
    }
    it("preserves already owned read output before invoking the allocator source=%u", source) {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        stl_allocator allocator = allocation_probe_allocator(&probe);
        check_equal(source != 0u ? win32_read_source(allocator, path, 4u, &original) :
            read_regular_file(allocator, path, 4u, &bytes), CLEARTTY_OK);
        size_t calls = probe.calls; const char *identity = source != 0u ? original.text.data : bytes.bytes.data;
        probe.fail_at = calls+1u;
        check_equal(source != 0u ? win32_read_source(allocator, path, 4u, &original) :
            read_regular_file(allocator, path, 4u, &bytes), CLEARTTY_INVALID_STATE);
        check_equal(probe.calls, calls); check_true((source != 0u ? original.text.data : bytes.bytes.data) == identity);
    }
    }
    it("rejects absent publication allocator before staging or target mutation") {
        stl_allocator absent = {0}; win32_publication result;
        check_equal(win32_replace_file(absent, vstr_from_cstr(path), vstr_from_cstr(stage_path),
            vstr_from_cstr("new"), 3u, &result), CLEARTTY_INVALID_ARGUMENT);
        check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED); check_false(result.staging_owned);
        check_equal(GetFileAttributesW(stage_wide), INVALID_FILE_ATTRIBUTES);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    for (unsigned missing = 0u; missing < 2u; ++missing) {
    it("preserves target and removes only its staging at every selected path/security fault capacity=%u missing=%u", capacity, missing) {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        if (missing != 0u) { check_true(DeleteFileW(wide) != 0); created = false; }
        stl_allocator allocator = allocation_probe_allocator(&probe); win32_publication result;
        cleartty_status status = win32_replace_file(allocator, vstr_from_cstr(path), vstr_from_cstr(stage_path),
            vstr_from_cstr("new"), 3u, &result);
        stage_created = result.staging_owned; if (status == CLEARTTY_OK) created = true;
        check_equal(status, CLEARTTY_OK); check_equal(probe.used, (size_t)0u);
        size_t count = probe.calls; check_equal(count, missing != 0u ? (size_t)4u : (size_t)6u);
        if (missing != 0u) { check_true(DeleteFileW(wide) != 0); created = false; }
        for (size_t i = 1u; i <= count; ++i) {
            probe = (allocation_probe){.limit = SIZE_MAX, .fail_at = i,
                .failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            status = win32_replace_file(allocator, vstr_from_cstr(path), vstr_from_cstr(stage_path),
                vstr_from_cstr("bad"), 3u, &result);
            stage_created = result.staging_owned; if (status == CLEARTTY_OK) created = true;
            check_equal(status, capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED); check_false(result.staging_owned);
            check_equal(result.native_error, UINT32_C(0)); check_equal(probe.calls, i);
            check_equal(probe.used, (size_t)0u); check_equal(probe.live, (size_t)0u);
            check_equal(GetFileAttributesW(stage_wide), INVALID_FILE_ATTRIBUTES);
            if (missing != 0u) check_equal(GetFileAttributesW(wide), INVALID_FILE_ATTRIBUTES);
            else {
                check_equal(read_regular_file(cleartty_heap_allocator(), path, 3u, &bytes), CLEARTTY_OK); check_equal(bytes.bytes.data, "new");
                cleartty_owned_bytes_destroy(&bytes);
            }
        }
    }
    }
    }
    it("admits exact replacement peak and rejects one byte less without publishing") {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        stl_allocator allocator = allocation_probe_allocator(&probe); win32_publication result;
        cleartty_status status = win32_replace_file(allocator, vstr_from_cstr(path), vstr_from_cstr(stage_path),
            vstr_from_cstr("new"), 3u, &result); stage_created = result.staging_owned;
        check_equal(status, CLEARTTY_OK); size_t peak = probe.peak; check_equal(probe.used, (size_t)0u);
        probe = (allocation_probe){.limit = peak};
        status = win32_replace_file(allocator, vstr_from_cstr(path), vstr_from_cstr(stage_path),
            vstr_from_cstr("new"), 3u, &result); stage_created = result.staging_owned;
        check_equal(status, CLEARTTY_OK); check_equal(probe.peak, peak);
        probe = (allocation_probe){.limit = peak-1u};
        status = win32_replace_file(allocator, vstr_from_cstr(path), vstr_from_cstr(stage_path),
            vstr_from_cstr("bad"), 3u, &result); stage_created = result.staging_owned;
        check_equal(status, CLEARTTY_CAPACITY_EXCEEDED); check_false(result.staging_owned);
        check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED); check_equal(probe.used, (size_t)0u);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 3u, &bytes), CLEARTTY_OK); check_equal(bytes.bytes.data, "new");
    }
    it("publishes exact binary bytes at a Unicode path and removes its staging name") {
        DWORD count;
        check_true(WriteFile(file, "old", 3u, &count, NULL) != 0);
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        const uint8_t data[] = {'n', '\0', 0xffu, 'w'};
        win32_publication result;
        cleartty_status status = win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr(stage_path),
            vstr_from_buf((const char *)data, sizeof(data)), sizeof(data), &result); stage_created = result.staging_owned;
        info("Publication native error=%u state=%d retained=%d", result.native_error, result.state, result.staging_owned);
        check_equal(status, CLEARTTY_OK); check_equal(result.state, SALTS_FS_REPLACE_PUBLISHED_DURABLE); check_false(stage_created);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, sizeof(data), &bytes), CLEARTTY_OK);
        check_equal(bytes.bytes.len, sizeof(data)); check_equal(memcmp(bytes.bytes.data, data, sizeof(data)), 0);
        check_equal(GetFileAttributesW(stage_wide), INVALID_FILE_ATTRIBUTES);
    }
    it("creates a new destination and accepts an empty binary snapshot") {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        check_true(DeleteFileW(wide) != 0); created = false;
        win32_publication result;
        cleartty_status status = win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr(stage_path),
            vstr_from_cstr(""), 1u, &result); stage_created = result.staging_owned;
        created = result.state == SALTS_FS_REPLACE_PUBLISHED_DURABLE;
        check_equal(status, CLEARTTY_OK); check_equal(result.state, SALTS_FS_REPLACE_PUBLISHED_DURABLE); check_false(stage_created);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 1u, &bytes), CLEARTTY_OK); check_equal(bytes.bytes.len, (size_t)0u);
    }
    it("preserves an unrelated colliding staging file and the previous destination") {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        file = CreateFileW(stage_wide, GENERIC_WRITE, 0u, NULL, CREATE_NEW, 0u, NULL);
        check_true(file != INVALID_HANDLE_VALUE); stage_created = true;
        DWORD count; check_true(WriteFile(file, "collision", 9u, &count, NULL) != 0);
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        win32_publication result;
        check_equal(win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr(stage_path), vstr_from_cstr("new"), 3u, &result), CLEARTTY_IO_ERROR);
        check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED); check_false(result.staging_owned);
        check_equal(read_regular_file(cleartty_heap_allocator(), stage_path, 9u, &bytes), CLEARTTY_OK); check_equal(bytes.bytes.data, "collision");
        cleartty_owned_bytes_destroy(&bytes);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 1u, &bytes), CLEARTTY_OK); check_equal(bytes.bytes.len, (size_t)0u);
    }
    it("rejects invalid paths and quotas before creating staging or modifying the destination") {
        win32_publication result;
        check_equal(win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr(path), vstr_from_cstr("new"), 3u, &result), CLEARTTY_INVALID_ARGUMENT);
        check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED); check_false(result.staging_owned);
        check_equal(win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr(stage_path), vstr_from_cstr("new"), 2u, &result), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED); check_false(result.staging_owned);
        const char nul[] = {'x', '\0', 'y'};
        check_equal(win32_replace_file(cleartty_heap_allocator(), vstr_from_buf(nul, sizeof(nul)), vstr_from_cstr(stage_path), vstr_from_cstr("new"), 3u, &result), CLEARTTY_INVALID_DATA);
        check_equal(win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr("\xc0\xaf"), vstr_from_cstr(stage_path), vstr_from_cstr("new"), 3u, &result), CLEARTTY_INVALID_DATA);
        check_equal(win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr("../different-staging-directory"), vstr_from_cstr("new"), 3u, &result), CLEARTTY_INVALID_ARGUMENT);
        check_equal(GetFileAttributesW(stage_wide), INVALID_FILE_ATTRIBUTES);
    }
    it("fails when target security cannot be read before acquiring staging ownership") {
        check_true(CloseHandle(file) != 0);
        file = INVALID_HANDLE_VALUE;
        check_true(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(D;;RC;;;OW)(A;;FA;;;OW)", SDDL_REVISION_1, &private_security, NULL) != 0);
        check_true(SetFileSecurityW(wide, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, private_security) != 0);
        win32_publication result;
        check_equal(win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr(stage_path), vstr_from_cstr("new"), 3u, &result), CLEARTTY_IO_ERROR);
        check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED); check_false(result.staging_owned);
        check_equal(GetFileAttributesW(stage_wide), INVALID_FILE_ATTRIBUTES);
    }
    it("preserves the published target and removes owned staging when the native rename fails") {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        check_true(SetFileAttributesW(wide, FILE_ATTRIBUTE_READONLY) != 0);
        win32_publication result;
        cleartty_status status = win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr(stage_path), vstr_from_cstr("new"), 3u, &result);
        stage_created = result.staging_owned;
        info("Publication native error=%u state=%d retained=%d", result.native_error, result.state, result.staging_owned);
        check_equal(status, CLEARTTY_IO_ERROR); check_equal(result.state, SALTS_FS_REPLACE_NOT_PUBLISHED); check_false(stage_created);
        check_equal(GetFileAttributesW(stage_wide), INVALID_FILE_ATTRIBUTES);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 1u, &bytes), CLEARTTY_OK); check_equal(bytes.bytes.len, (size_t)0u);
    }
    it("preserves protected owner and DACL through publication without widening inherited access") {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        check_true(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;OW)", SDDL_REVISION_1, &private_security, NULL) != 0);
        check_true(SetFileSecurityW(wide, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, private_security) != 0);
        win32_publication result;
        cleartty_status status = win32_replace_file(cleartty_heap_allocator(), vstr_from_cstr(path), vstr_from_cstr(stage_path), vstr_from_cstr("private"), 7u, &result);
        stage_created = result.staging_owned;
        info("Publication native error=%u state=%d retained=%d", result.native_error, result.state, result.staging_owned);
        check_equal(status, CLEARTTY_OK); check_equal(result.state, SALTS_FS_REPLACE_PUBLISHED_DURABLE);
        DWORD count = 0u;
        unsigned char security[4096];
        check_true(GetFileSecurityW(wide, DACL_SECURITY_INFORMATION, security, sizeof(security), &count) != 0);
        SECURITY_DESCRIPTOR_CONTROL control; DWORD revision; PACL acl, expected; BOOL present, ignored;
        check_true(GetSecurityDescriptorControl(security, &control, &revision) != 0);
        check_true((control & SE_DACL_PROTECTED) != 0u);
        check_true(GetSecurityDescriptorDacl(security, &present, &acl, &ignored) != 0); check_true(present);
        check_true(GetSecurityDescriptorDacl(private_security, &present, &expected, &ignored) != 0); check_true(present);
        check_equal(acl->AclSize, expected->AclSize); check_equal(memcmp(acl, expected, acl->AclSize), 0);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 7u, &bytes), CLEARTTY_OK); check_equal(bytes.bytes.data, "private");
    }
    it("reads exact bytes through a Chinese and supplementary filename and closes its handle") {
        const uint8_t data[] = {'A', 0u, 0xffu, 'Z'}; DWORD count;
        check_true(WriteFile(file, data, sizeof(data), &count, NULL) != 0); check_equal(count, (DWORD)sizeof(data));
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        check_equal(read_regular_file(cleartty_heap_allocator(), path, sizeof(data), &bytes), CLEARTTY_OK);
        check_equal(bytes.bytes.len, sizeof(data)); check_equal(memcmp(bytes.bytes.data, data, sizeof(data)), 0);
        check_true(DeleteFileW(wide) != 0); created = false;
        check_equal(memcmp(bytes.bytes.data, data, sizeof(data)), 0);
    }
    it("rejects excess capacity without truncating or publishing and accepts an exact bound") {
        DWORD count;
        check_true(WriteFile(file, "abcd", 4u, &count, NULL) != 0); check_equal(count, (DWORD)4u);
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 3u, &bytes), CLEARTTY_CAPACITY_EXCEEDED); check_null(bytes.bytes.data);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 4u, &bytes), CLEARTTY_OK); check_equal(bytes.bytes.len, (size_t)4u);
        const char *identity = bytes.bytes.data;
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 4u, &bytes), CLEARTTY_INVALID_STATE); check_true(bytes.bytes.data == identity);
    }
    it("returns owned empty storage and distinguishes path encoding from filesystem failure") {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        check_equal(read_regular_file(cleartty_heap_allocator(), "\xc0\xaf", 8u, &bytes), CLEARTTY_INVALID_DATA); check_null(bytes.bytes.data);
        check_equal(read_regular_file(cleartty_heap_allocator(), NULL, 8u, &bytes), CLEARTTY_INVALID_ARGUMENT);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 0u, &bytes), CLEARTTY_INVALID_ARGUMENT);
        check_equal(read_regular_file(cleartty_heap_allocator(), CLEARTTY_TEST_DUMP_DIR, 8u, &bytes), CLEARTTY_IO_ERROR); check_null(bytes.bytes.data);
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 8u, &bytes), CLEARTTY_OK); check_not_null(bytes.bytes.data);
        check_equal(bytes.bytes.len, (size_t)0u);
        cleartty_owned_bytes_destroy(&bytes);
        check_true(DeleteFileW(wide) != 0); created = false;
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 8u, &bytes), CLEARTTY_IO_ERROR); check_null(bytes.bytes.data);
    }
    it("fails while an incompatible writer owns the file without retry or partial publication") {
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 8u, &bytes), CLEARTTY_IO_ERROR); check_null(bytes.bytes.data);
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        check_equal(read_regular_file(cleartty_heap_allocator(), path, 8u, &bytes), CLEARTTY_OK);
        check_equal(bytes.bytes.len, (size_t)0u);
    }
    it("identifies hard links through the same physical file ID and owns canonical paths") {
        check_true(CloseHandle(file) != 0); file = INVALID_HANDLE_VALUE;
        char name[4096]; int length = fmt(name, sizeof(name), "{}.alias", path);
        check_true(length > 0 && (size_t)length < sizeof(name));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, alias_path, 1024) > 0);
        check_true(CreateHardLinkW(alias_path, wide, NULL) != 0); alias_created = true;
        check_equal(win32_read_source(cleartty_heap_allocator(), path, 32u, &original), CLEARTTY_OK);
        check_equal(win32_read_source(cleartty_heap_allocator(), name, 32u, &alias), CLEARTTY_OK);
        check_equal(original.device, alias.device); check_equal(original.object, alias.object);
        check_equal(original.object_high, alias.object_high);
        check_true(strcmp(original.path.data, alias.path.data) != 0);
        check_equal(original.text.len, (size_t)0u);
        const char *identity = original.path.data;
        check_equal(win32_read_source(cleartty_heap_allocator(), path, 32u, &original), CLEARTTY_INVALID_STATE);
        check_true(original.path.data == identity);
        check_true(DeleteFileW(wide) != 0); created = false;
        win32_source missing = {0};
        cleartty_status missing_status = win32_read_source(cleartty_heap_allocator(), path, 32u, &missing);
        check_equal(missing_status, CLEARTTY_IO_ERROR); check_null(missing.path.data); check_null(missing.text.data);
    }
}
