#include "../src/platform/win32/hint_command_win32.c"
#include "hint_command_fixture.h"
#include "allocation_fixture.h"
#include <tinytest.h>
#include <core/fmt.h>

suite("explicit native hint command execution") {
    static allocation_probe memory;
    static cleartty_hint_plan plan;
    static HANDLE mapping,ready_event,release_event,observed_process;
    static hint_command_observation *observation;
    static tstr base;
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        plan=(cleartty_hint_plan){.action=CLEARTTY_HINT_COMMAND};
        check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr(CLEARTTY_PTY_CHILD_PATH),CLEARTTY_HINT_MAX_EXPANSION,&plan.executable),CLEARTTY_OK);
        char cwd[4096];wchar_t wide[4096];DWORD units=GetCurrentDirectoryW(4096u,wide);check_true(units!=0u && units<4096u);
        int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide,(int)units,cwd,sizeof(cwd),NULL,NULL);check_greater(bytes,0);
        check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_buf(cwd,(size_t)bytes),CLEARTTY_HINT_MAX_EXPANSION,&plan.directory),CLEARTTY_OK);
    }
    after_each() {
        if(release_event!=NULL) check_true(SetEvent(release_event)!=0);
        if(observed_process!=NULL) {
            check_equal(WaitForSingleObject(observed_process,5000u),(DWORD)WAIT_OBJECT_0);
            check_true(CloseHandle(observed_process)!=0);observed_process=NULL;
        }
        if(observation!=NULL) { check_true(UnmapViewOfFile(observation)!=0);observation=NULL; }
        if(mapping!=NULL) { check_true(CloseHandle(mapping)!=0);mapping=NULL; }
        if(ready_event!=NULL) { check_true(CloseHandle(ready_event)!=0);ready_event=NULL; }
        if(release_event!=NULL) { check_true(CloseHandle(release_event)!=0);release_event=NULL; }
        tstr_free(base);base=NULL;cleartty_hint_plan_reset(&plan);
        check_equal(memory.used,(size_t)0u);check_equal(memory.live,(size_t)0u);
    }
    it("launches exact Unicode metacharacter quote and trailing-backslash argv in an explicit cwd") {
        base=tstr_format("Local\\ClearTTY.hint.{}.{}",GetCurrentProcessId(),GetTickCount64());check_not_null(base);
        wchar_t name[192];int length=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,base,(int)tstr_len(base),name,160);check_greater(length,0);
        static const wchar_t map_suffix[]=L".map",ready_suffix[]=L".ready",release_suffix[]=L".release";
        memcpy(name+length,map_suffix,sizeof(map_suffix));mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0u,sizeof(hint_command_observation),name);check_not_null(mapping);
        observation=MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0u,0u,sizeof(*observation));check_not_null(observation);memset(observation,0,sizeof(*observation));
        memcpy(name+length,ready_suffix,sizeof(ready_suffix));ready_event=CreateEventW(NULL,TRUE,FALSE,name);check_not_null(ready_event);
        memcpy(name+length,release_suffix,sizeof(release_suffix));release_event=CreateEventW(NULL,TRUE,FALSE,name);check_not_null(release_event);
        check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("--hint-command"),CLEARTTY_HINT_MAX_EXPANSION,&plan.arguments[0]),CLEARTTY_OK);check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),tstr_to_v(base),CLEARTTY_HINT_MAX_EXPANSION,&plan.arguments[1]),CLEARTTY_OK);check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),plan.directory.bytes,CLEARTTY_HINT_MAX_EXPANSION,&plan.arguments[2]),CLEARTTY_OK);
        check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("a b"),CLEARTTY_HINT_MAX_EXPANSION,&plan.arguments[3]),CLEARTTY_OK);check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("q\"uote\\"),CLEARTTY_HINT_MAX_EXPANSION,&plan.arguments[4]),CLEARTTY_OK);
        check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x92\xbb &|<>^%!"),CLEARTTY_HINT_MAX_EXPANSION,&plan.arguments[5]),CLEARTTY_OK);plan.argument_count=6u;
        for(size_t i=0u;i<plan.argument_count;++i) check_not_null(plan.arguments[i].bytes.data);
        check_equal(cleartty_hint_command_launch(allocation_probe_allocator(&memory),&plan),CLEARTTY_OK);
        check_equal(memory.used,(size_t)0u);check_equal(WaitForSingleObject(ready_event,5000u),(DWORD)WAIT_OBJECT_0);
        observed_process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,observation->pid);check_not_null(observed_process);
        check_equal(WaitForSingleObject(observed_process,0u),(DWORD)WAIT_TIMEOUT);check_equal(observation->result,(DWORD)0u);
        check_true(SetEvent(release_event)!=0);check_equal(WaitForSingleObject(observed_process,5000u),(DWORD)WAIT_OBJECT_0);
        DWORD code;check_true(GetExitCodeProcess(observed_process,&code)!=0);check_equal(code,(DWORD)0u);
    }
    it("rejects missing or relative native executables without a shell or alternative launch") {
        cleartty_owned_bytes_destroy(&plan.executable);check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("C:/__cleartty_no_such__/editor.exe"),CLEARTTY_HINT_MAX_EXPANSION,&plan.executable),CLEARTTY_OK);check_not_null(plan.executable.bytes.data);
        check_equal(cleartty_hint_command_launch(allocation_probe_allocator(&memory),&plan),CLEARTTY_IO_ERROR);check_equal(memory.used,(size_t)0u);
        cleartty_owned_bytes_destroy(&plan.executable);check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("editor.exe"),CLEARTTY_HINT_MAX_EXPANSION,&plan.executable),CLEARTTY_OK);check_not_null(plan.executable.bytes.data);
        size_t calls=memory.calls;check_equal(cleartty_hint_command_launch(allocation_probe_allocator(&memory),&plan),CLEARTTY_INVALID_DATA);check_equal(memory.calls,calls);
    }
    it("admits a present native executable and reports missing unsupported and allocation failures") {
        check_equal(cleartty_hint_command_admit(allocation_probe_allocator(&memory),plan.executable.bytes),CLEARTTY_OK);
        check_equal(memory.used,(size_t)0u);memory.fail_at=memory.calls+1u;
        check_equal(cleartty_hint_command_admit(allocation_probe_allocator(&memory),plan.executable.bytes),CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.used,(size_t)0u);
        check_equal(cleartty_hint_command_admit(allocation_probe_allocator(&memory),vstr_from_cstr("/usr/bin/editor")),CLEARTTY_INVALID_DATA);
        check_equal(cleartty_hint_command_admit(allocation_probe_allocator(&memory),vstr_from_cstr("C:/__cleartty_no_such__/editor.exe")),CLEARTTY_IO_ERROR);
    }
    it("rejects unsupported cwd and oversized UTF16 command lines before starting a child") {
        cleartty_owned_bytes_destroy(&plan.directory);check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("/home/user"),CLEARTTY_HINT_MAX_EXPANSION,&plan.directory),CLEARTTY_OK);check_not_null(plan.directory.bytes.data);
        check_equal(cleartty_hint_command_launch(allocation_probe_allocator(&memory),&plan),CLEARTTY_INVALID_DATA);
        cleartty_owned_bytes_destroy(&plan.directory);check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("C:/"),CLEARTTY_HINT_MAX_EXPANSION,&plan.directory),CLEARTTY_OK);check_not_null(plan.directory.bytes.data);
        check_equal(owned_bytes_allocate(cleartty_heap_allocator(),32767u,CLEARTTY_HINT_MAX_EXPANSION,&plan.arguments[0]),CLEARTTY_OK);memset((void *)plan.arguments[0].bytes.data,'x',32767u);plan.argument_count=1u;
        check_equal(cleartty_hint_command_launch(allocation_probe_allocator(&memory),&plan),CLEARTTY_CAPACITY_EXCEEDED);check_equal(memory.used,(size_t)0u);
    }
    for (unsigned short_limit=0u;short_limit<2u;++short_limit) {
    it("charges the quoted UTF8 batch and all native UTF16 buffers through launch short=%u",short_limit) {
        cleartty_owned_bytes_destroy(&plan.executable);
        check_equal(cleartty_owned_bytes_copy(cleartty_heap_allocator(),vstr_from_cstr("C:/__cleartty_no_such__/editor.exe"),CLEARTTY_HINT_MAX_EXPANSION,&plan.executable),CLEARTTY_OK);
        check_equal(cleartty_hint_command_launch(allocation_probe_allocator(&memory),&plan),CLEARTTY_IO_ERROR);
        size_t peak=memory.peak; check_equal(memory.calls,(size_t)4u); check_equal(memory.used,(size_t)0u);
        memory.limit=peak-short_limit; memory.calls=memory.peak=0u;
        check_equal(cleartty_hint_command_launch(allocation_probe_allocator(&memory),&plan),short_limit!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_IO_ERROR);
        if (short_limit==0u) check_equal(memory.peak,peak);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    }
    for(size_t fail=1u;fail<=4u;++fail) {
    for(unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates each aligned UTF16 allocation error without starting or retaining a process point%zu capacity%u",fail,capacity) {
        memory.fail_at=fail;memory.failure=capacity!=0u ? STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(cleartty_hint_command_launch(allocation_probe_allocator(&memory),&plan),capacity!=0u ? CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls,fail);check_equal(memory.used,(size_t)0u);
    }
    }
    }
}
