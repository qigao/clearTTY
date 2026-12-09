#include <cleartty/file_watch.h>
#include <tinytest.h>
#include <core/fmt.h>
#include <windows.h>
#include <string.h>
#include "allocation_fixture.h"

static bool watch_test_write(const wchar_t *path, const char *text) {
    HANDLE file = CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written; size_t length = strlen(text);
    bool ok = length <= MAXDWORD && WriteFile(file,text,(DWORD)length,&written,NULL) != 0 && written == length;
    if (!CloseHandle(file)) ok = false;
    return ok;
}
static cleartty_status watch_test_change(cleartty_file_watch *watch) {
    ULONGLONG deadline = GetTickCount64()+3000u;
    do {
        bool changed = false; cleartty_status status = cleartty_file_watch_poll(watch,&changed);
        if (status != CLEARTTY_OK) return status;
        if (changed) {
            status = cleartty_file_watch_refresh(watch,&changed);
            if (status != CLEARTTY_OK || changed) return status;
        }
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return CLEARTTY_TIMEOUT;
}
suite("native bounded configuration file notifications") {
    static cleartty_file_watch *watch;
    static allocation_probe memory;
    static char root_text[4096], paths[4][4096];
    static wchar_t root[4096], wide[4][4096], moved[4096];
    static bool root_created, created[4], moved_root;
    static cleartty_file_watch_input inputs[2];
    static DWORD handle_count;
    static HANDLE locked;
    before_each() {
        memory = (allocation_probe){.limit = SIZE_MAX};
        int n = fmt(root_text,sizeof(root_text),CLEARTTY_WATCH_TEST_DIR "/watch-\xe4\xb8\xad-{}-{}",GetCurrentProcessId(),GetTickCount64());
        check_true(n > 0 && (size_t)n < sizeof(root_text));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,root_text,-1,root,4096) > 0);
        check_true(CreateDirectoryW(root,NULL) != 0); root_created = true;
        const char *names[] = {"root-\xe4\xb8\xad.ini","included.ini","other.txt","replacement.tmp"};
        for (size_t i = 0u; i < 4u; ++i) {
            n = fmt(paths[i],sizeof(paths[i]),"{}/{}",root_text,names[i]); check_true(n > 0 && (size_t)n < sizeof(paths[i]));
            check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,paths[i],-1,wide[i],4096) > 0);
            if (i < 3u) { check_true(watch_test_write(wide[i],i == 0u ? "a" : "b")); created[i] = true; }
        }
        inputs[0] = (cleartty_file_watch_input){vstr_from_cstr(paths[0]),64u};
        inputs[1] = (cleartty_file_watch_input){vstr_from_cstr(paths[1]),64u};
        check_true(GetProcessHandleCount(GetCurrentProcess(),&handle_count) != 0);
    }
    after_each() {
        if (locked != NULL) { check_true(CloseHandle(locked) != 0); locked = NULL; }
        check_equal(cleartty_file_watch_close(&watch),CLEARTTY_OK); check_null(watch);
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
        DWORD handles; check_true(GetProcessHandleCount(GetCurrentProcess(),&handles) != 0); check_equal(handles,handle_count);
        if (moved_root) { check_true(MoveFileExW(moved,root,0u) != 0); moved_root = false; }
        for (size_t i = 0u; i < 4u; ++i) if (created[i]) { check_true(DeleteFileW(wide[i]) != 0); created[i] = false; }
        if (root_created) { check_true(RemoveDirectoryW(root) != 0); root_created = false; }
    }
    it("observes Unicode targets and complete snapshots without a native thread or retained input array") {
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        inputs[0].path = vstr_from_cstr("not-retained");
        cleartty_file_watch_snapshot original, current;
        check_equal(cleartty_file_watch_snapshot_at(watch,0u,&original),CLEARTTY_OK); check_true(vstr_eq(original.text,vstr_from_cstr("a")));
        check_true(watch_test_write(wide[0],"updated"));
        check_equal(watch_test_change(watch),CLEARTTY_OK);
        check_equal(cleartty_file_watch_snapshot_at(watch,0u,&current),CLEARTTY_OK); check_true(vstr_eq(current.text,vstr_from_cstr("updated")));
        check_true(vstr_utf8_valid(current.path));
        check_true(watch_test_write(wide[1],"included-update")); check_equal(watch_test_change(watch),CLEARTTY_OK);
        check_equal(cleartty_file_watch_snapshot_at(watch,1u,&current),CLEARTTY_OK); check_true(vstr_eq(current.text,vstr_from_cstr("included-update")));
    }
    it("ignores unrelated directory changes and unchanged target bytes") {
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        check_true(watch_test_write(wide[2],"unrelated edit")); check_true(watch_test_write(wide[0],"a"));
        for (unsigned i = 0u; i < 20u; ++i) {
            bool changed = true; check_equal(cleartty_file_watch_poll(watch,&changed),CLEARTTY_OK);
            if (changed) { check_equal(cleartty_file_watch_refresh(watch,&changed),CLEARTTY_OK); check_false(changed); }
            Sleep(10u);
        }
    }
    it("detects atomic logical-path replacement even when the new bytes are identical") {
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        cleartty_file_watch_snapshot before, after;
        check_equal(cleartty_file_watch_snapshot_at(watch,0u,&before),CLEARTTY_OK);
        check_true(watch_test_write(wide[3],"a")); created[3] = true;
        check_true(MoveFileExW(wide[3],wide[0],MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH) != 0); created[3] = false;
        check_equal(watch_test_change(watch),CLEARTTY_OK);
        check_equal(cleartty_file_watch_snapshot_at(watch,0u,&after),CLEARTTY_OK);
        check_true(before.object != after.object || before.object_high != after.object_high || before.device != after.device);
        check_true(vstr_eq(after.text,vstr_from_cstr("a")));
    }
    it("reports deleted targets and latches failure without querying alternate files") {
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        check_true(DeleteFileW(wide[0]) != 0); created[0] = false;
        check_equal(watch_test_change(watch),CLEARTTY_IO_ERROR);
        bool unchanged = true; check_equal(cleartty_file_watch_poll(watch,&unchanged),CLEARTTY_IO_ERROR); check_true(unchanged);
        check_true(watch_test_write(wide[0],"recreated")); created[0] = true;
        check_equal(cleartty_file_watch_poll(watch,&unchanged),CLEARTTY_IO_ERROR); check_true(unchanged);
    }
    it("observes notifications without reading a locked target before explicit refresh") {
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        HANDLE file = CreateFileW(wide[0],GENERIC_WRITE,0u,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
        check_true(file != INVALID_HANDLE_VALUE); locked = file;
        DWORD count; check_true(WriteFile(locked,"z",1u,&count,NULL) != 0); check_equal(count,1u);
        check_true(FlushFileBuffers(locked) != 0);
        bool notified = false; ULONGLONG deadline = GetTickCount64()+3000u;
        do { check_equal(cleartty_file_watch_poll(watch,&notified),CLEARTTY_OK); if (notified) break; Sleep(10u); }
        while (GetTickCount64() < deadline);
        check_true(notified);
        bool unchanged = true; check_equal(cleartty_file_watch_refresh(watch,&unchanged),CLEARTTY_IO_ERROR); check_true(unchanged);
    }
    it("detects parent-directory movement through its ancestor notification") {
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        char path[4096]; int n = fmt(path,sizeof(path),"{}.moved",root_text); check_true(n > 0 && (size_t)n < sizeof(path));
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,moved,4096) > 0);
        check_true(MoveFileExW(root,moved,0u) != 0); moved_root = true;
        check_equal(watch_test_change(watch),CLEARTTY_IO_ERROR);
    }
    it("rejects directory and aggregate-text capacity without leaking partial owners") {
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,1u,128u,&watch),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_file_watch_close(&watch),CLEARTTY_OK);
        inputs[0].maximum_bytes = 1u; inputs[1].maximum_bytes = 1u;
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,1u,&watch),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_file_watch_close(&watch),CLEARTTY_OK);
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,2u,&watch),CLEARTTY_OK);
        check_true(watch_test_write(wide[1],"oversized"));
        check_equal(watch_test_change(watch),CLEARTTY_CAPACITY_EXCEEDED);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("retains all current allocations and retires candidates after every refresh refusal capacity=%u",capacity) {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(cleartty_file_watch_create(allocator,inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        check_true(watch_test_write(wide[0],"updated-root")); check_true(watch_test_write(wide[1],"updated-child"));
        size_t calls=memory.calls; bool changed=false;
        check_equal(cleartty_file_watch_refresh(watch,&changed),CLEARTTY_OK); check_true(changed);
        size_t points=memory.calls-calls; check_equal(points,(size_t)10u);
        check_equal(cleartty_file_watch_close(&watch),CLEARTTY_OK);
        for (size_t point=1u;point<=points;++point) {
            memory=(allocation_probe){.limit=SIZE_MAX,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_file_watch_create(allocator,inputs,2u,128u,128u,&watch),CLEARTTY_OK);
            size_t retained=memory.used,live=memory.live;
            allocation_block blocks[ALLOCATION_TEST_BLOCKS]; memcpy(blocks,memory.blocks,sizeof(blocks));
            memory.fail_at=memory.calls+point; changed=true;
            cleartty_status failure=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
            check_equal(cleartty_file_watch_refresh(watch,&changed),failure); check_true(changed);
            check_equal(memory.used,retained); check_equal(memory.live,live); check_equal(memory.calls,memory.fail_at);
            for (size_t i=0u;i<ALLOCATION_TEST_BLOCKS;++i) {
                check_true(memory.blocks[i].data==blocks[i].data); check_equal(memory.blocks[i].bytes,blocks[i].bytes);
            }
            calls=memory.calls; check_equal(cleartty_file_watch_refresh(watch,&changed),failure); check_true(changed);
            check_equal(memory.calls,calls); check_equal(cleartty_file_watch_close(&watch),CLEARTTY_OK);
            check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        }
    }
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("charges old and candidate snapshots at the exact refresh peak short=%u",short_limit) {
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(cleartty_file_watch_create(allocator,inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        check_true(watch_test_write(wide[0],"updated-root")); check_true(watch_test_write(wide[1],"updated-child"));
        memory.peak=memory.used; bool changed=false;
        check_equal(cleartty_file_watch_refresh(watch,&changed),CLEARTTY_OK); check_true(changed); size_t peak=memory.peak;
        check_equal(cleartty_file_watch_close(&watch),CLEARTTY_OK);
        check_true(watch_test_write(wide[0],"a")); check_true(watch_test_write(wide[1],"b"));
        memory=(allocation_probe){.limit=SIZE_MAX};
        check_equal(cleartty_file_watch_create(allocator,inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        check_true(watch_test_write(wide[0],"updated-root")); check_true(watch_test_write(wide[1],"updated-child"));
        size_t retained=memory.used,live=memory.live; check_greater(peak,retained);
        memory.peak=retained; memory.limit=peak-short_limit; changed=false;
        check_equal(cleartty_file_watch_refresh(watch,&changed),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OK);
        if (short_limit!=0u) { check_false(changed); check_equal(memory.used,retained); check_equal(memory.live,live); }
        else {
            check_true(changed); check_equal(memory.peak,peak); cleartty_file_watch_snapshot snapshot;
            check_equal(cleartty_file_watch_snapshot_at(watch,0u,&snapshot),CLEARTTY_OK); check_true(vstr_eq(snapshot.text,vstr_from_cstr("updated-root")));
            check_equal(cleartty_file_watch_snapshot_at(watch,1u,&snapshot),CLEARTTY_OK); check_true(vstr_eq(snapshot.text,vstr_from_cstr("updated-child")));
        }
    }
    }
    it("releases each native and selected allocation after every constructor refusal") {
        check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,128u,&watch),CLEARTTY_OK);
        size_t calls = memory.calls; check_equal(cleartty_file_watch_close(&watch),CLEARTTY_OK);
        for (unsigned kind = 0u; kind < 2u; ++kind) for (size_t fail = 1u; fail <= calls; ++fail) {
            memory = (allocation_probe){.limit = SIZE_MAX,.fail_at = fail,.failure = kind == 0u ? STL_OUT_OF_MEMORY : STL_CAPACITY_EXCEEDED};
            check_equal(cleartty_file_watch_create(allocation_probe_allocator(&memory),inputs,2u,128u,128u,&watch),
                kind == 0u ? CLEARTTY_OUT_OF_MEMORY : CLEARTTY_CAPACITY_EXCEEDED);
            check_equal(cleartty_file_watch_close(&watch),CLEARTTY_OK); check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
        }
    }
}
