/* Compile the actual private surface lifecycle into this fixture. No copied
 * startup algorithm or production test hook; only typed factories are injected. */
#include "../src/apprt/win32/app.c"
#include "app_option_fixture.h"
#include "component_owner_fixture.h"
#include "workspace_capture_fixture.h"
#include "sync_output_fixture.h"
#include <tinytest.h>
#include "winfont_fixture.h"
#include "allocation_fixture.h"
#include "quick_window_trace.h"
#include "app_language_cases.h"

typedef struct cpu_thread_fixture {
    gty_app_process process;
    HANDLE start, held, release, workers[4];
} cpu_thread_fixture;
static DWORD WINAPI cpu_allocation_worker(void *context) {
    cpu_thread_fixture *fixture = context;
    if (WaitForSingleObject(fixture->start, INFINITE) != WAIT_OBJECT_0) return 1u;
    void *retained = NULL;
    if (gty_app_cpu_allocate(&fixture->process, 64u, &retained) != STL_OK) return 2u;
    if (!ReleaseSemaphore(fixture->held, 1, NULL)) {
        gty_app_cpu_deallocate(&fixture->process, retained, 64u); return 3u;
    }
    DWORD wait = WaitForSingleObject(fixture->release, INFINITE);
    gty_app_cpu_deallocate(&fixture->process, retained, 64u);
    if (wait != WAIT_OBJECT_0) return 4u;
    for (size_t i = 0u; i < 2000u; ++i) {
        void *storage = NULL; size_t bytes = 1u+(i%257u);
        if (gty_app_cpu_allocate(&fixture->process, bytes, &storage) != STL_OK || storage == NULL) return 2u;
        memset(storage, 0x35, bytes);
        gty_app_cpu_deallocate(&fixture->process, storage, bytes);
    }
    return 0u;
}

typedef struct startup_message_driver {
    gty_app_process *process;
    HWND owner;
    UINT_PTR timer;
    ULONGLONG started;
    uint64_t charged;
    bool observed, posted, timed_out;
} startup_message_driver;
static startup_message_driver *startup_message;
static VOID CALLBACK startup_drive_message(HWND window,UINT message,UINT_PTR timer,DWORD tick) {
    (void)window; (void)message; (void)tick;
    startup_message_driver *driver=startup_message;
    if (driver==NULL || timer!=driver->timer) return;
    HWND popup=GetLastActivePopup(driver->owner);
    if (popup==NULL || popup==driver->owner || GetWindow(popup,GW_OWNER)!=driver->owner) return;
    wchar_t title[64];
    if (GetWindowTextW(popup,title,64)<=0 || wcscmp(title,L"ClearTTY allocation diagnostic test")!=0) return;
    if (!driver->observed) { driver->observed=true; driver->charged=gty_app_cpu_bytes(driver->process); }
    /* Exercise the diagnostic's native close path, independent of its button
     * presentation. The exact owner/title above limits this to our dialog. */
    if (!driver->posted) driver->posted=PostMessageW(popup,WM_CLOSE,0u,0u)!=0;
    if (GetTickCount64()-driver->started>5000u) { driver->timed_out=true; (void)PostMessageW(popup,WM_CLOSE,0u,0u); }
}

suite("startup cases: process allocation tracking") {
    static cpu_thread_fixture fixture;
    static allocation_probe probe;
    static gty_config_file read_config;
    static gty_owned_bytes keys_path;
    static gty_owned_bytes resolved_path;
    static HWND scratch_dialog;
    static startup_message_driver message_driver;
    static gty_config_diagnostic retained_report;
    static gty_app preparation_initial;
    static void *runtime_storage;
    before_each() {
        fixture = (cpu_thread_fixture){0};
        probe = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        check_equal(gty_app_memory_open(&fixture.process,allocation_probe_allocator(&probe)),GTY_OK);
        fixture.process.cpu_active = true;
        message_driver=(startup_message_driver){0};
        preparation_initial=(gty_app){0};
    }
    after_each() {
        if (message_driver.timer!=0u) { check_true(KillTimer(NULL,message_driver.timer)!=0); message_driver.timer=0u; }
        startup_message=NULL;
        if (scratch_dialog!=NULL) { check_true(DestroyWindow(scratch_dialog)!=0); scratch_dialog=NULL; }
        if (fixture.start != NULL) check_true(SetEvent(fixture.start) != 0);
        if (fixture.release != NULL) check_true(SetEvent(fixture.release) != 0);
        for (size_t i = 0u; i < 4u; ++i) if (fixture.workers[i] != NULL) {
            check_equal(WaitForSingleObject(fixture.workers[i], INFINITE), (DWORD)WAIT_OBJECT_0);
            check_true(CloseHandle(fixture.workers[i]) != 0);
        }
        if (fixture.start != NULL) check_true(CloseHandle(fixture.start) != 0);
        if (fixture.held != NULL) check_true(CloseHandle(fixture.held) != 0);
        if (fixture.release != NULL) check_true(CloseHandle(fixture.release) != 0);
        gty_config_file_destroy(&read_config);
        if (runtime_storage!=NULL) {
            gty_app_cpu_deallocate(&fixture.process,runtime_storage,17u); runtime_storage=NULL;
        }
        gty_config_diagnostic_destroy(&retained_report);
        gty_owned_bytes_destroy(&keys_path); gty_owned_bytes_destroy(&resolved_path);
        gty_owned_bytes_destroy(&fixture.process.checkpoint_path);
        check_equal(gty_app_cpu_bytes(&fixture.process), UINT64_C(0));
        check_equal(probe.used, (size_t)0u);
        fixture.process.cpu_active = false;
        check_equal(gty_app_memory_close(&fixture.process),GTY_OK);
    }
    group("startup cases:") {
    for (unsigned phase=0u;phase<3u;++phase) {
    it("retains report charges before during and after runtime admission phase=%u",phase) {
        fixture.process.cpu_active=phase==1u;
        gty_config_diagnostic input={.status=GTY_INVALID_DATA,.path=vstr_from_cstr("C:/cfg/root.ini"),.token=vstr_from_cstr("field")};
        stl_allocator allocator=gty_app_retained_allocator(&fixture.process);
        check_equal(gty_config_diagnostic_copy(allocator,&input,&retained_report),GTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        uint64_t expected=input.path.len+input.token.len+2u;
        check_equal(gty_app_cpu_bytes(&fixture.process),expected); check_equal(fixture.process.retained_bytes,expected);
        check_equal(gty_app_memory_close(&fixture.process),GTY_INVALID_STATE); check_true(fixture.process.memory_open);
        gty_config_diagnostic_destroy(&retained_report); check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(0));
        fixture.process.cpu_active=false; check_equal(gty_app_memory_close(&fixture.process),GTY_OK);
        check_equal(gty_app_memory_close(&fixture.process),GTY_OK); check_false(fixture.process.memory_open);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves live runtime bytes when every reporting allocation is refused capacity=%u",capacity) {
        check_equal(gty_app_cpu_allocate(&fixture.process,17u,&runtime_storage),STL_OK);
        gty_config_diagnostic input={.status=GTY_INVALID_DATA,.path=vstr_from_cstr("root.ini"),.token=vstr_from_cstr("field")};
        for (size_t point=1u;point<=2u;++point) {
            probe.fail_at=probe.calls+point; probe.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
            check_equal(gty_config_diagnostic_copy(gty_app_retained_allocator(&fixture.process),&input,&retained_report),
                capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
            check_equal(probe.calls,probe.fail_at); check_equal(probe.used,(size_t)17u);
            check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(17)); check_equal(fixture.process.retained_bytes,UINT64_C(0));
            check_null(retained_report.path.data); check_null(retained_report.token.data);
        }
        gty_app_cpu_deallocate(&fixture.process,runtime_storage,17u); runtime_storage=NULL;
    }
    }
    it("rejects shared report overflow before upstream work and requires explicit owner opening") {
        check_true(gty_app_cpu_charge(&fixture.process,(size_t)(UINT64_MAX-4u)));
        void *storage=NULL;
        check_equal(gty_app_retained_allocate(&fixture.process,8u,&storage),STL_CAPACITY_EXCEEDED);
        check_null(storage); check_equal(probe.calls,(size_t)0u); check_equal(fixture.process.retained_bytes,UINT64_C(0));
        gty_app_cpu_release(&fixture.process,(size_t)(UINT64_MAX-4u));
        stl_allocator absent={0}; gty_app_process unopened={0};
        check_equal(gty_app_memory_open(&unopened,absent),GTY_INVALID_ARGUMENT);
        check_equal(gty_app_process_prepare(&unopened),GTY_INVALID_STATE);
        check_equal(gty_app_memory_open(&fixture.process,allocation_probe_allocator(&probe)),GTY_INVALID_STATE);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("rolls back runtime preparation without losing preexisting reports capacity=%u",capacity) {
        fixture.process.cpu_active=false; fixture.process.initial=&preparation_initial; preparation_initial.process=&fixture.process;
        gty_config_defaults(&preparation_initial.config);
        preparation_initial.config.limits=(gty_limits_config){.windows_max=8u,.sessions_max=64u,.tabs_max=8u,
            .runtime_threads_max=1024u,.panes_per_tab_max=16u,.gpu_storage_bytes_max=UINT64_C(1073741824)};
        gty_config_diagnostic input={.status=GTY_INVALID_DATA,.path=vstr_from_cstr("root.ini"),.token=vstr_from_cstr("field")};
        check_equal(gty_config_diagnostic_copy(gty_app_retained_allocator(&fixture.process),&input,&retained_report),GTY_OK);
        uint64_t retained=fixture.process.retained_bytes;
        probe.fail_at=probe.calls+1u; probe.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_process_prepare(&fixture.process),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_false(fixture.process.cpu_active); check_true(fixture.process.memory_open);
        check_equal(gty_app_cpu_bytes(&fixture.process),retained); check_equal(fixture.process.retained_bytes,retained);
        check_null(fixture.process.windows); check_null(fixture.process.session_registry); check_null(fixture.process.tab_registry);
        check_equal(retained_report.token.data,"field");
    }
    }
    it("retains selected process diagnostic storage throughout the actual native modal callback") {
        scratch_dialog=CreateWindowExW(0u,L"STATIC",L"ClearTTY diagnostic owner",WS_OVERLAPPED,0,0,64,64,
            NULL,NULL,GetModuleHandleW(NULL),NULL);
        check_not_null(scratch_dialog);
        message_driver=(startup_message_driver){.process=&fixture.process,.owner=scratch_dialog,.started=GetTickCount64()};
        startup_message=&message_driver;
        message_driver.timer=SetTimer(NULL,0u,20u,startup_drive_message); check_true(message_driver.timer!=0u);
        fixture.process.cpu_active=false;
        stl_allocator allocator=gty_app_retained_allocator(&fixture.process);
        gty_config_diagnostic input={.status=GTY_INVALID_DATA,.path=vstr_from_cstr("root.ini"),.token=vstr_from_cstr("field")};
        check_equal(gty_config_diagnostic_copy(allocator,&input,&retained_report),GTY_OK);
        uint64_t retained=fixture.process.retained_bytes;
        check_equal(gty_win32_message_text(allocator,scratch_dialog,vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80Z"),
            L"ClearTTY allocation diagnostic test",MB_OK|MB_ICONERROR,MessageBoxW),GTY_OK);
        check_true(message_driver.observed); check_true(message_driver.posted); check_false(message_driver.timed_out);
        check_equal(message_driver.charged,retained+10u); check_equal(probe.calls,(size_t)3u);
        check_equal(probe.peak,(size_t)(retained+10u)); check_equal(gty_app_cpu_bytes(&fixture.process),retained);
        check_equal(fixture.process.retained_bytes,retained); check_equal(retained_report.token.data,"field");
    }
    it("requires explicit native scratch allocators before path or control work") {
        stl_allocator absent={0}; vstr path=vstr_from_cstr("C:/file.txt");
        check_equal(gty_app_snapshot_path(absent,path,&resolved_path),GTY_INVALID_ARGUMENT);
        check_equal(gty_app_profile_text(absent,NULL,GTY_IDC_PROFILES_COMMAND,path),GTY_INVALID_ARGUMENT);
        check_null(resolved_path.bytes.data); check_equal(probe.calls,(size_t)0u);
    }
    it("charges overlapping native snapshot paths and releases scratch before publishing text") {
        stl_allocator allocator={&fixture.process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        vstr path=vstr_from_cstr("C:\\\xe4\xb8\xad\\file.txt");
        check_equal(gty_app_snapshot_path(allocator,path,&resolved_path),GTY_OK);
        check_equal(resolved_path.bytes.data,"C:\\\xe4\xb8\xad\\file.txt");
        check_equal(probe.calls,(size_t)3u);
        check_equal(probe.peak,2u*sizeof(L"C:\\\x4e2d\\file.txt")+sizeof("C:\\\xe4\xb8\xad\\file.txt"));
        check_equal(probe.used,sizeof("C:\\\xe4\xb8\xad\\file.txt"));
        check_equal(gty_app_cpu_bytes(&fixture.process),(uint64_t)probe.used);
        vstr empty={0};
        check_equal(gty_app_snapshot_path(allocator,empty,&resolved_path),GTY_INVALID_STATE);
        check_equal(resolved_path.bytes.data,"C:\\\xe4\xb8\xad\\file.txt"); check_equal(probe.calls,(size_t)3u);
    }
    it("accounts native query capacity independently of the shorter normalized path") {
        static const wchar_t input[]=L"C:/root/../\x4e2d/file.txt";
        DWORD capacity=GetFullPathNameW(input,0u,NULL,NULL); check_true(capacity>0u && capacity<=32767u);
        stl_allocator allocator={&fixture.process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        check_equal(gty_app_snapshot_path(allocator,vstr_from_cstr("C:/root/../\xe4\xb8\xad/file.txt"),&resolved_path),GTY_OK);
        check_equal(resolved_path.bytes.data,"C:\\\xe4\xb8\xad\\file.txt");
        check_equal(probe.peak,sizeof(input)+(size_t)capacity*sizeof(wchar_t)+sizeof("C:\\\xe4\xb8\xad\\file.txt"));
        check_equal(probe.calls,(size_t)3u);
    }
    it("admits the exact native path overlap and refuses one byte less atomically") {
        const size_t overlap=2u*sizeof(L"C:\\\x4e2d\\file.txt")+sizeof("C:\\\xe4\xb8\xad\\file.txt");
        stl_allocator allocator={&fixture.process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        vstr path=vstr_from_cstr("C:\\\xe4\xb8\xad\\file.txt"); probe.limit=overlap-1u;
        check_equal(gty_app_snapshot_path(allocator,path,&resolved_path),GTY_CAPACITY_EXCEEDED);
        check_null(resolved_path.bytes.data); check_equal(probe.calls,(size_t)3u); check_equal(probe.used,(size_t)0u);
        check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(0));
        probe=(allocation_probe){.limit=overlap,.failure=STL_OUT_OF_MEMORY};
        check_equal(gty_app_snapshot_path(allocator,path,&resolved_path),GTY_OK);
        check_equal(resolved_path.bytes.data,"C:\\\xe4\xb8\xad\\file.txt"); check_equal(probe.peak,overlap);
    }
    it("resolves the inherited directory with selected native scratch and UTF8 output") {
        stl_allocator allocator={&fixture.process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        vstr empty={0};
        check_equal(gty_app_snapshot_path(allocator,empty,&resolved_path),GTY_OK); check_not_null(resolved_path.bytes.data);
        wchar_t expected[32768]; DWORD length=GetCurrentDirectoryW(32768u,expected); check_true(length>0u && length<32768u);
        wchar_t actual[32768]; check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,resolved_path.bytes.data,-1,actual,32768)>0);
        check_equal(wcscmp(actual,expected),0); check_equal(probe.calls,(size_t)2u);
        check_equal(probe.peak,((size_t)length+1u)*sizeof(wchar_t)+resolved_path.bytes.len+1u);
        check_equal(probe.used,resolved_path.bytes.len+1u);
    }
    it("publishes exact Unicode profile preview text without retaining native scratch") {
        scratch_dialog=CreateWindowExW(0,L"STATIC",L"scratch",WS_POPUP,0,0,1,1,NULL,NULL,GetModuleHandleW(NULL),NULL);
        check_not_null(scratch_dialog);
        HWND edit=CreateWindowExW(0,L"EDIT",L"old",WS_CHILD,0,0,1,1,scratch_dialog,(HMENU)(INT_PTR)GTY_IDC_PROFILES_COMMAND,GetModuleHandleW(NULL),NULL);
        check_not_null(edit);
        stl_allocator allocator={&fixture.process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        check_equal(gty_app_profile_text(allocator,scratch_dialog,GTY_IDC_PROFILES_COMMAND,vstr_from_cstr("C:\\\xe4\xb8\xad\xf0\x9f\x98\x80")),GTY_OK);
        wchar_t actual[32]; check_equal(GetDlgItemTextW(scratch_dialog,GTY_IDC_PROFILES_COMMAND,actual,32),6u);
        check_equal(wcscmp(actual,L"C:\\\x4e2d\xd83d\xde00"),0);
        check_equal(probe.calls,(size_t)1u); check_equal(probe.peak,sizeof(L"C:\\\x4e2d\xd83d\xde00"));
        check_equal(probe.used,(size_t)0u); check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(0));
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("rejects every native path allocation without publishing text capacity=%u",capacity) {
        stl_allocator allocator={&fixture.process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        for (size_t point=1u;point<=3u;++point) {
            probe=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(gty_app_snapshot_path(allocator,vstr_from_cstr("C:/root/../file.txt"),&resolved_path),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
            check_null(resolved_path.bytes.data); check_equal(probe.calls,point); check_equal(probe.used,(size_t)0u);
            check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(0));
        }
    }
    it("retains profile control text when selected scratch is refused capacity=%u",capacity) {
        scratch_dialog=CreateWindowExW(0,L"STATIC",L"scratch",WS_POPUP,0,0,1,1,NULL,NULL,GetModuleHandleW(NULL),NULL); check_not_null(scratch_dialog);
        HWND edit=CreateWindowExW(0,L"EDIT",L"unchanged",WS_CHILD,0,0,1,1,scratch_dialog,(HMENU)(INT_PTR)GTY_IDC_PROFILES_COMMAND,GetModuleHandleW(NULL),NULL); check_not_null(edit);
        probe.fail_at=1u; probe.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        stl_allocator allocator={&fixture.process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        check_equal(gty_app_profile_text(allocator,scratch_dialog,GTY_IDC_PROFILES_COMMAND,vstr_from_cstr("new")),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        wchar_t actual[32]; check_equal(GetDlgItemTextW(scratch_dialog,GTY_IDC_PROFILES_COMMAND,actual,32),9u);
        check_equal(wcscmp(actual,L"unchanged"),0); check_equal(probe.calls,(size_t)1u);
    }
    it("refuses Save as scratch before entering the native modal dialog capacity=%u",capacity) {
        gty_app app={.process=&fixture.process};
        probe.fail_at=1u; probe.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_save_session(&app,true),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_equal(probe.calls,(size_t)1u); check_false(fixture.process.checkpoint_gate.active);
        check_equal(fixture.process.control.failure,GTY_OK); check_null(fixture.process.checkpoint_path.bytes.data);
    }
    }
    it("releases Save as scratch after invalid prior-path conversion before native entry") {
        gty_app app={.process=&fixture.process};
        check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&fixture.process),vstr_from_cstr("\xff"),GTY_WORKSPACE_MAX_BYTES,&fixture.process.checkpoint_path),GTY_OK);
        check_equal(probe.used,(size_t)2u); check_equal(fixture.process.retained_bytes,UINT64_C(2));
        check_equal(gty_app_save_session(&app,true),GTY_INVALID_DATA);
        check_equal(probe.calls,(size_t)2u); check_equal(probe.peak,(size_t)65538u);
        check_equal(fixture.process.checkpoint_path.bytes.data,"\xff"); check_false(fixture.process.checkpoint_gate.active);
        check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(2)); check_equal(probe.used,(size_t)2u);
        fixture.process.cpu_active=false;
        check_equal(gty_app_memory_close(&fixture.process),GTY_INVALID_STATE);
        gty_owned_bytes_destroy(&fixture.process.checkpoint_path);
        check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(0)); check_equal(probe.used,(size_t)0u);
    }
    for (unsigned kind=0u;kind<4u;++kind) {
    it("resolves owned absolute relative UNC and Unicode paths kind=%u",kind) {
        const char *names[]={"C:/absolute/font.ttf","child.ini","\\\\server\\share\\font.ttf","\xe4\xb8\xad\xf0\x9f\x98\x80.ini"};
        const char *expected[]={"C:/absolute/font.ttf","C:/base\\child.ini","\\\\server\\share\\font.ttf","C:/base\\\xe4\xb8\xad\xf0\x9f\x98\x80.ini"};
        stl_allocator allocator=gty_app_retained_allocator(&fixture.process);
        check_equal(gty_app_owned_path(allocator,vstr_from_cstr(names[kind]),vstr_from_cstr("C:/base/config.ini"),&resolved_path),GTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        check_equal(resolved_path.bytes.data,expected[kind]); check_equal(resolved_path.bytes.len,strlen(expected[kind]));
        check_equal(probe.live,(size_t)1u); check_equal(probe.used,resolved_path.bytes.len+1u);
        check_equal(fixture.process.retained_bytes,(uint64_t)probe.used);
        check_true(resolved_path.allocator.context==&fixture.process);
        check_true(resolved_path.allocator.allocate==gty_app_retained_allocate);
    }
    }
    it("uses only the supplied name and origin slices and returns independent terminated bytes") {
        char name[]="child.ini/ignored",origin[]="C:/base/config.ini/ignored/wrong.ini";
        vstr name_view=vstr_from_buf(name,9u),owner_view=vstr_from_buf(origin,18u);
        check_equal(gty_app_owned_path(gty_app_retained_allocator(&fixture.process),name_view,owner_view,&resolved_path),GTY_OK);
        memset(name,'X',sizeof(name)); memset(origin,'X',sizeof(origin));
        check_equal(resolved_path.bytes.data,"C:/base\\child.ini"); check_equal(resolved_path.bytes.len,(size_t)17u);
        check_equal(resolved_path.bytes.data[17],'\0'); check_equal(probe.used,(size_t)18u); check_equal(probe.calls,(size_t)5u);
    }
    for (unsigned relative=0u;relative<2u;++relative) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=(relative?5u:1u);++point) {
    it("rolls back each selected path allocation relative=%u capacity=%u point=%zu",relative,capacity,point) {
        probe.fail_at=point; probe.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        vstr name=vstr_from_cstr(relative?"child.ini":"C:/absolute.ini");
        check_equal(gty_app_owned_path(gty_app_retained_allocator(&fixture.process),name,vstr_from_cstr("C:/base/config.ini"),&resolved_path),capacity?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_equal(probe.calls,point); check_equal(probe.live,(size_t)0u); check_equal(probe.used,(size_t)0u);
        check_true(gty_owned_bytes_empty(&resolved_path)); check_equal(fixture.process.retained_bytes,UINT64_C(0));
    }
    }
    }
    }
    for (unsigned fits=0u;fits<2u;++fits) {
    it("admits all overlapping path extents at the exact peak fits=%u",fits) {
        const size_t peak=sizeof("child.ini")+2u*sizeof("C:/base/config.ini")+
            sizeof("C:/base/config.ini")+sizeof("child.ini")+sizeof("C:/base\\child.ini");
        probe.limit=peak-(fits?0u:1u);
        check_equal(gty_app_owned_path(gty_app_retained_allocator(&fixture.process),vstr_from_cstr("child.ini"),vstr_from_cstr("C:/base/config.ini"),&resolved_path),fits?GTY_OK:GTY_CAPACITY_EXCEEDED);
        check_equal(probe.calls,(size_t)5u);
        check_equal(probe.used,fits?sizeof("C:/base\\child.ini"):(size_t)0u);
        if (fits) { check_equal(probe.peak,peak); check_equal(resolved_path.bytes.data,"C:/base\\child.ini"); }
        else check_true(gty_owned_bytes_empty(&resolved_path));
    }
    }
    for (unsigned owner=0u;owner<2u;++owner) {
    for (unsigned malformed=0u;malformed<4u;++malformed) {
    it("rejects invalid path views before native string consumption owner=%u malformed=%u",owner,malformed) {
        const char nul[]={'a','\0','b'},utf8[]={'\xc3','x'};
        vstr bad=malformed==0u?(vstr){.data=NULL,.len=1u}:malformed==1u?vstr_from_buf(nul,sizeof(nul)):
            malformed==2u?vstr_from_buf(utf8,sizeof(utf8)):(vstr){.data="x",.len=GTY_CONFIG_MAX_PATH_BYTES+1u};
        vstr name=owner?vstr_from_cstr("child.ini"):bad,origin=owner?bad:vstr_from_cstr("C:/base/config.ini");
        gty_status expected=malformed==0u?GTY_INVALID_ARGUMENT:malformed==3u?GTY_CAPACITY_EXCEEDED:GTY_INVALID_DATA;
        check_equal(gty_app_owned_path(gty_app_retained_allocator(&fixture.process),name,origin,&resolved_path),expected);
        check_true(gty_owned_bytes_empty(&resolved_path)); check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
    }
    }
    }
    it("requires an origin for relative names while absolute names remain self contained") {
        vstr absent={0}; stl_allocator allocator=gty_app_retained_allocator(&fixture.process);
        check_equal(gty_app_owned_path(allocator,vstr_from_cstr("child.ini"),absent,&resolved_path),GTY_INVALID_STATE);
        check_equal(probe.used,(size_t)0u);
        check_equal(gty_app_owned_path(allocator,vstr_from_cstr("C:/font.ttf"),absent,&resolved_path),GTY_OK);
        check_equal(resolved_path.bytes.data,"C:/font.ttf");
    }
    it("preserves an occupied path and rejects incomplete allocation descriptors") {
        stl_allocator absent={0},allocator=gty_app_retained_allocator(&fixture.process); vstr name=vstr_from_cstr("C:/font.ttf"),origin={0};
        check_equal(gty_app_owned_path(absent,name,origin,&resolved_path),GTY_INVALID_ARGUMENT);
        check_equal(gty_app_owned_path(allocator,name,origin,NULL),GTY_INVALID_ARGUMENT); check_equal(probe.calls,(size_t)0u);
        check_equal(gty_app_owned_path(allocator,name,origin,&resolved_path),GTY_OK);
        const char *before=resolved_path.bytes.data;
        check_equal(gty_app_owned_path(allocator,name,origin,&resolved_path),GTY_INVALID_STATE);
        check_true(resolved_path.bytes.data==before); check_equal(probe.calls,(size_t)1u);
    }
    it("admits the maximum exact absolute path and rejects an oversized joined result") {
        static char name[GTY_CONFIG_MAX_PATH_BYTES+1u]; memset(name,'x',sizeof(name));
        memcpy(name,"C:/",3u); vstr path=vstr_from_buf(name,GTY_CONFIG_MAX_PATH_BYTES),origin={0};
        stl_allocator allocator=gty_app_retained_allocator(&fixture.process);
        check_equal(gty_app_owned_path(allocator,path,origin,&resolved_path),GTY_OK);
        check_equal(resolved_path.bytes.len,(size_t)GTY_CONFIG_MAX_PATH_BYTES); check_equal(probe.used,(size_t)GTY_CONFIG_MAX_PATH_BYTES+1u);
        gty_owned_bytes_destroy(&resolved_path); check_equal(probe.used,(size_t)0u);
        name[GTY_CONFIG_MAX_PATH_BYTES-2u]='/';
        check_equal(gty_app_owned_path(allocator,vstr_from_cstr("child.ini"),path,&resolved_path),GTY_CAPACITY_EXCEEDED);
        check_true(gty_owned_bytes_empty(&resolved_path)); check_equal(probe.used,(size_t)0u);
    }
    it("requires an explicit config-reader allocator context and preserves its output") {
        vstr parent = {0}, name = vstr_from_cstr(CLEARTTY_THEME_CONFIG_PATH);
        stl_allocator absent = {0};
        check_equal(gty_app_config_reader(NULL, parent, name, GTY_CONFIG_MAX_SOURCE_BYTES, &read_config), GTY_INVALID_ARGUMENT);
        check_equal(gty_app_config_reader(&absent, parent, name, GTY_CONFIG_MAX_SOURCE_BYTES, &read_config), GTY_INVALID_ARGUMENT);
        check_null(read_config.path.data); check_null(read_config.text.data); check_equal(probe.calls, (size_t)0u);
    }
    it("retains canonical config path and text through a copied process allocator") {
        stl_allocator allocator = {&fixture.process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
        vstr parent = {0}, name = vstr_from_cstr(CLEARTTY_THEME_CONFIG_PATH);
        check_equal(gty_app_config_reader(&allocator, parent, name, GTY_CONFIG_MAX_SOURCE_BYTES, &read_config), GTY_OK);
        allocator = (stl_allocator){0}; check_null(allocator.allocate);
        check_equal(probe.calls, (size_t)6u); check_equal(probe.used,read_config.path.len+read_config.text.len+2u);
        check_equal(gty_app_cpu_bytes(&fixture.process),(uint64_t)probe.used); check_equal(probe.live,(size_t)2u);
        check_not_null(read_config.path.data); check_greater(read_config.text.len, (size_t)0u);
        gty_config_file_destroy(&read_config); check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(0));
        check_equal(probe.used,(size_t)0u); check_equal(probe.live,(size_t)0u);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("propagates every selected config-read rejection and undoes process charges capacity=%u", capacity) {
        stl_allocator allocator = {&fixture.process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
        vstr parent = {0}, name = vstr_from_cstr(CLEARTTY_THEME_CONFIG_PATH);
        for (size_t i = 1u; i <= 6u; ++i) {
            probe = (allocation_probe){.limit = SIZE_MAX, .fail_at = i,
                .failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            check_equal(gty_app_config_reader(&allocator, parent, name, GTY_CONFIG_MAX_SOURCE_BYTES, &read_config),
                capacity != 0u ? GTY_CAPACITY_EXCEEDED : GTY_OUT_OF_MEMORY);
            check_null(read_config.path.data); check_null(read_config.text.data); check_equal(probe.calls, i);
            check_equal(gty_app_cpu_bytes(&fixture.process), UINT64_C(0)); check_equal(probe.used, (size_t)0u);
        }
    }
    it("charges key path and content and preserves its parsed table on every rejection capacity=%u", capacity) {
        check_equal(gty_app_owned_path(gty_heap_allocator(),vstr_from_cstr("profiles.keys"),vstr_from_cstr(CLEARTTY_THEME_CONFIG_PATH),&keys_path), GTY_OK);
        stl_allocator allocator = {&fixture.process, gty_app_cpu_allocate, gty_app_cpu_deallocate};
        gty_keybind_table keys;
        check_equal(gty_app_read_keys(allocator, keys_path.bytes.data, &keys), GTY_OK);
        check_equal(probe.calls, (size_t)2u); check_equal(probe.used, (size_t)0u);
        check_equal(gty_app_cpu_bytes(&fixture.process), UINT64_C(0));
        gty_keybind_table before = keys;
        for (size_t point=1u;point<=2u;++point) {
            probe=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity != 0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(gty_app_read_keys(allocator, keys_path.bytes.data, &keys), capacity != 0u ? GTY_CAPACITY_EXCEEDED : GTY_OUT_OF_MEMORY);
            check_equal(probe.calls,point); check_equal(memcmp(&keys, &before, sizeof(keys)), 0);
            check_equal(gty_app_cpu_bytes(&fixture.process), UINT64_C(0)); check_equal(probe.used, (size_t)0u); check_equal(probe.live,(size_t)0u);
        }
    }
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("undoes charge and propagates selected upstream failure capacity=%u", capacity) {
        probe.fail_at = 1u; probe.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        void *out = NULL;
        check_equal(gty_app_cpu_allocate(&fixture.process, 128u, &out), probe.failure);
        check_null(out); check_equal(probe.calls, (size_t)1u);
        check_equal(gty_app_cpu_bytes(&fixture.process), UINT64_C(0));
    }
    }
    it("rejects accounting overflow before calling the upstream allocator") {
        check_true(gty_app_cpu_charge(&fixture.process, (size_t)(UINT64_MAX-4u)));
        void *out = NULL;
        stl_status status = gty_app_cpu_allocate(&fixture.process, 8u, &out);
        uint64_t bytes = gty_app_cpu_bytes(&fixture.process);
        gty_app_cpu_release(&fixture.process, (size_t)(UINT64_MAX-4u));
        check_equal(status, STL_CAPACITY_EXCEEDED); check_null(out);
        check_equal(bytes, UINT64_MAX-4u); check_equal(probe.calls, (size_t)0u);
    }
    it("tracks four concurrent allocation owners until all join and return bytes to zero") {
        fixture.process.cpu_active=false;
        check_equal(gty_app_memory_close(&fixture.process),GTY_OK);
        check_equal(gty_app_memory_open(&fixture.process,gty_heap_allocator()),GTY_OK); fixture.process.cpu_active=true;
        fixture.start = CreateEventW(NULL, TRUE, FALSE, NULL); check_not_null(fixture.start);
        fixture.held = CreateSemaphoreW(NULL, 0, 4, NULL); check_not_null(fixture.held);
        fixture.release = CreateEventW(NULL, TRUE, FALSE, NULL); check_not_null(fixture.release);
        for (size_t i = 0u; i < 4u; ++i) {
            fixture.workers[i] = CreateThread(NULL, 0u, cpu_allocation_worker, &fixture, 0u, NULL);
            check_not_null(fixture.workers[i]);
        }
        check_true(SetEvent(fixture.start) != 0);
        for (size_t i = 0u; i < 4u; ++i)
            check_equal(WaitForSingleObject(fixture.held, 5000u), (DWORD)WAIT_OBJECT_0);
        check_equal(gty_app_cpu_bytes(&fixture.process), UINT64_C(256));
        gty_config_diagnostic input={.status=GTY_INVALID_DATA,.path=vstr_from_cstr("root.ini"),.token=vstr_from_cstr("field")};
        check_equal(gty_config_diagnostic_copy(gty_app_retained_allocator(&fixture.process),&input,&retained_report),GTY_OK);
        uint64_t retained=fixture.process.retained_bytes;
        check_equal(gty_app_cpu_bytes(&fixture.process),256u+retained);
        check_true(SetEvent(fixture.release) != 0);
        for (size_t i = 0u; i < 4u; ++i) {
            check_equal(WaitForSingleObject(fixture.workers[i], INFINITE), (DWORD)WAIT_OBJECT_0);
            DWORD code; check_true(GetExitCodeThread(fixture.workers[i], &code) != 0);
            check_equal(code, (DWORD)0u);
        }
        check_equal(gty_app_cpu_bytes(&fixture.process),retained);
        gty_config_diagnostic_destroy(&retained_report);
        check_equal(gty_app_cpu_bytes(&fixture.process), UINT64_C(0));
    }
    }
}

suite("retained diagnostic text ownership") {
    static gty_app app;
    static gty_app_process process;
    static allocation_probe memory;
    static gty_owned_bytes reason;
    static gty_app_launch launch;
    before_each() {
        app=(gty_app){0}; process=(gty_app_process){0}; app.process=&process; process.initial=&app;
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_equal(gty_app_memory_open(&process,allocation_probe_allocator(&memory)),GTY_OK);
    }
    after_each() {
        gty_app_launch_destroy(&launch); gty_owned_bytes_destroy(&reason); gty_app_release_storage(&app);
        gty_owned_bytes_destroy(&process.restore_path);
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(0)); check_equal(process.retained_bytes,UINT64_C(0));
        check_equal(gty_app_memory_close(&process),GTY_OK); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    group("startup cases:") {
    for (unsigned variant=0u;variant<3u;++variant) {
    for (unsigned diagnostic=0u;diagnostic<2u;++diagnostic) {
    it("preserves complete startup diagnostic text and independent retained ownership variant=%u diagnostic=%u",variant,diagnostic) {
        stl_allocator allocator=gty_app_retained_allocator(&process);
        check_equal(gty_app_option_set(allocator,vstr_from_cstr("daily.ini"),GTY_CONFIG_MAX_PATH_BYTES,&app.config_path),GTY_OK);
        if (variant==1u) check_equal(gty_owned_bytes_copy(allocator,vstr_from_cstr("saved.ctty"),GTY_CONFIG_MAX_PATH_BYTES,&process.restore_path),GTY_OK);
        process.quick_start_failed=variant==2u; process.hotkeys.error=MAXDWORD;
        if (diagnostic!=0u) {
            const gty_config_diagnostic input={.status=GTY_INVALID_DATA,.kind=GTY_CONFIG_ERROR_INVALID_VALUE,.line=42u,
                .path=vstr_from_cstr("include.ini"),.token=vstr_from_cstr("font.file")};
            check_equal(gty_config_diagnostic_copy(allocator,&input,&app.config_error),GTY_OK);
        }
        gty_app_bootstrap_context context={.app=&app,.process=&process};
        check_equal(gty_app_bootstrap_reason(allocator,&context,GTY_INVALID_DATA,&reason),GTY_OK);
        const char *base[]={
            "invalid data\nConfiguration: daily.ini\nSet exactly one [font] file or family in this file; no font is selected automatically.\nSelect startup with [app] command/default_profile or explicit CLI options.",
            "invalid data\nSession: saved.ctty\nSaved configuration: daily.ini",
            "invalid data\nGlobal quick-terminal hotkey setup failed.\nConfiguration: daily.ini\nReview [quick_terminal] toggle_key/show_key/hide_key and restart.\nWindows hotkey error: 4294967295"};
        const char *suffix=diagnostic!=0u?"\nSource: include.ini\nLine: 42\nToken: font.file":"";
        check_starts_with(reason.bytes.data,base[variant]); check_equal(reason.bytes.data+strlen(base[variant]),suffix);
        check_equal(reason.bytes.len,strlen(base[variant])+strlen(suffix)); check_true(reason.allocator.context==&process);
        gty_app_release_storage(&app); gty_owned_bytes_destroy(&process.restore_path);
        check_equal(memory.used,reason.bytes.len+1u); check_equal(process.retained_bytes,(uint64_t)(reason.bytes.len+1u));
        check_equal(gty_app_memory_close(&process),GTY_INVALID_STATE); check_false(process.cpu_active);
        check_starts_with(reason.bytes.data,base[variant]);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves original diagnostic inputs on reason storage refusal variant=%u capacity=%u",variant,capacity) {
        stl_allocator allocator=gty_app_retained_allocator(&process);
        check_equal(gty_app_option_set(allocator,vstr_from_cstr("daily.ini"),GTY_CONFIG_MAX_PATH_BYTES,&app.config_path),GTY_OK);
        if (variant==1u) check_equal(gty_owned_bytes_copy(allocator,vstr_from_cstr("saved.ctty"),GTY_CONFIG_MAX_PATH_BYTES,&process.restore_path),GTY_OK);
        process.quick_start_failed=variant==2u; process.hotkeys.error=MAXDWORD;
        const char *path=app.config_path.bytes.data; size_t baseline=memory.used;
        memory.fail_at=memory.calls+1u; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        gty_app_bootstrap_context context={.app=&app,.process=&process};
        check_equal(gty_app_bootstrap_reason(allocator,&context,GTY_INVALID_DATA,&reason),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_null(reason.bytes.data); check_true(app.config_path.bytes.data==path); check_equal(memory.used,baseline);
        check_equal(process.retained_bytes,(uint64_t)baseline);
    }
    }
    }
    for (unsigned uncertain=0u;uncertain<2u;++uncertain) {
    for (unsigned known=0u;known<2u;++known) {
    it("preserves native save failure details and commit state uncertain=%u known=%u",uncertain,known) {
        process.checkpoint_result.state=uncertain!=0u?SALTS_FS_REPLACE_DURABILITY_UNKNOWN:SALTS_FS_REPLACE_NOT_PUBLISHED;
        process.checkpoint_result.native_error=MAXDWORD;
        check_equal(gty_app_save_reason(gty_app_retained_allocator(&process),&process,GTY_IO_ERROR,known!=0u?"saved.ctty":NULL,&reason),GTY_OK);
        const char *prefix=known!=0u?"I/O error\nSession: saved.ctty\nWindows error: 4294967295\n":
            "I/O error\nSession: (file dialog)\nWindows error: 4294967295\n";
        const char *suffix=uncertain!=0u?"The commit outcome could not be confirmed.\nClearTTY will close.":
            "No checkpoint was committed.\nClearTTY will close.";
        check_starts_with(reason.bytes.data,prefix); check_equal(reason.bytes.data+strlen(prefix),suffix);
        check_equal(reason.bytes.len,strlen(prefix)+strlen(suffix)); check_equal(memory.used,reason.bytes.len+1u);
    }
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates native save reason admission refusal capacity=%u",capacity) {
        memory.fail_at=1u; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_save_reason(gty_app_retained_allocator(&process),&process,GTY_IO_ERROR,"saved.ctty",&reason),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_null(reason.bytes.data); check_equal(memory.used,(size_t)0u); check_equal(memory.calls,(size_t)1u);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=3u;++point) {
    it("cleans token and diagnostic copies on unknown-profile refusal capacity=%u point=%zu",capacity,point) {
        stl_allocator allocator=gty_app_retained_allocator(&process);
        check_equal(gty_app_option_set(allocator,vstr_from_cstr("daily.ini"),GTY_CONFIG_MAX_PATH_BYTES,&app.config_path),GTY_OK);
        check_equal(gty_app_option_set(allocator,vstr_from_cstr("missing"),GTY_CONFIG_MAX_PATH_BYTES,&app.startup_profile),GTY_OK);
        size_t baseline=memory.used,calls=memory.calls;
        memory.fail_at=calls+point; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_initial_launch(allocator,&app,&launch),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_true(gty_app_launch_empty(&launch)); check_equal(memory.calls,calls+point); check_equal(memory.used,baseline);
        check_null(app.config_error.path.data); check_null(app.config_error.token.data);
        check_equal(app.config_error.status,capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
    }
    }
    }
    it("requires an explicit allocator and preserves occupied reason output") {
        gty_app_bootstrap_context context={.app=&app,.process=&process}; stl_allocator absent={0};
        check_equal(gty_app_bootstrap_reason(absent,&context,GTY_INVALID_DATA,&reason),GTY_INVALID_ARGUMENT);
        check_equal(memory.calls,(size_t)0u);
        check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&process),vstr_from_cstr("kept"),4u,&reason),GTY_OK);
        const char *identity=reason.bytes.data;
        check_equal(gty_app_bootstrap_reason(gty_app_retained_allocator(&process),&context,GTY_INVALID_DATA,&reason),GTY_INVALID_STATE);
        check_true(reason.bytes.data==identity); check_equal(memory.calls,(size_t)1u);
    }
    }
}

suite("retained application option ownership") {
    static gty_app app;
    static gty_app_process process;
    static allocation_probe memory;
    static gty_owned_bytes converted;
    before_each() {
        app=(gty_app){0}; process=(gty_app_process){0};
        app.process=&process; process.initial=&app;
        memory=(allocation_probe){.limit=SIZE_MAX};
        check_equal(gty_app_memory_open(&process,allocation_probe_allocator(&memory)),GTY_OK);
    }
    after_each() {
        gty_owned_bytes_destroy(&converted); gty_app_release_storage(&app);
        gty_owned_bytes_destroy(&process.restore_path);
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(0)); check_equal(process.retained_bytes,UINT64_C(0));
        check_equal(gty_app_memory_close(&process),GTY_OK);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    group("startup cases:") {
    for (unsigned option=0u;option<5u;++option) {
        for (unsigned capacity=0u;capacity<2u;++capacity) {
        it("preserves a previous CLI owner on selected refusal option=%u capacity=%u",option,capacity) {
            wchar_t *names[]={L"--command",L"--config",L"--keybinds",L"--profile",L"--restore-session"};
            gty_owned_bytes *fields[]={&app.command,&app.config_path,&app.keybind_path,&app.startup_profile,&process.restore_path};
            wchar_t *first[]={L"cleartty",names[option],L"first"};
            check_equal(gty_app_parse_options(&app,3,first),GTY_OK);
            const char *identity=fields[option]->bytes.data;
            check_true(fields[option]->allocator.context==&process);
            check_true(fields[option]->allocator.allocate==gty_app_retained_allocate);
            check_equal(memory.used,sizeof("first"));
            memory.fail_at=memory.calls+1u; memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
            wchar_t *second[]={L"cleartty",names[option],L"second"};
            check_equal(gty_app_parse_options(&app,3,second),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
            check_true(fields[option]->bytes.data==identity); check_equal(fields[option]->bytes.data,"first");
            check_equal(memory.used,sizeof("first")); check_equal(memory.live,(size_t)1u);
            check_equal(process.retained_bytes,(uint64_t)sizeof("first"));
        }
        }
        it("replaces duplicate CLI options with independent selected storage option=%u",option) {
            wchar_t *names[]={L"--command",L"--config",L"--keybinds",L"--profile",L"--restore-session"};
            gty_owned_bytes *fields[]={&app.command,&app.config_path,&app.keybind_path,&app.startup_profile,&process.restore_path};
            wchar_t value[]=L"final";
            wchar_t *args[]={L"cleartty",names[option],L"first",names[option],value};
            check_equal(gty_app_parse_options(&app,5,args),GTY_OK); value[0]=L'x';
            check_equal(fields[option]->bytes.data,"final"); check_equal(memory.calls,(size_t)2u);
            check_equal(memory.used,sizeof("final")); check_equal(memory.live,(size_t)1u);
            check_false(process.cpu_active); process.cpu_active=true; process.cpu_active=false;
            check_equal(fields[option]->bytes.data,"final");
        }
    }
    it("converts Chinese and supplementary UTF16 directly into charged UTF8") {
        check_equal(gty_win32_text_utf8(gty_app_retained_allocator(&process),L"\x4e2d\xd83d\xde00",7u,&converted),GTY_OK);
        check_equal(converted.bytes.data,"\xe4\xb8\xad\xf0\x9f\x98\x80"); check_equal(converted.bytes.len,(size_t)7u);
        check_equal(memory.used,(size_t)8u); check_equal(memory.calls,(size_t)1u);
    }
    it("rejects invalid UTF16 capacity and occupied conversion output without allocation") {
        stl_allocator allocator=gty_app_retained_allocator(&process);
        check_equal(gty_win32_text_utf8(allocator,L"\xd800",10u,&converted),GTY_INVALID_DATA);
        check_equal(gty_win32_text_utf8(allocator,L"long",3u,&converted),GTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)0u); check_true(gty_owned_bytes_empty(&converted));
        check_equal(gty_owned_bytes_copy(allocator,vstr_from_cstr("kept"),4u,&converted),GTY_OK);
        const char *identity=converted.bytes.data;
        check_equal(gty_win32_text_utf8(allocator,L"new",3u,&converted),GTY_INVALID_STATE);
        check_true(converted.bytes.data==identity); check_equal(memory.calls,(size_t)1u);
    }
    it("rejects empty CLI replacement and leaves the previous option available to reporting") {
        wchar_t *first[]={L"cleartty",L"--config",L"first"};
        check_equal(gty_app_parse_options(&app,3,first),GTY_OK);
        const char *identity=app.config_path.bytes.data;
        wchar_t *empty[]={L"cleartty",L"--config",L""};
        check_equal(gty_app_parse_options(&app,3,empty),GTY_INVALID_ARGUMENT);
        check_true(app.config_path.bytes.data==identity); check_equal(memory.used,sizeof("first"));
    }
    it("copies aliased replacements before release and charges their overlap") {
        stl_allocator allocator=gty_app_retained_allocator(&process);
        check_equal(gty_app_option_set(allocator,vstr_from_cstr("old"),3u,&app.command),GTY_OK);
        const char *identity=app.command.bytes.data; memory.limit=7u;
        check_equal(gty_app_option_set(allocator,app.command.bytes,3u,&app.command),GTY_CAPACITY_EXCEEDED);
        check_true(app.command.bytes.data==identity); check_equal(memory.used,(size_t)4u);
        memory.limit=8u;
        check_equal(gty_app_option_set(allocator,app.command.bytes,3u,&app.command),GTY_OK);
        check_true(app.command.bytes.data!=identity); check_equal(app.command.bytes.data,"old");
        check_equal(memory.peak,(size_t)8u); check_equal(memory.used,(size_t)4u);
    }
    }
}

suite("retained launch snapshot ownership") {
    static gty_app_process process;
    static gty_app app;
    static allocation_probe memory,source_memory;
    static gty_app_launch source,copied;
    before_each() {
        process=(gty_app_process){0}; app=(gty_app){0}; source=copied=(gty_app_launch){0};
        memory=source_memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        app.process=&process;
        check_equal(gty_app_memory_open(&process,allocation_probe_allocator(&memory)),GTY_OK);
        stl_allocator allocator=allocation_probe_allocator(&source_memory);
        check_equal(gty_owned_bytes_copy(allocator,vstr_from_cstr("id"),32u,&source.id),GTY_OK);
        check_equal(gty_owned_bytes_copy(allocator,vstr_from_cstr("cmd"),INT_MAX,&source.command),GTY_OK);
        check_equal(gty_owned_bytes_copy(allocator,vstr_from_cstr("C:/"),GTY_CONFIG_MAX_PATH_BYTES,&source.directory),GTY_OK);
        check_equal(gty_owned_bytes_copy(allocator,vstr_from_cstr(""),GTY_PROFILE_MAX_TITLE_BYTES,&source.title),GTY_OK);
    }
    after_each() {
        gty_app_launch_destroy(&copied); gty_app_launch_destroy(&source); gty_owned_bytes_destroy(&app.command); app.command=(gty_owned_bytes){0};
        gty_config_source_destroy(app.config_source); app.config_source=NULL;
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(0)); check_equal(process.retained_bytes,(size_t)0u);
        process.cpu_active=false; check_equal(gty_app_memory_close(&process),GTY_OK);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        check_equal(source_memory.used,(size_t)0u); check_equal(source_memory.live,(size_t)0u);
    }
    group("startup cases:") {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=4u;++point) {
    it("cleans every selected launch field refusal before runtime activation capacity=%u point=%zu",capacity,point) {
        memory.fail_at=point; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_launch_copy(gty_app_retained_allocator(&process),&source,&copied),capacity?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_equal(memory.calls,point); check_true(gty_app_launch_empty(&copied));
        check_equal(memory.used,(size_t)0u); check_equal(process.retained_bytes,(size_t)0u);
        check_equal(source_memory.used,(size_t)12u); check_equal(source.command.bytes.data,"cmd");
        check_false(process.cpu_active);
    }
    }
    }
    it("retains independent exact fields including a present-empty title before and after runtime retirement") {
        check_equal(gty_app_launch_copy(gty_app_retained_allocator(&process),&source,&copied),GTY_OK);
        check_equal(memory.calls,(size_t)4u); check_equal(memory.used,(size_t)12u);
        check_equal(process.retained_bytes,(size_t)12u); check_equal(gty_app_cpu_bytes(&process),UINT64_C(12));
        check_true(copied.id.bytes.data!=source.id.bytes.data); check_true(copied.command.bytes.data!=source.command.bytes.data);
        check_true(copied.directory.bytes.data!=source.directory.bytes.data); check_true(copied.title.bytes.data!=source.title.bytes.data);
        check_true(copied.command.allocator.context==&process); check_true(copied.command.allocator.allocate==gty_app_retained_allocate);
        check_not_null(copied.title.bytes.data); check_equal(copied.title.bytes.len,(size_t)0u); check_equal(copied.title.bytes.data[0],'\0');
        gty_app_launch_destroy(&source); process.cpu_active=true;
        check_equal(copied.id.bytes.data,"id"); check_equal(copied.command.bytes.data,"cmd");
        process.cpu_active=false; check_equal(copied.directory.bytes.data,"C:/");
        check_equal(gty_app_memory_close(&process),GTY_INVALID_STATE);
        gty_app_launch_destroy(&copied); check_equal(memory.used,(size_t)0u);
    }
    for (unsigned field=0u;field<3u;++field) {
    it("rejects oversized ID directory or title and releases earlier candidate fields field=%u",field) {
        static char oversized[GTY_CONFIG_MAX_PATH_BYTES+1u]; memset(oversized,'A',sizeof(oversized));
        gty_owned_bytes *part=field==0u?&source.id:field==1u?&source.directory:&source.title;
        size_t limit=field==0u?GTY_PROFILE_MAX_ID_BYTES:field==1u?GTY_CONFIG_MAX_PATH_BYTES:GTY_PROFILE_MAX_TITLE_BYTES;
        gty_owned_bytes_destroy(part);
        check_equal(gty_owned_bytes_copy(allocation_probe_allocator(&source_memory),vstr_from_buf(oversized,limit+1u),SIZE_MAX,part),GTY_OK);
        check_equal(gty_app_launch_copy(gty_app_retained_allocator(&process),&source,&copied),GTY_CAPACITY_EXCEEDED);
        check_true(gty_app_launch_empty(&copied)); check_equal(memory.used,(size_t)0u);
        check_equal(memory.calls,field==0u?(size_t)0u:field==1u?(size_t)2u:(size_t)3u);
    }
    }
    it("preserves occupied output and rejects missing allocator before copying") {
        stl_allocator missing={0};
        check_equal(gty_app_launch_copy(missing,&source,&copied),GTY_INVALID_ARGUMENT);
        check_equal(memory.calls,(size_t)0u);
        check_equal(gty_owned_bytes_copy(gty_app_retained_allocator(&process),vstr_from_cstr("kept"),INT_MAX,&copied.command),GTY_OK);
        const char *before=copied.command.bytes.data; size_t calls=memory.calls;
        check_equal(gty_app_launch_copy(gty_app_retained_allocator(&process),&source,&copied),GTY_INVALID_STATE);
        check_true(copied.command.bytes.data==before); check_equal(memory.calls,calls);
    }
    it("prepares an explicit initial command before activation without retaining application input") {
        check_equal(app_fixture_option_take(gty_app_retained_allocator(app.process),tstr_dup("explicit"),INT_MAX,&app.command),GTY_OK); check_not_null(app.command.bytes.data);
        check_equal(gty_app_initial_launch(gty_app_retained_allocator(&process),&app,&copied),GTY_OK);
        check_false(process.cpu_active); check_equal(memory.used,2u*sizeof("explicit"));
        gty_owned_bytes_destroy(&app.command); app.command=(gty_owned_bytes){0};
        check_equal(copied.command.bytes.data,"explicit");
        check_true(gty_owned_bytes_empty(&copied.id)); check_true(gty_owned_bytes_empty(&copied.directory)); check_true(gty_owned_bytes_empty(&copied.title));
    }
    for (unsigned relative=0u;relative<2u;++relative) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=(relative?8u:4u);++point) {
    it("releases partial real profile preparation including resolved directory refusal relative=%u capacity=%u point=%zu",relative,capacity,point) {
        const gty_config_file file={.path=vstr_from_cstr("launch-owner.ini"),
            .text=vstr_from_cstr(relative?"[font]\nfamily=Consolas\n[profile.demo]\ncommand=cmd.exe /d\ndirectory=.\ntitle=Demo\n":
                "[font]\nfamily=Consolas\n[profile.demo]\ncommand=cmd.exe /d\ndirectory=C:/Windows\ntitle=Demo\n")};
        check_equal(gty_config_source_replay(gty_heap_allocator(),&file,1u,1,&app.config,&app.config_source),GTY_OK);
        memory.fail_at=point; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_profile_launch(gty_app_retained_allocator(&process),&app,0u,&copied),capacity?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_equal(memory.calls,point); check_true(gty_app_launch_empty(&copied));
        check_equal(memory.used,(size_t)0u); check_equal(process.retained_bytes,(size_t)0u);
        check_false(process.cpu_active);
    }
    }
    }
    }
    }
}

suite("startup cases: native clipboard retained ledger") {
    static gty_app_process process;
    static gty_app app;
    static allocation_probe memory;
    static size_t charge;
    before_each() {
        process=(gty_app_process){0}; app=(gty_app){0}; app.process=&process; process.initial=&app; charge=0u;
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_equal(gty_app_memory_open(&process,allocation_probe_allocator(&memory)),GTY_OK);
    }
    after_each() {
        /* Terminal fixture lifetime, after assertions prove production preserved
         * its native owner. No product operation retries or resets this state. */
        if (process.native_clipboard.owned!=NULL) check_null(GlobalFree(process.native_clipboard.owned));
        process.native_clipboard=(gty_win32_clipboard){0};
        if (charge!=0u) { gty_app_clipboard_release(&process,charge); charge=0u; }
        gty_app_release_storage(&app); check_equal(gty_app_cpu_bytes(&process),UINT64_C(0));
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        check_equal(gty_app_memory_close(&process),GTY_OK);
    }
    group("startup cases:") {
    it("charges native requested storage without allocating a substitute heap block") {
        gty_status status=gty_app_clipboard_charge(&process,10u); if (status==GTY_OK) charge=10u;
        check_equal(status,GTY_OK); check_equal(gty_app_cpu_bytes(&process),UINT64_C(10));
        check_equal(process.retained_bytes,UINT64_C(10)); check_equal(memory.calls,(size_t)0u);
        check_equal(gty_app_memory_close(&process),GTY_INVALID_STATE);
        gty_app_clipboard_release(&process,charge); charge=0u;
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(0)); check_equal(process.retained_bytes,UINT64_C(0));
    }
    it("rejects native ledger overflow before any native or heap allocation") {
        check_true(gty_app_cpu_charge(&process,(size_t)(UINT64_MAX-9u)));
        gty_status status=gty_app_clipboard_charge(&process,10u);
        gty_app_cpu_release(&process,(size_t)(UINT64_MAX-9u));
        check_equal(status,GTY_CAPACITY_EXCEEDED); check_equal(process.retained_bytes,UINT64_C(0));
        check_equal(memory.calls,(size_t)0u); check_equal(gty_app_cpu_bytes(&process),UINT64_C(0));
    }
    it("requires an open native ledger and a nonzero requested extent") {
        gty_app_process unopened={0};
        check_equal(gty_app_clipboard_charge(NULL,10u),GTY_INVALID_ARGUMENT);
        check_equal(gty_app_clipboard_charge(&process,0u),GTY_INVALID_ARGUMENT);
        check_equal(gty_app_clipboard_charge(&unopened,10u),GTY_INVALID_STATE); check_equal(memory.calls,(size_t)0u);
    }
    for (unsigned owned=0u;owned<2u;++owned) {
    for (unsigned primary=0u;primary<2u;++primary) {
    it("returns ordinary Bootstrap failure and retains unresolved native obligations owned=%u primary=%u",owned,primary) {
        if (owned) {
            gty_status status=gty_app_clipboard_charge(&process,10u); if (status==GTY_OK) charge=10u;
            check_equal(status,GTY_OK);
            process.native_clipboard.owned=GlobalAlloc(GMEM_MOVEABLE,10u); check_not_null(process.native_clipboard.owned);
            process.native_clipboard.bytes=10u;
            process.native_clipboard.budget=(gty_win32_clipboard_budget){&process,gty_app_clipboard_charge,gty_app_clipboard_release};
        } else process.native_clipboard.opened=true;
        process.native_clipboard.failed=true; process.native_clipboard.cleanup_error=ERROR_ACCESS_DENIED;
        HGLOBAL before=process.native_clipboard.owned;
        if (primary) gty_process_record_error(&process.control,GTY_TIMEOUT);
        gty_app_bootstrap_context context={.app=&app,.process=&process};
        gty_app_bootstrap_release(&context);
        check_equal(process.control.failure,primary?GTY_TIMEOUT:GTY_INVALID_STATE);
        check_equal(gty_process_exit_status(&process.control),1); check_true(process.memory_open);
        check_true(process.native_clipboard.failed); check_true(process.native_clipboard.owned==before);
        check_equal(gty_app_cpu_bytes(&process),owned?UINT64_C(10):UINT64_C(0));
        check_equal(process.retained_bytes,owned?UINT64_C(10):UINT64_C(0));
        check_equal(process.native_clipboard.bytes,owned?(size_t)10u:(size_t)0u);
        check_equal(process.native_clipboard.cleanup_error,(DWORD)ERROR_ACCESS_DENIED);
        check_equal(memory.calls,(size_t)0u);
    }
    }
    }
    }
}

typedef struct component_admission_probe {
    gty_app_process process;
    allocation_probe memory;
    gty_app_components *root;
    unsigned opened,closed;
    size_t close_bytes;
    bool charged;
} component_admission_probe;
static gty_status component_admission_open(void *context,const gty_app_services *services) {
    component_admission_probe *probe=context; ++probe->opened;
    probe->charged=probe->charged && !probe->process.cpu_active && probe->memory.live==1u &&
        gty_app_cpu_bytes(&probe->process)==probe->memory.used && probe->process.retained_bytes==probe->memory.used &&
        gty_app_font_factory_valid(&services->fonts) && gty_app_render_factory_valid(&services->renderers) && gty_session_backend_valid(&services->ptys);
    return GTY_OK;
}
static void component_admission_close(void *context) {
    component_admission_probe *probe=context; ++probe->closed; probe->close_bytes=probe->memory.used;
    probe->charged=probe->charged && !probe->process.cpu_active && probe->memory.live==1u &&
        gty_app_cpu_bytes(&probe->process)==probe->memory.used && probe->process.retained_bytes==probe->memory.used;
}
static int component_admission_run(void *context) { (void)context; return 44; }
suite("native Component preactivation root lifetime") {
    static component_admission_probe fixture;
    static gty_app_component_host host;
    before_each() {
        fixture=(component_admission_probe){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY},.charged=true};
        check_equal(gty_app_memory_open(&fixture.process,allocation_probe_allocator(&fixture.memory)),GTY_OK);
        host=(gty_app_component_host){&fixture,component_admission_open,component_admission_close,component_admission_run};
    }
    after_each() {
        gty_app_components_destroy(fixture.root); fixture.root=NULL;
        check_true(fixture.charged); check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(0));
        check_equal(fixture.process.retained_bytes,UINT64_C(0)); check_equal(fixture.memory.used,(size_t)0u);
        check_equal(fixture.memory.live,(size_t)0u); check_equal(gty_app_memory_close(&fixture.process),GTY_OK);
    }
    group("startup cases:") {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("rejects the actual retained graph root before runtime activation without leaking a reservation capacity=%u",capacity) {
        fixture.memory.fail_at=1u; fixture.memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_components_start(gty_app_retained_allocator(&fixture.process),&host,NULL,&fixture.root),capacity?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_null(fixture.root); check_false(fixture.process.cpu_active); check_equal(fixture.memory.calls,(size_t)1u);
        check_equal(fixture.opened,0u); check_equal(fixture.closed,0u); check_equal(fixture.process.retained_bytes,UINT64_C(0));
    }
    }
    it("holds a real retained graph root before activation through stopped callbacks and final destruction") {
        stl_allocator allocator=gty_app_retained_allocator(&fixture.process);
        check_equal(gty_app_components_start(allocator,&host,NULL,&fixture.root),GTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        size_t bytes=fixture.memory.used; check_greater(bytes,(size_t)0u); check_equal(fixture.memory.live,(size_t)1u);
        check_false(fixture.process.cpu_active); check_equal(gty_app_cpu_bytes(&fixture.process),(uint64_t)bytes);
        check_equal(gty_app_components_run(fixture.root),44); check_equal(gty_app_components_stop(fixture.root),GTY_OK);
        check_equal(fixture.opened,1u); check_equal(fixture.closed,1u); check_equal(fixture.close_bytes,bytes);
        check_equal(fixture.memory.used,bytes); check_equal(fixture.process.retained_bytes,(uint64_t)bytes);
        check_equal(gty_app_memory_close(&fixture.process),GTY_INVALID_STATE);
        gty_app_components_destroy(fixture.root); fixture.root=NULL;
        check_equal(fixture.memory.used,(size_t)0u); check_equal(gty_app_cpu_bytes(&fixture.process),UINT64_C(0));
    }
    }
}

suite("startup cases: selected tab-name preparation") {
    static gty_app_process process;
    static gty_app app;
    static gty_app_tab tab;
    static allocation_probe memory;
    before_each() {
        process=(gty_app_process){0}; app=(gty_app){0}; tab=(gty_app_tab){.id=1u,.title_valid=true,.title_generation=42u};
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_equal(gty_app_memory_open(&process,allocation_probe_allocator(&memory)),GTY_OK); process.cpu_active=true;
        app.process=&process; app.tab_set=(gty_app_tab_set){.model={1u,0u,2u},.items=&tab,.capacity=1u};
        stl_allocator allocator={&process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        check_equal(gty_owned_bytes_copy(allocator,vstr_from_cstr("original"),GTY_APP_MAX_TAB_NAME_BYTES,&tab.name),GTY_OK);
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(9));
    }
    after_each() {
        gty_owned_bytes_destroy(&tab.name);
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(0)); process.cpu_active=false;
        check_equal(gty_app_memory_close(&process),GTY_OK);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    group("startup cases:") {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves committed name and title state when selected replacement refuses capacity=%u",capacity) {
        const char *original=tab.name.bytes.data;
        memory.fail_at=memory.calls+1u; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_set_tab_name(&app,1u,vstr_from_cstr("replacement")),capacity?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_true(tab.name.bytes.data==original); check_equal(tab.name.bytes.data,"original");
        check_true(tab.name.allocator.context==&process); check_true(tab.title_valid); check_equal(tab.title_generation,UINT64_C(42));
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(9)); check_equal(memory.used,(size_t)9u);
        check_equal(memory.calls,memory.fail_at); check_equal(app.lifecycle.failure,GTY_OK);
    }
    }
    it("requires capacity for old and replacement names together before any native side effect") {
        const char *original=tab.name.bytes.data;
        memory.limit=memory.used+sizeof("replacement")-1u;
        check_equal(gty_app_set_tab_name(&app,1u,vstr_from_cstr("replacement")),GTY_CAPACITY_EXCEEDED);
        check_true(tab.name.bytes.data==original); check_true(tab.title_valid);
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(9)); check_equal(memory.live,(size_t)1u);
        check_equal(app.lifecycle.failure,GTY_OK);
    }
    it("rejects invalid text before selected allocation and preserves the previous owner") {
        char too_many[GTY_APP_MAX_TAB_NAME_BYTES+1u]; memset(too_many,'A',sizeof(too_many));
        const vstr values[]={vstr_from_cstr("\xc0\xaf"),vstr_from_cstr("a\n"),vstr_from_buf(too_many,33u),vstr_from_buf(too_many,sizeof(too_many))};
        const char *original=tab.name.bytes.data; size_t calls=memory.calls; memory.fail_at=calls+1u;
        for (size_t i=0u;i<sizeof(values)/sizeof(*values);++i)
            check_equal(gty_app_set_tab_name(&app,1u,values[i]),i<2u?GTY_INVALID_DATA:GTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,calls); check_true(tab.name.bytes.data==original); check_true(tab.title_valid);
    }
}
}

suite("startup cases: native window metadata ownership") {
    static gty_app_process process;
    static gty_app initial;
    static allocation_probe memory;
    static gty_window_token tokens[2];
    static gty_workspace_window saved;
    static gty_app_restore_context context;
    static gty_restore_window request;
    static size_t baseline;
    before_each() {
        process=(gty_app_process){0}; initial=(gty_app){0};
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        process.initial=&initial; initial.process=&process; initial.instance=GetModuleHandleW(NULL);
        check_equal(gty_app_memory_open(&process,allocation_probe_allocator(&memory)),GTY_OK); process.cpu_active=true;
        stl_allocator allocator={&process,gty_app_cpu_allocate,gty_app_cpu_deallocate};
        check_equal(gty_window_registry_create(2u,&allocator,&process.windows),GTY_OK);
        process.window_capacity=2u;
        check_equal(gty_window_registry_reserve(process.windows,2u,tokens),GTY_OK);
        initial.registry_token=tokens[0];
        check_equal(gty_window_registry_publish(process.windows,tokens[0],&initial),GTY_OK);
        saved=(gty_workspace_window){.rows=7u,.cols=13u};
        context=(gty_app_restore_context){.process=&process,.tokens=tokens};
        request=(gty_restore_window){.index=1u,.saved=&saved};
        baseline=memory.used;
    }
    after_each() {
        for (size_t i=0u;i<2u;++i) if (gty_app_surface_at(&process,i)!=NULL) {
            gty_app_process_close_window(&process,i); gty_app_process_release(&process,i);
        }
        check_equal(gty_window_registry_cancel_pending(process.windows),GTY_OK);
        gty_window_registry_destroy(process.windows); process.windows=NULL;
        check_equal(gty_app_cpu_bytes(&process),UINT64_C(0)); process.cpu_active=false;
        check_equal(gty_app_memory_close(&process),GTY_OK);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    group("startup cases:") {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves restore metadata refusal=%u and its reserved token without publishing an owner",capacity) {
        size_t calls=memory.calls; memory.fail_at=calls+1u;
        memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_restore_initialize(&context,&request),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_equal(memory.calls,calls+1u); check_equal(memory.used,baseline);
        check_equal(gty_app_cpu_bytes(&process),(uint64_t)baseline);
        gty_window_binding binding;
        check_equal(gty_window_registry_lookup(process.windows,tokens[1],&binding),GTY_OK);
        check_null(binding.owner); check_equal(gty_window_registry_used(process.windows),(size_t)2u);
        check_true(gty_app_surface_at(&process,0u)==&initial);
        check_equal(process.startup_threads.remaining,UINT64_C(0));
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("cancels a locally owned window reservation on metadata refusal=%u",capacity) {
        check_equal(gty_window_registry_retire(process.windows,tokens[1],NULL),GTY_OK);
        size_t calls=memory.calls; memory.fail_at=calls+1u;
        memory.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        gty_app *candidate=NULL;
        check_equal(gty_app_window_reserve(&process,&candidate),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_null(candidate); check_equal(memory.calls,calls+1u); check_equal(memory.used,baseline);
        check_equal(gty_app_cpu_bytes(&process),(uint64_t)baseline);
        check_equal(gty_window_registry_used(process.windows),(size_t)1u);
        gty_window_binding empty;
        check_equal(gty_window_registry_inspect(process.windows,1u,&empty),GTY_OK);
        check_equal(empty.token.id,UINT64_C(0)); check_null(empty.owner);
    }
    }
    it("refuses a full window registry before metadata allocation or publication") {
        size_t calls=memory.calls; memory.fail_at=calls+1u;
        gty_app *candidate=NULL;
        check_equal(gty_app_window_reserve(&process,&candidate),GTY_CAPACITY_EXCEEDED);
        check_null(candidate); check_equal(memory.calls,calls); check_equal(memory.used,baseline);
        check_equal(gty_window_registry_used(process.windows),(size_t)2u);
    }
    it("adopts exactly one charged zeroed object before later restore preparation fails") {
        memory.limit=baseline+sizeof(gty_app); size_t calls=memory.calls;
        /* No startup thread credit: metadata must be adopted before this error. */
        check_equal(gty_app_restore_initialize(&context,&request),GTY_INVALID_STATE);
        gty_app *child=gty_app_surface_at(&process,1u); check_not_null(child);
        check_true(child!=&initial); check_true(child->process==&process); check_true(child->instance==initial.instance);
        check_equal(child->rows,7u); check_equal(child->cols,13u); check_true(child->lifecycle.opening);
        check_null(child->window); check_null(child->font); check_null(child->render_thread);
        check_equal(memory.calls,calls+1u); check_equal(memory.used,baseline+sizeof(gty_app));
        check_equal(memory.peak,baseline+sizeof(gty_app));
        check_equal(gty_app_cpu_bytes(&process),(uint64_t)(baseline+sizeof(gty_app)));
        gty_app_process_close_window(&process,1u);
        check_equal(child->lifecycle.close_phase,GTY_WINDOW_CLOSE_DONE);
        check_equal(memory.used,baseline+sizeof(gty_app));
        gty_app_process_release(&process,1u);
        check_null(gty_app_surface_at(&process,1u)); check_equal(memory.used,baseline);
        check_equal(gty_app_cpu_bytes(&process),(uint64_t)baseline);
        gty_window_binding stale;
        check_equal(gty_window_registry_lookup(process.windows,tokens[1],&stale),GTY_INVALID_STATE);
    }
    it("refuses one byte less than the exact window object without changing its binding") {
        memory.limit=baseline+sizeof(gty_app)-1u;
        check_equal(gty_app_restore_initialize(&context,&request),GTY_CAPACITY_EXCEEDED);
        check_equal(memory.used,baseline); check_null(gty_app_surface_at(&process,1u));
        gty_window_binding reserved;
        check_equal(gty_window_registry_lookup(process.windows,tokens[1],&reserved),GTY_OK);
        check_null(reserved.owner); check_equal(gty_app_cpu_bytes(&process),(uint64_t)baseline);
    }
    it("keeps initial stack storage independent of dynamic metadata admission and retirement") {
        request.index=0u; size_t calls=memory.calls; memory.fail_at=calls+1u;
        check_equal(gty_app_restore_initialize(&context,&request),GTY_INVALID_STATE);
        check_equal(memory.calls,calls); check_equal(memory.used,baseline);
        check_true(gty_app_surface_at(&process,0u)==&initial); check_true(initial.process==&process);
        gty_app_process_close_window(&process,0u); gty_app_process_release(&process,0u);
        check_equal(memory.used,baseline); check_true(process.initial==&initial);
        check_equal(initial.rows,7u); check_equal(initial.cols,13u);
    }
    }
}

typedef struct tab_storage_probe { size_t calls, fail_at, bytes; } tab_storage_probe;
static stl_status tab_storage_allocate(void *self, size_t bytes, void **out) {
    tab_storage_probe *probe = self; *out = NULL;
    if (++probe->calls == probe->fail_at) return STL_OUT_OF_MEMORY;
    void *storage = malloc(bytes); if (storage == NULL) return STL_OUT_OF_MEMORY;
    probe->bytes += bytes; *out = storage; return STL_OK;
}
static void tab_storage_deallocate(void *self, void *storage, size_t bytes) {
    tab_storage_probe *probe = self; check_less_equal(bytes, probe->bytes);
    probe->bytes -= bytes; free(storage);
}

static bool startup_path(const char *directory, const char *name, wchar_t out[1024]) {
    char text[4096]; int n = fmt(text, sizeof(text), "{}/{}", directory, name);
    return n > 0 && (size_t)n < sizeof(text) &&
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, out, 1024) > 0;
}
static bool startup_text(const wchar_t *path, const char *text) {
    HANDLE file = CreateFileW(path, GENERIC_WRITE, 0u, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD count; size_t length = strlen(text);
    bool ok = length <= MAXDWORD && WriteFile(file, text, (DWORD)length, &count, NULL) != 0 && count == length;
    if (!CloseHandle(file)) ok = false;
    return ok;
}

static gty_status startup_wait_title(gty_termio *termio, const char *expected) {
    ULONGLONG deadline = GetTickCount64() + 3000u;
    do {
        char title[GTY_VT_MAX_TITLE_BYTES + 1u]; size_t bytes; uint64_t generation;
        gty_status status = gty_termio_copy_title(termio, title, sizeof(title), &bytes, &generation);
        if (status != GTY_OK) return status;
        if (strcmp(title, expected) == 0) return GTY_OK;
        Sleep(10u);
    } while (GetTickCount64() < deadline);
    return GTY_TIMEOUT;
}

typedef struct startup_ack_view {
    gty_app *app;
    gty_termio *previous;
    bool seen, coherent;
} startup_ack_view;
static LRESULT CALLBACK startup_observe_ack(HWND window, UINT message, WPARAM wparam,
    LPARAM lparam, UINT_PTR id, DWORD_PTR context) {
    startup_ack_view *view = (startup_ack_view *)context;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window, startup_observe_ack, id);
    if (message == WM_SETTEXT && !view->seen && view->app->termio != view->previous) {
        gty_app *app = view->app;
        view->seen = true;
        view->coherent = app->tab_set.model.count == 2u && app->tab_set.model.selected == 1u &&
            app->tab_set.model.next_id == 3u && gty_app_active_tab(app) == 1u &&
            gty_app_tab_termio(&app->tab_set.items[1]) == app->termio &&
            gty_app_tab_termio(&app->tab_set.items[0]) == view->previous &&
            app->render_layout.panes[app->render_layout.focused].termio == app->termio;
    }
    return DefSubclassProc(window, message, wparam, lparam);
}
typedef struct tab_title_reentry { gty_app *app; bool fired; gty_status status; } tab_title_reentry;
static LRESULT CALLBACK startup_reorder_title(HWND window, UINT message, WPARAM wparam,
    LPARAM lparam, UINT_PTR id, DWORD_PTR context) {
    tab_title_reentry *probe = (tab_title_reentry *)context;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window, startup_reorder_title, id);
    if (message == TCM_SETITEMW && !probe->fired) {
        probe->fired = true; probe->status = gty_app_reorder_tab(probe->app, 0u, 1u);
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

static LRESULT CALLBACK startup_fail_dialog_destroy(HWND window, UINT message, WPARAM wparam,
    LPARAM lparam, UINT_PTR id, DWORD_PTR context) {
    if (message == WM_DESTROY) gty_app_input_result((gty_app *)context, GTY_IO_ERROR);
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window, startup_fail_dialog_destroy, id);
    return DefSubclassProc(window, message, wparam, lparam);
}

typedef struct startup_fixture {
    gty_app app;
    gty_app_process process;
    stl_allocator pty_allocator;
    unsigned failure, closes, fonts, renderers, ptys;
    gty_status last_font_status, last_renderer_status;
    bool override_workers;
    uint64_t worker_demand;
    gty_status worker_status;
    uint32_t observed_face,observed_pixels;
    int observed_font_generation;
    float observed_transparency;
    HWND observed_window;
    HIMC detached_ime;
    unsigned split_step;
    bool split_wait_green;
    ULONGLONG split_deadline;
    gty_status split_driver_status;
    bool inspect_shell_startup;
    uint32_t shell_missing;
    gty_status bootstrap_prepare_error, bootstrap_reported;
    unsigned bootstrap_reports;
    bool bootstrap_report_owned;
    char observed_directory[GTY_SHELL_PATH_MAX_BYTES+1];
    bool inspect_directory;
    gty_status directory_error;
} startup_fixture;

static gty_status startup_tab_command(startup_fixture *f) {
    char command[1024];
    int length = fmt(command, sizeof(command), "\"{}\" --tab-session", CLEARTTY_PTY_CHILD_PATH);
    if (length <= 0 || (size_t)length >= sizeof(command)) return GTY_CAPACITY_EXCEEDED;
    gty_status status=gty_app_option_set(gty_app_retained_allocator(f->app.process),vstr_from_cstr(command),INT_MAX,&f->app.command);
    if (status!=GTY_OK) return status;
    f->app.rows = 12u; f->app.cols = 80u;
    f->app.config.surface.rows = 12; f->app.config.surface.cols = 80;
    f->failure = 4u;
    return GTY_OK;
}

static bool startup_tab_point(HWND control, size_t index, LPARAM *out) {
    RECT rect;
    if (!SendMessageW(control, TCM_GETITEMRECT, index, (LPARAM)&rect)) return false;
    *out = MAKELPARAM((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
    return true;
}

static bool startup_tab_close_point(gty_app *app, size_t index, LPARAM *out) {
    RECT button;
    if (gty_app_tab_close_rect(app,index,&button) != GTY_OK) return false;
    *out = MAKELPARAM((button.left+button.right)/2,(button.top+button.bottom)/2);
    return true;
}

/* Exercise the real parent's owner-draw dispatch into a memory DC. Occluding
 * desktop windows cannot supply these pixels or turn this into a screen test. */
static bool startup_tab_close_ink(gty_app *app, size_t index) {
    RECT client, item, button;
    if (!GetClientRect(app->tab_control,&client) ||
        !SendMessageW(app->tab_control,TCM_GETITEMRECT,index,(LPARAM)&item) ||
        gty_app_tab_close_rect(app,index,&button) != GTY_OK) return false;
    HDC source = GetDC(app->tab_control), memory = NULL;
    HBITMAP bitmap = NULL; HGDIOBJ previous = NULL; bool ink = false, valid = source != NULL;
    if (valid) { memory = CreateCompatibleDC(source); valid = memory != NULL; }
    if (valid) { bitmap = CreateCompatibleBitmap(source,client.right,client.bottom); valid = bitmap != NULL; }
    if (valid) { previous = SelectObject(memory,bitmap); valid = previous != NULL && previous != HGDI_ERROR; }
    if (valid) {
        DRAWITEMSTRUCT draw = {.CtlType=ODT_TAB,.CtlID=GTY_IDC_TABS,.itemID=(UINT)index,
            .itemAction=ODA_DRAWENTIRE,.itemState=ODS_SELECTED,.hwndItem=app->tab_control,.hDC=memory,.rcItem=item};
        valid = SendMessageW(app->window,WM_DRAWITEM,GTY_IDC_TABS,(LPARAM)&draw) == TRUE && app->lifecycle.failure == GTY_OK;
        COLORREF base = GetPixel(memory,button.left,button.top);
        valid = valid && base != CLR_INVALID;
        for (LONG y=button.top; valid && y<button.bottom; ++y) for (LONG x=button.left; x<button.right; ++x) {
            COLORREF pixel = GetPixel(memory,x,y);
            if (pixel == CLR_INVALID) valid = false;
            else if (pixel != base) ink = true;
        }
    }
    if (previous != NULL && previous != HGDI_ERROR && SelectObject(memory,previous) == NULL) valid = false;
    if (bitmap != NULL && !DeleteObject(bitmap)) valid = false;
    if (memory != NULL && !DeleteDC(memory)) valid = false;
    if (source != NULL && ReleaseDC(app->tab_control,source) == 0) valid = false;
    return valid && ink;
}

static LRESULT CALLBACK startup_reject_tab_item(HWND window, UINT message, WPARAM wparam,
    LPARAM lparam, UINT_PTR id, DWORD_PTR context) {
    if (message == TCM_INSERTITEMW && context == 0u) return -1; /* Allocation-admission failure. */
    if (message == TCM_DELETEALLITEMS && context == 1u) return FALSE; /* Keep old native items. */
    if (message == TCM_SETITEMW && context == 2u) return FALSE;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window, startup_reject_tab_item, id);
    return DefSubclassProc(window, message, wparam, lparam);
}

static LRESULT CALLBACK startup_split_driver(HWND window, UINT message, WPARAM wparam,
    LPARAM lparam, UINT_PTR id, DWORD_PTR context) {
    startup_fixture *f = (startup_fixture *)context;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window, startup_split_driver, id);
    if (message != WM_TIMER || wparam != 2u) return DefSubclassProc(window, message, wparam, lparam);
    char title[GTY_VT_MAX_TITLE_BYTES + 1u]; size_t bytes; uint64_t generation;
    f->split_driver_status = gty_termio_copy_title(f->app.termio, title, sizeof(title), &bytes, &generation);
    if (f->split_driver_status == GTY_OK) {
        const char *expected = f->split_wait_green ? "tab-green" : "tab-blue";
        if (strcmp(title, expected) == 0) {
            UINT next_message; WPARAM key;
            if (f->split_wait_green) {
                f->split_wait_green = false; next_message = WM_KEYDOWN; key = VK_F2;
            } else if (++f->split_step == 4u) { next_message = WM_CLOSE; key = 0u; }
            else { f->split_wait_green = true; next_message = WM_CHAR; key = 'g'; }
            if (!PostMessageW(window, next_message, key, 0)) f->split_driver_status = GTY_DEPENDENCY_ERROR;
            f->split_deadline = GetTickCount64() + 3000u;
        } else if (GetTickCount64() >= f->split_deadline) f->split_driver_status = GTY_TIMEOUT;
    }
    if (f->split_driver_status != GTY_OK) (void)PostMessageW(window, WM_CLOSE, 0u, 0);
    return 0;
}

static gty_status startup_font(void *self, const gty_app_font_request *request, gty_font **out) {
    startup_fixture *f = self;
    ++f->fonts;
    f->observed_font_generation = f->app.config.generation;
    f->observed_face = request->sources[0].face_index; f->observed_pixels = request->options.pixel_height;
    if (f->failure == 0u) { *out = NULL; return GTY_INVALID_DATA; }
    gty_status status = gty_font_create_chain(request->allocator, request->sources, request->source_count, &request->options,
        request->icon_height_scale, &request->axes, request->weight, out);
    f->last_font_status = status; return status;
}
static gty_status startup_renderer(void *self, const gty_gl_renderer_config *config, gty_gl_renderer **out) {
    startup_fixture *f = self;
    ++f->renderers;
    f->observed_window = config->native_window;
    f->observed_transparency = config->background_transparency;
    if (quick_trace.enabled && !SetWindowSubclass(config->native_window,startup_quick_observe,78u,0u)) return GTY_DEPENDENCY_ERROR;
    if (f->failure == 1u) { *out = NULL; return GTY_OUT_OF_MEMORY; }
    gty_status status = gty_gl_renderer_create(config, out);
    f->last_renderer_status = status; return status;
}
/* Measure actual system-shell coverage before handing the IO to the worker.
 * Both covered and uncovered startup text must leave the Session usable. */
static gty_status startup_inspect_shell(startup_fixture *f, gty_termio *io) {
    char text[16384]; size_t length = 0u; bool prompt = false;
    ULONGLONG deadline = GetTickCount64() + 3000u;
    while (!prompt && GetTickCount64() < deadline) {
        gty_status status = gty_termio_copy_text(io, text, sizeof(text), &length);
        if (status != GTY_OK) return status;
        prompt = memchr(text, '>', length) != NULL;
        if (!prompt) Sleep(10u);
    }
    if (!prompt) return GTY_TIMEOUT;
    vstr input = vstr_from_buf(text, length);
    while (input.len != 0u) {
        uint32_t scalar; bool present;
        if (!vstr_utf8_next(&input, &scalar)) return GTY_INVALID_DATA;
        if (scalar < 0x20u) continue;
        gty_status status = gty_font_has_codepoint(f->app.font, scalar, &present);
        if (status != GTY_OK) return status;
        if (!present && f->shell_missing == 0u) f->shell_missing = scalar;
    }
    return GTY_OK;
}
static gty_status startup_pty(void *self, stl_allocator allocator, const gty_session_options *request, gty_termio **out) {
    startup_fixture *f = self;
    f->pty_allocator = allocator;
    if (f->inspect_directory) {
        check_less(request->directory.len,sizeof(f->observed_directory));
        if (request->directory.len != 0u) memcpy(f->observed_directory,request->directory.data,request->directory.len);
        f->observed_directory[request->directory.len] = '\0';
    }
    ++f->ptys;
    if (f->failure == 2u) { *out = NULL; return GTY_IO_ERROR; }
    gty_status status = gty_termio_launch(allocator, request, out);
    if (status == GTY_OK && f->inspect_shell_startup) status = startup_inspect_shell(f, *out);
    return status;
}
CMETA_IMPLEMENTS(gty_app_font_factory, startup_fonts, 0u, .create = startup_font);
CMETA_IMPLEMENTS(gty_app_render_factory, startup_renderers, 0u, .create = startup_renderer);
static gty_status startup_workers(void *self, uint64_t *out) {
    startup_fixture *f = self;
    if (f->override_workers) { *out = f->worker_demand; return f->worker_status; }
    return gty_app_session_runtime_threads(self, out);
}
static gty_status startup_directory(void *self, gty_termio *io, gty_shell_directory *out) {
    startup_fixture *f = self;
    if (f->directory_error != GTY_OK) return f->directory_error;
    return gty_app_session_directory(self,io,out);
}
CMETA_IMPLEMENTS(gty_session_backend, startup_ptys, 0u, .runtime_threads = startup_workers, .create = startup_pty,
    .directory = startup_directory,
    .progress = gty_app_session_progress,
    .notification = gty_app_session_notification,
    .close = gty_app_session_close, .poll_exit = gty_app_session_poll_exit,
    .input_modes = gty_app_session_input_modes, .scroll_view = gty_app_session_scroll_view,
    .enqueue_input = gty_app_session_enqueue_input, .enqueue_paste = gty_app_session_enqueue_paste,
    .copy_title = gty_app_session_copy_title, .history_info = gty_app_session_history_info,
    .service_clipboard = gty_app_session_service_clipboard,
    .dimensions = gty_app_session_dimensions, .copy_transcript = gty_app_session_copy_transcript,
    .selection = gty_app_session_selection, .links = gty_app_session_links, .ime = gty_app_session_ime);

static gty_status startup_open(void *context, const gty_app_services *services) {
    startup_fixture *f = context;
    gty_status status = gty_app_process_open(&f->process, services);
    if (status == GTY_OK && f->failure == 3u) return GTY_DEPENDENCY_ERROR;
    return status;
}
static void startup_close(void *context) {
    startup_fixture *f = context;
    ++f->closes;
    gty_app_process_close(&f->process);
}
static int startup_run(void *context) {
    startup_fixture *f = context;
    if (!PostMessageW(f->app.window, WM_CLOSE, 0u, 0)) return 1;
    return gty_app_run(&f->process);
}

/* Root preparation is already explicit in this fixture; never change process-
 * global DPI or parse the test runner's CLI. All remaining bootstrap adapters
 * below are the production Component/Process/resource operations. */
static gty_status startup_bootstrap_prepare(void *self) {
    gty_app_bootstrap_context *context = self;
    return ((startup_fixture *)context->host.context)->bootstrap_prepare_error;
}
static gty_status startup_bootstrap_report(void *self, gty_status status) {
    gty_app_bootstrap_context *context = self;
    startup_fixture *f = context->host.context;
    ++f->bootstrap_reports; f->bootstrap_reported = status;
    f->bootstrap_report_owned = context->restore_owner == NULL && context->process->restore == NULL &&
        context->app->command.bytes.data != NULL && context->process->control.failure == status;
    return GTY_OK; /* Capture the diagnostic boundary without displaying a modal UI. */
}

typedef struct startup_keyboard_probe { size_t texts, tabs; char byte; } startup_keyboard_probe;
static gty_status startup_keyboard_text(void *context, vstr text) {
    startup_keyboard_probe *p = context; ++p->texts;
    if (text.len != 1u) return GTY_INVALID_DATA;
    p->byte = text.data[0]; return GTY_OK;
}
typedef struct startup_composition_probe { char bytes[16]; size_t length, calls; } startup_composition_probe;
static gty_status startup_composition_text(void *context,vstr text) {
    startup_composition_probe *probe=context;
    if (text.len>sizeof(probe->bytes)-probe->length) return GTY_CAPACITY_EXCEEDED;
    memcpy(probe->bytes+probe->length,text.data,text.len);
    probe->length+=text.len; ++probe->calls; return GTY_OK;
}
static gty_status startup_keyboard_tab(void *context) { ++((startup_keyboard_probe *)context)->tabs; return GTY_OK; }
static gty_status startup_keyboard_noop(void *context) { (void)context; return GTY_OK; }
static struct { char text[256]; size_t length, calls; } vi_clipboard;
static gty_status startup_vi_copy(void *context) {
    gty_app *app = context; ++vi_clipboard.calls;
    return gty_session_copy_for_clipboard(gty_app_active_session(app),vi_clipboard.text,sizeof(vi_clipboard.text),&vi_clipboard.length);
}
static gty_status startup_vi_chars(gty_app *app, const char *text) {
    for (size_t i = 0u; text[i] != '\0'; ++i) {
        (void)SendMessageW(app->window,WM_CHAR,(WPARAM)(unsigned char)text[i],1);
        if (app->lifecycle.failure != GTY_OK) return app->lifecycle.failure;
    }
    return GTY_OK;
}
/* The production GUI owner and test run on the same thread, so its keyboard
 * state is local: no SendInput or user keyboard/foreground manipulation. */
static gty_status startup_keyboard_drain(gty_app_process *process) {
    MSG pending; size_t count = 0u;
    while (PeekMessageW(&pending, NULL, 0u, 0u, PM_NOREMOVE)) {
        if (++count > 1024u) return GTY_CAPACITY_EXCEEDED;
        bool more;
        gty_status status = gty_app_process_next(process, &more);
        if (status != GTY_OK) return status;
        if (!more) return GTY_INVALID_STATE;
    }
    return GTY_OK;
}

#include "hints_window_helpers.h"
#include "watch_window_helpers.h"
#include "appearance_window_helpers.h"
#include "quick_window_helpers.h"
#include "progress_window_helpers.h"
#include "notification_window_helpers.h"
#include "drop_window_helpers.h"
suite("native Component startup ownership") {
    static startup_fixture f;
    static component_owner_fixture component_memory;
    static DPI_AWARENESS_CONTEXT previous_dpi;
    static gty_app_services factories;
    static gty_app_component_host host;
    static gty_app_bootstrap_context bootstrap_context;
    static gty_font *candidate_font;
    static gty_render_state theme_snapshot;
    static gty_workspace *theme_workspace, *theme_restored;
    static gty_owned_bytes theme_encoded;
    static HANDLE watch_write_lock;
    static gty_win32_hotkeys quick_blocker;
    static gty_app_tab_set tab_candidate;
    static tab_storage_probe tab_allocations;
    static gty_owned_bytes binding_path;
    static gty_owned_bytes binding_name;
    static gty_owned_bytes binding_payload;
    static char include_directory[1024];
    static wchar_t include_root[1024], include_sub[1024], include_files[6][1024];
    static bool include_root_created, include_sub_created, include_created[6];
    static hb_blob_t *sized_font_blob;
    static char sized_font_path[1024];
    static bool sized_font_created;
    static BYTE saved_keyboard[256];
    static bool keyboard_saved;
    static startup_keyboard_probe keyboard_probe;
    static gty_session_regex_list regex_list;
    static gty_regex_opening regex_opening;
    static startup_hint_probe hint_probe;
    before_each() {
        char command[1024];
        int length;
        f = (startup_fixture){0};
        component_memory=(component_owner_fixture){0};
        memset(&quick_trace,0,sizeof(quick_trace));
        memset(&vi_clipboard,0,sizeof(vi_clipboard));
        f.app.process = &f.process;
        f.process.initial = &f.app;
        check_equal(gty_app_memory_open(&f.process,gty_heap_allocator()),GTY_OK);
        previous_dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        check_not_null(previous_dpi);
        f.app.instance = GetModuleHandleW(NULL);
        f.app.show = SW_HIDE;
        gty_config_defaults(&f.app.config); f.app.config.limits.windows_max = 8u;
        f.app.config.limits.sessions_max = 64u;
        f.app.config.limits.tabs_max = 8u; f.app.config.limits.runtime_threads_max = 1024u; f.app.config.limits.panes_per_tab_max = 16u; f.app.config.limits.gpu_storage_bytes_max = UINT64_C(1073741824);
        f.app.config.font.file = vstr_from_cstr(CLEARTTY_PRIMARY_FONT_PATH);
        f.app.rows = 4u; f.app.cols = 40u;
        f.app.config.surface.rows = 4; f.app.config.surface.cols = 40;
        f.app.config.surface.scrollback_lines = 32;
        length = fmt(command, sizeof(command), "\"{}\" --strict-error", CLEARTTY_PTY_CHILD_PATH);
        check_true(length > 0 && (size_t)length < sizeof(command));
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_from_v(vstr_from_cstr(command)),INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        host = (gty_app_component_host){&f, startup_open, startup_close, startup_run};
        factories = (gty_app_services){
            gty_app_font_factory_bind(&f, &startup_fonts_vtable),
            gty_app_render_factory_bind(&f, &startup_renderers_vtable),
            gty_session_backend_bind(&f, &startup_ptys_vtable)};
        bootstrap_context = (gty_app_bootstrap_context){.app = &f.app, .process = &f.process,
            .host = host, .factories = &factories};
    }
    after_each() {
        check_equal(gty_win32_hotkeys_close(&quick_blocker),GTY_OK);
        if (watch_write_lock != NULL) { check_true(CloseHandle(watch_write_lock) != 0); watch_write_lock = NULL; }
        startup_hint_reset(&hint_probe);
        gty_workspace_destroy(theme_workspace); theme_workspace = NULL;
        gty_workspace_destroy(theme_restored); theme_restored = NULL;
        gty_owned_bytes_destroy(&theme_encoded);
        gty_session_regex_reset(&regex_list); gty_regex_opening_reset(&regex_opening);
        if (keyboard_saved) { check_true(SetKeyboardState(saved_keyboard) != 0); keyboard_saved = false; }
        gty_app_tabs_discard(&tab_candidate); gty_owned_bytes_destroy(&binding_payload); gty_owned_bytes_destroy(&binding_path); gty_owned_bytes_destroy(&binding_name);
        gty_render_state_destroy(&theme_snapshot);
        MSG message;
        if (f.detached_ime != NULL && f.app.window != NULL) {
            (void)ImmAssociateContext(f.app.window, f.detached_ime);
            f.detached_ime = NULL;
        }
        if (f.app.window != NULL) {
            while (PeekMessageW(&message, f.app.window, WM_CHAR, WM_CHAR, PM_REMOVE)) {}
            while (PeekMessageW(&message, f.app.window, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE)) {}
            while (PeekMessageW(&message, f.app.window, WM_CLOSE, WM_CLOSE, PM_REMOVE)) {}
        }
        /* Unpublished font candidates borrow the process allocator too. Retire
         * them before Component teardown checks that every process byte left. */
        gty_font_destroy(candidate_font); candidate_font = NULL;
        gty_app_components_destroy(f.process.components); f.process.components = NULL;
        check_null(component_memory.storage); check_equal(component_memory.bytes,(size_t)0u);
        /* Also cleans a fixture interrupted by a fatal assertion. */
        gty_app_process_close(&f.process);
        if (f.process.quick_keys[0].key != 0u) {
            check_null(f.process.hotkeys.window); check_equal(f.process.hotkeys.mask,0u);
            check_equal(gty_win32_hotkeys_open(&quick_blocker,f.process.quick_keys),GTY_OK);
            check_equal(gty_win32_hotkeys_close(&quick_blocker),GTY_OK);
        }
        check_equal(f.process.threads.used, UINT64_C(0)); check_null(f.process.gui_charge.budget);
        f.process.restore = NULL;
        gty_workspace_destroy(bootstrap_context.restore_owner); bootstrap_context.restore_owner = NULL;
        if (sized_font_blob != NULL) hb_blob_destroy(sized_font_blob); sized_font_blob = NULL;
        if (sized_font_created) { check_equal(cmeta_fs_unlink(sized_font_path),0); sized_font_created = false; }
        gty_app_release_storage(&f.app);
        check_equal(gty_app_memory_close(&f.process),GTY_OK);
        /* All fixture windows/receivers and native workers are gone. Drain the
         * whole private test-thread queue: filtering only WM_QUIT can leave it
         * deferred behind an unmatched WM_NULL and leak it into the next case.
         * This is the same ownership boundary as the detach fixture teardown. */
        while (PeekMessageW(&message, NULL, 0u, 0u, PM_REMOVE)) {}
        if (previous_dpi != NULL) (void)SetThreadDpiAwarenessContext(previous_dpi);
        previous_dpi = NULL;
        for (unsigned i = 0u; i < 6u; ++i) if (include_created[i]) {
            check_true(DeleteFileW(include_files[i]) != 0); include_created[i] = false;
        }
        if (include_sub_created) { check_true(RemoveDirectoryW(include_sub) != 0); include_sub_created = false; }
        if (include_root_created) { check_true(RemoveDirectoryW(include_root) != 0); include_root_created = false; }
    }

    #include "hints_window_cases.h"
    #include "theme_window_cases.h"
    #include "watch_window_cases.h"
    #include "system_theme_window_cases.h"
    #include "appearance_window_cases.h"
    #include "quick_window_cases.h"
    #include "progress_window_cases.h"
    #include "notification_window_cases.h"
    #include "drop_window_cases.h"

    group("startup cases:") {
    it("starts a native surface from the user daily INI theme font and keyboard selections") {
        stl_allocator allocator = gty_heap_allocator();
        vstr path = vstr_from_cstr(CLEARTTY_DAILY_CONFIG_PATH);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_from_v(path),GTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),GTY_OK); check_not_null(f.app.config_path.bytes.data);
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),path, 1, gty_app_config_reader, &allocator,
            &f.app.config, &f.app.config_source, &f.app.config_error), GTY_OK);
        check_equal(gty_config_profile_count(f.app.config_source), (size_t)2u);
        check_equal(gty_config_hint_count(f.app.config_source),(size_t)2u);
        check_equal(f.app.config.colors.background, UINT32_C(0x1e1e2eff));
        check_equal(gty_app_key_path(&f.app, &f.app.config, f.app.config_source, &binding_path), GTY_OK);
        gty_keybind_table keys;
        check_equal(gty_app_read_keys(allocator, binding_path.bytes.data, &keys), GTY_OK);
        check_equal(keys.count, (size_t)32u);
        /* This fixture explicitly selects its deterministic child command;
         * font/theme/grid/limits are the actual user's committed file. */
        f.app.command_explicit = true; f.failure = 4u;
        f.app.rows = (uint32_t)f.app.config.surface.rows;
        f.app.cols = (uint32_t)f.app.config.surface.cols;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_not_null(f.app.window); check_not_null(f.app.font);
        check_not_null(gty_app_active_session(&f.app));
        check_equal(f.process.sessions.used, UINT64_C(1));
        check_greater(gty_app_cpu_bytes(&f.process), UINT64_C(0));
    }
    for (unsigned missing = 0u; missing < 2u; ++missing) {
    it("rejects absent or insufficient thread quota before fonts surfaces and children missing=%u", missing) {
        f.app.config.limits.runtime_threads_max = missing != 0u ? 0u : 3u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components),
            missing != 0u ? GTY_INVALID_DATA : GTY_CAPACITY_EXCEEDED);
        check_equal(f.fonts, 0u); check_equal(f.renderers, 0u); check_equal(f.ptys, 0u);
        check_null(f.app.window); check_equal(f.process.threads.used, UINT64_C(0));
        check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app));
    }
    }
    for (unsigned invalid = 0u; invalid < 2u; ++invalid) {
    it("propagates a failed or overflowing provider thread plan before native construction invalid=%u", invalid) {
        f.override_workers = true; f.worker_demand = UINT64_MAX;
        f.worker_status = invalid != 0u ? GTY_IO_ERROR : GTY_OK;
        f.app.config.limits.runtime_threads_max = UINT64_MAX;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components),
            invalid != 0u ? GTY_IO_ERROR : GTY_CAPACITY_EXCEEDED);
        check_equal(f.fonts, 0u); check_equal(f.renderers, 0u); check_equal(f.ptys, 0u);
        check_equal(f.process.threads.used, UINT64_C(0)); check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app));
    }
    }
    it("runs at exactly four threads and moves the last tab by transferring its joined render credit") {
        check_equal(startup_tab_command(&f), GTY_OK);
        tstr file_text = tstr_format("[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=4\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n"
            "[font]\nfile=\"{}\"\n[surface]\nrows=12\ncols=80\nscrollback_lines=32\n", CLEARTTY_PRIMARY_FONT_PATH);
        check_not_null(file_text);
        gty_config_file file = {.path=vstr_from_cstr(CLEARTTY_TEST_DUMP_DIR "/thread-quota.ini"),.text=tstr_to_v(file_text)};
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_from_v(file.path),GTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),GTY_OK); check_not_null(f.app.config_path.bytes.data);
        gty_status replayed = gty_config_source_replay(gty_heap_allocator(),&file, 1u, 1, &f.app.config, &f.app.config_source);
        tstr_free(file_text); check_equal(replayed, GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(f.process.threads.used, UINT64_C(4)); check_equal(f.process.startup_threads.remaining, UINT64_C(0));
        check_true(f.pty_allocator.context == &f.process);
        check_true(f.pty_allocator.allocate == gty_app_cpu_allocate);
        check_true(f.pty_allocator.deallocate == gty_app_cpu_deallocate);
        check_greater(gty_app_cpu_bytes(&f.process),
            (uint64_t)((size_t)f.app.rows*f.app.cols*(sizeof(gty_cell)+2u*sizeof(gty_cell_text))));
        gty_session *owner = gty_app_active_session(&f.app);
        check_equal(gty_app_new_tab(&f.app), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_app_split(&f.app, true), GTY_CAPACITY_EXCEEDED); check_equal(f.ptys, 1u);
        uint64_t available;
        check_equal(gty_app_palette_available(&f.app, &available), GTY_OK);
        check_equal(available & gty_action_mask(GTY_ACTION_NEW_TAB), UINT64_C(0));
        check_not_equal(available & gty_action_mask(GTY_ACTION_DETACH_TAB), UINT64_C(0));
        check_equal(gty_app_detach(&f.app, false), GTY_OK);
        gty_app *child = gty_app_surface_at(&f.process, 1u); check_not_null(child);
        check_true(gty_app_active_session(child) == owner); check_null(f.app.render_charge.budget);
        check_true(child->render_charge.budget == &f.process.threads);
        check_equal(f.process.threads.used, UINT64_C(4)); check_equal(f.ptys, 1u);
        (void)SendMessageW(child->window, WM_CLOSE, 0u, 0);
        check_equal(f.process.threads.used, UINT64_C(1));
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_equal(f.process.threads.used, UINT64_C(0));
        check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app));
    }
    it("rolls back every candidate tab-storage allocation failure without touching borrowed payloads") {
        tab_allocations = (tab_storage_probe){0};
        stl_allocator allocator = {&tab_allocations, tab_storage_allocate, tab_storage_deallocate};
        check_equal(gty_owned_bytes_copy(gty_heap_allocator(),vstr_from_cstr("unchanged binding"),GTY_APP_MAX_TAB_NAME_BYTES,&binding_payload),GTY_OK);
        gty_app_tab record = {.id = 1u, .name = binding_payload};
        gty_app_tab_set view = {.model = {1u, 0u, 2u}, .items = &record, .capacity = 1u};
        check_equal(gty_app_tabs_copy(&view, 9u, &allocator, &tab_candidate), GTY_OK);
        check_true(tab_candidate.items != view.items); check_true(tab_candidate.items[0].name.bytes.data == binding_payload.bytes.data);
        size_t calls = tab_allocations.calls; check_greater(calls, (size_t)0u);
        gty_app_tabs_discard(&tab_candidate); check_equal(tab_allocations.bytes, (size_t)0u);
        for (size_t i = 1u; i <= calls; ++i) {
            tab_allocations = (tab_storage_probe){.fail_at = i};
            check_equal(gty_app_tabs_copy(&view, 9u, &allocator, &tab_candidate), GTY_OUT_OF_MEMORY);
            check_null(tab_candidate.storage); check_null(tab_candidate.items); check_equal(tab_allocations.bytes, (size_t)0u);
            check_equal(record.name.bytes.data, "unchanged binding"); check_equal(record.id, UINT32_C(1));
        }
        tab_allocations = (tab_storage_probe){0};
        check_equal(gty_app_tabs_copy(&view, SIZE_MAX/sizeof(record)+1u, &allocator, &tab_candidate), GTY_CAPACITY_EXCEEDED);
        check_equal(tab_allocations.calls, (size_t)0u);
    }
    it("requires an explicit tab quota and allocates actual extents instead of the uint64 limit") {
        f.app.config.limits.tabs_max = 0u; f.app.config.limits.runtime_threads_max = 1024u; f.app.config.limits.panes_per_tab_max = 16u; f.app.config.limits.gpu_storage_bytes_max = UINT64_C(1073741824);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_INVALID_DATA);
        check_null(f.process.windows); check_equal(f.fonts, 0u); check_equal(f.ptys, 0u);
        f.app.config.limits.tabs_max = UINT64_MAX; f.app.config.limits.runtime_threads_max = 1024u; f.app.config.limits.panes_per_tab_max = 16u; f.app.config.limits.gpu_storage_bytes_max = UINT64_C(1073741824); f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_equal(f.process.tabs.limit, UINT64_MAX); check_equal(f.process.tabs.used, UINT64_C(1));
        check_equal(f.app.tab_set.capacity, (size_t)1u);
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_null(f.process.windows); check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app));
    }
    it("creates and reorders ten dynamic tabs with stable IDs and reuses released quota") {
        check_equal(startup_tab_command(&f), GTY_OK); f.app.config.limits.tabs_max = 10u; f.app.config.limits.runtime_threads_max = 1024u; f.app.config.limits.panes_per_tab_max = 16u; f.app.config.limits.gpu_storage_bytes_max = UINT64_C(1073741824);
        f.app.config.surface.resize_wait_ms = 1000; /* Explicit multi-child workload deadline. */
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        for (unsigned i = 1u; i < 10u; ++i) check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(f.app.tab_set.model.count, (size_t)10u); check_equal(f.process.tabs.used, UINT64_C(10));
        for (size_t i = 0u; i < 10u; ++i) check_equal(f.app.tab_set.items[i].id, (uint32_t)i+1u);
        gty_termio *selected = f.app.termio;
        check_equal(gty_app_new_tab(&f.app), GTY_CAPACITY_EXCEEDED); check_equal(f.ptys, 10u);
        check_equal(gty_app_reorder_tab(&f.app, 9u, 0u), GTY_OK);
        check_equal(f.app.tab_set.items[0].id, UINT32_C(10)); check_true(f.app.termio == selected);
        check_equal(gty_app_close_index(&f.app, 5u), GTY_OK); check_equal(f.process.tabs.used, UINT64_C(9));
        check_equal(gty_app_new_tab(&f.app), GTY_OK); check_equal(f.app.tab_set.items[9].id, UINT32_C(11));
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_equal(f.process.tabs.used, UINT64_C(0)); check_equal(f.process.sessions.used, UINT64_C(0));
        check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app)); check_null(f.app.tab_set.storage);
    }
    it("applies a schema-composed theme through native Session defaults and renderer startup") {
        f.failure = 4u;
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_dup(CLEARTTY_THEME_CONFIG_PATH),GTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),GTY_OK); check_not_null(f.app.config_path.bytes.data);
        stl_allocator config_file_allocator_1 = gty_heap_allocator();
        check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),f.app.config_path.bytes, 1, gty_app_config_reader, &config_file_allocator_1,
            &f.app.config, &f.app.config_source, &f.app.config_error), GTY_OK);
        check_equal(f.app.config.colors.background, UINT32_C(0x102030ff));
        check_equal(f.app.config.colors.foreground, UINT32_C(0xf0e0d0ff));
        check_equal(gty_config_source_file_count(f.app.config_source), (size_t)2u);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "strict-ready"), GTY_OK);
        uint64_t frame;
        check_equal(gty_render_thread_request_frame(f.app.render_thread, &frame), GTY_OK);
        check_equal(gty_render_thread_wait_presented(f.app.render_thread, frame, 3000u), GTY_OK);
        check_equal(gty_render_thread_last_status(f.app.render_thread), GTY_OK);
        check_equal(gty_render_thread_stop(f.app.render_thread), GTY_OK);
        check_equal(gty_render_state_init(gty_heap_allocator(), &theme_snapshot, f.app.rows, f.app.cols), GTY_OK);
        size_t copied;
        check_equal(gty_termio_sync_render_state(f.app.termio, &theme_snapshot, &copied), GTY_OK);
        const gty_cell *cell = gty_render_state_cell(&theme_snapshot, 3u, 39u);
        check_equal(cell->background, UINT32_C(0x102030ff)); check_equal(cell->foreground, UINT32_C(0xf0e0d0ff));
        check_equal(f.process.control.failure, GTY_OK);
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_equal(f.process.control.phase, GTY_PROCESS_CLOSED); check_null(f.process.windows);
    }
    it("keeps a real cmd session and render worker usable after uncovered Chinese output") {
        f.failure = 4u; f.inspect_shell_startup = true;
        f.app.config.surface.rows = 30; f.app.rows = 30u;
        f.app.config.surface.cols = 120; f.app.cols = 120u;
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_dup("cmd.exe /d"),INT_MAX,&f.app.command),GTY_OK); check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        bool present = true;
        check_equal(gty_font_has_codepoint(f.app.font, 0x7248u, &present), GTY_OK); check_false(present);
        gty_session *shell = gty_app_active_session(&f.app);
        check_equal(gty_session_send_text(shell, vstr_from_cstr("echo \xe7\x89\x88\r")), GTY_OK);
        char text[16384]; size_t bytes; bool copied = false;
        ULONGLONG deadline = GetTickCount64() + 3000u;
        do {
            check_equal(gty_termio_copy_text(f.app.termio, text, sizeof(text), &bytes), GTY_OK);
            copied = strstr(text, "\xe7\x89\x88") != NULL;
            if (!copied) Sleep(10u);
        } while (!copied && GetTickCount64() < deadline);
        check_true(copied);
        uint64_t frame;
        check_equal(gty_render_thread_request_frame(f.app.render_thread, &frame), GTY_OK);
        check_equal(gty_render_thread_wait_presented(f.app.render_thread, frame, 3000u), GTY_OK);
        (void)SendMessageW(f.app.window, WM_TIMER, 1u, 0);
        check_equal(f.app.lifecycle.failure, GTY_OK); check_equal(f.process.control.failure, GTY_OK);
        check_equal(gty_render_thread_last_status(f.app.render_thread), GTY_OK);
        uint32_t code;
        check_equal(gty_session_poll_exit(shell, &code), GTY_TIMEOUT);
        check_equal(gty_session_send_text(shell, vstr_from_cstr("exit 23\r")), GTY_OK);
        deadline = GetTickCount64() + 3000u;
        gty_status exited;
        do { exited = gty_session_poll_exit(shell, &code); if (exited == GTY_TIMEOUT) Sleep(10u); }
        while (exited == GTY_TIMEOUT && GetTickCount64() < deadline);
        check_equal(exited, GTY_OK); check_equal(code, UINT32_C(23));
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_equal(f.process.control.phase, GTY_PROCESS_CLOSED); check_equal(f.process.control.failure, GTY_OK);
        check_null(f.process.windows); check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app));
    }
    it("requires an explicit process window quota before native resource creation") {
        f.app.config.limits.windows_max = 0u; f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_INVALID_DATA);
        check_null(f.process.components); check_null(f.process.windows);
        check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app)); check_equal(f.fonts, 0u); check_equal(f.ptys, 0u);
    }
    it("requires an explicit GPU byte limit before native resource creation") {
        f.app.config.limits.gpu_storage_bytes_max = 0u; f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_INVALID_DATA);
        check_null(f.process.components); check_null(f.process.windows);
        check_equal(f.app.config_error.kind,GTY_CONFIG_ERROR_REQUIRED);
        check_equal(f.process.gpu_budget.limit,UINT64_C(0));
        check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app));
        check_equal(f.fonts,0u); check_equal(f.ptys,0u);
    }
    it("requires an explicit process Session quota before native resource creation") {
        f.app.config.limits.sessions_max = 0u; f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_INVALID_DATA);
        check_null(f.process.components); check_null(f.process.windows);
        check_equal(f.process.sessions.used, UINT64_C(0)); check_equal(f.fonts, 0u); check_equal(f.ptys, 0u);
    }
    it("enforces a shared Session limit before tab and split creation and reuses released capacity") {
        check_equal(startup_tab_command(&f), GTY_OK); f.app.config.limits.sessions_max = 2u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_equal(f.process.sessions.used, UINT64_C(1));
        check_equal(gty_app_split(&f.app, true), GTY_OK); check_equal(f.process.sessions.used, UINT64_C(2));
        unsigned creates = f.ptys;
        check_equal(gty_app_new_tab(&f.app), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_app_split(&f.app, false), GTY_CAPACITY_EXCEEDED); check_equal(f.ptys, creates);
        bool available = true; check_equal(gty_app_can_split(&f.app, false, &available), GTY_OK); check_false(available);
        check_equal(gty_app_close_pane(&f.app), GTY_OK); check_equal(f.process.sessions.used, UINT64_C(1));
        check_equal(gty_app_new_tab(&f.app), GTY_OK); check_equal(f.process.sessions.used, UINT64_C(2));
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_equal(f.process.sessions.used, UINT64_C(0)); check_equal(f.process.sessions.limit, UINT64_C(0));
    }
    it("admits nine panes in one tab and rejects the configured tenth before child creation") {
        check_equal(startup_tab_command(&f), GTY_OK);
        f.app.config.limits.panes_per_tab_max = 9u; f.app.config.limits.gpu_storage_bytes_max = UINT64_C(1073741824); f.failure = 4u;
        f.app.rows = 30u; f.app.cols = 120u;
        f.app.config.surface.rows = 30; f.app.config.surface.cols = 120;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        for (unsigned i = 1u; i < 9u; ++i) {
            gty_render_layout layout = f.app.render_layout;
            uint32_t largest = 0u;
            for (uint32_t p = 1u; p < layout.count; ++p)
                if (layout.panes[p].cols*layout.panes[p].rows > layout.panes[largest].cols*layout.panes[largest].rows) largest = p;
            check_equal(gty_app_focus_pane(&f.app, layout.panes[largest].termio), GTY_OK);
            check_equal(gty_app_split(&f.app, layout.panes[largest].cols >= layout.panes[largest].rows*2u), GTY_OK);
        }
        check_equal(f.ptys, 9u); check_equal(gty_app_session_count(&f.app), (size_t)9u);
        check_equal(f.app.tab_set.model.count, (size_t)1u);
        check_equal(gty_app_split(&f.app, true), GTY_CAPACITY_EXCEEDED); check_equal(f.ptys, 9u);
        bool available = true; check_equal(gty_app_can_split(&f.app, true, &available), GTY_OK); check_false(available);
        check_equal(gty_app_close_pane(&f.app), GTY_OK);
        check_equal(gty_app_split(&f.app, true), GTY_OK); check_equal(f.ptys, 10u);
        check_equal(f.process.sessions.used, UINT64_C(9));
    }
    it("admits nine Sessions in one window when the explicit process quota allows them") {
        check_equal(startup_tab_command(&f), GTY_OK); f.app.config.limits.sessions_max = 9u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        for (unsigned i = 0u; i < 7u; ++i) check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(f.ptys, 9u); check_equal(gty_app_session_count(&f.app), (size_t)9u);
        check_equal(f.process.sessions.used, UINT64_C(9));
        check_equal(gty_app_split(&f.app, false), GTY_CAPACITY_EXCEEDED); check_equal(f.ptys, 9u);
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_equal(f.process.sessions.used, UINT64_C(0)); check_null(f.process.windows);
    }
    it("reserves a configured quota beyond eight and releases pending slots only at process finish") {
        f.app.config.limits.windows_max = 9u; f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_equal(f.process.window_capacity, (size_t)9u);
        gty_window_token pending[8];
        check_equal(gty_window_registry_reserve(f.process.windows, 8u, pending), GTY_OK);
        check_equal(gty_window_registry_used(f.process.windows), (size_t)9u);
        check_equal(gty_app_detach(&f.app, false), GTY_CAPACITY_EXCEEDED);
        check_equal(f.fonts, 1u); check_equal(f.renderers, 1u); check_equal(f.ptys, 1u);
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_null(f.process.windows); check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app));
        check_equal(f.process.control.phase, GTY_PROCESS_CLOSED);
    }
    it("runs the shared root bootstrap through actual Component Process and native cleanup") {
        f.failure = 4u;
        gty_bootstrap guard = {0}; int exit_code = 999;
        gty_bootstrap_backend_vtable table = gty_app_bootstrap_vtable;
        table.prepare = startup_bootstrap_prepare; table.report_error = startup_bootstrap_report;
        check_equal(gty_bootstrap_execute(&guard, &f.process.control,
            gty_bootstrap_backend_bind(&bootstrap_context, &table), &exit_code), GTY_OK);
        check_equal(exit_code, 0); check_true(guard.started); check_equal(f.bootstrap_reports, 0u);
        check_equal(f.process.control.phase, GTY_PROCESS_CLOSED); check_null(f.process.components);
        check_null(gty_app_surface_at(&f.process, 0)); check_null(f.app.window); check_null(f.app.font);
        check_null(f.app.render_thread); check_null(f.app.command.bytes.data); check_null(f.app.config_source);
        check_equal(f.closes, 1u); check_equal(f.fonts, 1u); check_equal(f.renderers, 1u); check_equal(f.ptys, 1u);
    }
    it("keeps native startup error while Component activation rolls back before root release") {
        f.failure = 1u; /* Actual font/Session/window owners, rejected renderer creation. */
        gty_bootstrap guard = {0}; int exit_code = 999;
        gty_bootstrap_backend_vtable table = gty_app_bootstrap_vtable;
        table.prepare = startup_bootstrap_prepare; table.report_error = startup_bootstrap_report;
        check_equal(gty_bootstrap_execute(&guard, &f.process.control,
            gty_bootstrap_backend_bind(&bootstrap_context, &table), &exit_code), GTY_OUT_OF_MEMORY);
        check_equal(exit_code, 1); check_equal(f.bootstrap_reports, 1u);
        check_equal(f.bootstrap_reported, GTY_OUT_OF_MEMORY); check_true(f.bootstrap_report_owned);
        check_null(f.process.components); check_null(f.app.window); check_null(f.app.font);
        check_null(f.app.render_thread); check_null(f.app.command.bytes.data); check_equal(f.closes, 1u);
    }
    it("releases partial restored startup input before reporting and skips native activation") {
        check_equal(gty_workspace_create(gty_heap_allocator(), &bootstrap_context.restore_owner), GTY_OK);
        f.process.restore = bootstrap_context.restore_owner; f.bootstrap_prepare_error = GTY_IO_ERROR;
        gty_bootstrap guard = {0}; int exit_code = 999;
        gty_bootstrap_backend_vtable table = gty_app_bootstrap_vtable;
        table.prepare = startup_bootstrap_prepare; table.report_error = startup_bootstrap_report;
        check_equal(gty_bootstrap_execute(&guard, &f.process.control,
            gty_bootstrap_backend_bind(&bootstrap_context, &table), &exit_code), GTY_IO_ERROR);
        check_equal(exit_code, 1); check_equal(f.bootstrap_reports, 1u); check_true(f.bootstrap_report_owned);
        check_null(bootstrap_context.restore_owner); check_null(f.process.restore); check_null(f.process.components);
        check_null(f.app.command.bytes.data); check_equal(f.fonts, 0u); check_equal(f.renderers, 0u); check_equal(f.ptys, 0u);
    }
    for (unsigned reverse = 0u; reverse < 2u; ++reverse) {
    it("preselects exact FON faces from actual GUI-loader DPI requests reverse=%u",reverse) {
        check_equal(gty_app_process_prepare(&f.process), GTY_OK);
        sized_font_blob = test_fon_font(true,reverse != 0u ? TEST_FON_REVERSED_SIZES : TEST_FON_SAME_WEIGHT_SIZES); check_not_null(sized_font_blob);
        unsigned length; const char *bytes = hb_blob_get_data(sized_font_blob,&length);
        int n = fmt(sized_font_path,sizeof(sized_font_path),CLEARTTY_TEST_DUMP_DIR "/app-sized-{}-{}.fon",GetCurrentProcessId(),GetTickCount64());
        check_true(n > 0 && (size_t)n < sizeof(sized_font_path));
        cmeta_fs_buf_t font_bytes = cmeta_fs_buf_init((char *)bytes,length);
        check_equal(cmeta_fs_write_file(sized_font_path,&font_bytes),0); sized_font_created = true;
        gty_config settings = f.app.config; settings.font.file = vstr_from_cstr(sized_font_path); settings.font.family = (vstr){0};
        settings.font.size_pt = 12.f; settings.font.weight = 400; f.failure = 4u; f.app.services = factories;
        for (unsigned step = 0u; step < 2u; ++step) {
            uint32_t pixels = step == 0u ? 16u : 20u;
            check_equal(gty_app_load_font(&f.app,&settings,NULL,step == 0u ? 96u : 120u,&candidate_font),GTY_OK);
            check_not_null(candidate_font); check_equal(f.observed_pixels,pixels);
            check_equal(f.observed_face,reverse != 0u ? 1u-step : step);
            gty_font_metrics metrics; check_equal(gty_font_get_metrics(candidate_font,&metrics),GTY_OK); check_equal(metrics.cell_height,pixels);
            if (step == 0u) { gty_font_destroy(candidate_font); candidate_font = NULL; }
        }
        f.app.font = candidate_font; candidate_font = NULL; f.app.config = settings;
        gty_font *identity = f.app.font; const RECT suggested = {0,0,640,480};
        check_equal(gty_app_dpi_changed(&f.app,108u,&suggested),GTY_INVALID_DATA);
        check_true(f.app.font == identity); check_equal(f.fonts,2u);
        gty_font_metrics retained; check_equal(gty_font_get_metrics(f.app.font,&retained),GTY_OK); check_equal(retained.cell_height,20u);
    }
    }
    it("loads every configured coverage face at startup and on a new DPI") {
        check_equal(startup_tab_command(&f),GTY_OK); f.failure = 4u;
        f.app.config.font.fallback_families = vstr_from_cstr("SimSun");
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        bool present; check_equal(gty_font_has_codepoint(f.app.font,0x4e2du,&present),GTY_OK); check_true(present);
        check_equal(gty_font_has_codepoint(f.app.font,0xf002u,&present),GTY_OK); check_true(present);
        check_equal(gty_app_load_font(&f.app,&f.app.config,f.app.config_source,120u,&candidate_font),GTY_OK);
        check_equal(gty_font_has_codepoint(candidate_font,0x4e2du,&present),GTY_OK); check_true(present);
        check_equal(gty_font_has_codepoint(candidate_font,0xf002u,&present),GTY_OK); check_true(present);
    }
    it("rejects an unavailable configured coverage family before surface and child creation") {
        f.failure = 4u;
        f.app.config.font.fallback_families = vstr_from_cstr("ClearTTY nonexistent family 7");
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_INVALID_DATA);
        check_equal(f.fonts,0u); check_equal(f.renderers,0u); check_equal(f.ptys,0u);
        check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app));
    }
    for (unsigned system = 0u; system < 2u; ++system) {
    it("loads the complete weighted chain at synthetic DPI for system=%u", system) {
        check_equal(gty_app_process_prepare(&f.process), GTY_OK);
        uint64_t before_font = gty_app_cpu_bytes(&f.process);
        gty_config weighted = f.app.config;
        weighted.font.weight = 700;
        f.failure = 4u;
        f.app.services = factories;
        if (system != 0u) {
            weighted.font.file = (vstr){0}; weighted.font.family = vstr_from_cstr("Consolas");
        } else weighted.font.file = vstr_from_cstr(CLEARTTY_BOLD_FONT_PATH);
        check_equal(gty_app_load_font(&f.app, &weighted, f.app.config_source, 144u, &candidate_font), GTY_OK);
        check_not_null(candidate_font);
        check_greater(gty_app_cpu_bytes(&f.process), before_font);
        gty_font_destroy(candidate_font); candidate_font = NULL;
        check_equal(gty_app_cpu_bytes(&f.process), before_font);
    }
    }

    }
    group("shell integration:") {
    it("routes OSC133 palette actions through the real Session and ConPTY output") {
        tstr command = tstr_format("\"{}\" --semantic-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"semantic-ready"),GTY_OK);
        bool handled = false; vstr empty = {0}; char output[256]; size_t length;
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_SELECT_PREVIOUS_OUTPUT,empty,&handled),GTY_OK); check_true(handled);
        check_equal(gty_session_copy_for_clipboard(gty_app_active_session(&f.app),output,sizeof(output),&length),GTY_OK);
        check_equal(output,"out-three");
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_SELECT_PREVIOUS_OUTPUT,empty,&handled),GTY_OK);
        check_equal(gty_session_copy_for_clipboard(gty_app_active_session(&f.app),output,sizeof(output),&length),GTY_OK);
        check_equal(output,"out-two");
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_SELECT_NEXT_OUTPUT,empty,&handled),GTY_OK);
        check_equal(gty_session_copy_for_clipboard(gty_app_active_session(&f.app),output,sizeof(output),&length),GTY_OK);
        check_equal(output,"out-three");
        check_equal(gty_session_scroll_view(gty_app_active_session(&f.app),INT64_MIN),GTY_OK);
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_PREVIOUS_PROMPT,empty,&handled),GTY_OK);
        gty_history_info history;
        check_equal(gty_session_history_info(gty_app_active_session(&f.app),&history),GTY_OK); check_greater(history.view_offset,0u);
        uint32_t previous = history.view_offset;
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_NEXT_PROMPT,empty,&handled),GTY_OK);
        check_equal(gty_session_history_info(gty_app_active_session(&f.app),&history),GTY_OK); check_less(history.view_offset,previous);
        uint64_t available;
        check_equal(gty_app_palette_available(&f.app,&available),GTY_OK);
        check_true((available & gty_action_mask(GTY_ACTION_PREVIOUS_PROMPT)) != 0u);
        check_equal(gty_session_enqueue_input(gty_app_active_session(&f.app),vstr_from_cstr("z")),GTY_OK);
    }
    it("rejects tab and split creation before a child starts when directory snapshot fails") {
        check_equal(startup_tab_command(&f),GTY_OK);
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        f.directory_error = GTY_IO_ERROR;
        unsigned children = f.ptys; uint64_t sessions = f.process.sessions.used;
        check_equal(gty_app_new_tab(&f.app),GTY_IO_ERROR);
        check_equal(gty_app_split(&f.app,true),GTY_IO_ERROR);
        check_equal(f.ptys,children); check_equal(f.process.sessions.used,sessions);
        check_equal(f.app.tab_set.model.count,(size_t)1u);
        check_equal(gty_app_tab_pane_count(&f.app.tab_set.items[0]),(size_t)1u);
    }
    for (unsigned remote = 0u; remote < 2u; ++remote) {
    it("inherits only a local OSC7 report for real tab and split launches remote=%u",remote) {
        f.inspect_directory = true;
        f.failure = 4u; f.app.cols = 80u; f.app.rows = 12u;
        f.app.config.surface.cols = 80; f.app.config.surface.rows = 12;
        tstr command = tstr_format("\"{}\" --directory-report {}",CLEARTTY_PTY_CHILD_PATH,
            remote != 0u ? "file://elsewhere.invalid/C:/Windows" : "file:///C:/Windows");
        check_not_null(command); gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK);
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"directory-ready"),GTY_OK);
        gty_shell_directory report;
        check_equal(gty_session_directory(gty_app_active_session(&f.app),&report),GTY_OK);
        check_equal(report.path,"/C:/Windows");
        vstr original_directory;
        check_equal(gty_session_launch_directory(gty_app_active_session(&f.app),&original_directory),GTY_OK);
        check_equal(gty_app_new_tab(&f.app),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"directory-ready"),GTY_OK);
        if (remote != 0u) check_true(vstr_eq(vstr_from_cstr(f.observed_directory),original_directory));
        else check_equal(f.observed_directory,"C:\\Windows");
        if (remote == 0u) {
            char output[2048]; size_t length;
            check_equal(gty_termio_copy_for_clipboard(f.app.termio,output,sizeof(output),&length),GTY_OK);
            check_not_null(strstr(output,"cleartty-directory:C:\\Windows"));
            check_equal(gty_app_split(&f.app,true),GTY_OK);
            check_equal(sync_output_wait_title(f.app.termio,"directory-ready"),GTY_OK);
            check_equal(f.observed_directory,"C:\\Windows");
            check_equal(gty_termio_copy_for_clipboard(f.app.termio,output,sizeof(output),&length),GTY_OK);
            check_not_null(strstr(output,"cleartty-directory:C:\\Windows"));
            check_equal(f.ptys,3u);
        }
    }
    }
    }
    group("regex Session integration:") {
    it("captures real ConPTY Chinese groups through the original Session facet and transfers independent storage") {
        tstr command = tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        f.app.config.surface.resize_wait_ms = 1000; /* Explicit two-child layout workload deadline. */
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        gty_session *session = gty_app_active_session(&f.app);
        const uint32_t pattern[] = {'A','(',0x4e2du,')','B'};
        const gty_regex_snapshot_limits limits = {8u,65536u,4096u,1024u*1024u};
        check_equal(gty_session_regex_capture(session,pattern,5u,limits,&regex_list),GTY_OK);
        check_greater(regex_list.namespace_id,UINT64_C(0)); check_equal(gty_regex_snapshot_count(regex_list.snapshot),(size_t)1u);
        const gty_regex_target *target;
        check_equal(gty_regex_snapshot_at(regex_list.snapshot,0u,&target),GTY_OK);
        check_true(vstr_eq(target->text[1],vstr_from_cstr("\xe4\xb8\xad")));
        check_equal(gty_session_regex_take(&regex_list,session,0u,&regex_opening),GTY_OK);
        check_not_null(regex_opening.snapshot); check_null(regex_list.snapshot);
        check_equal(regex_opening.match.captures[1].first.col,1u); check_equal(regex_opening.match.captures[1].last.col,2u);
        check_equal(gty_app_new_tab(&f.app),GTY_OK);
        check_equal(gty_app_select_tab(&f.app,0u),GTY_OK);
        check_equal(gty_app_close_tab(&f.app),GTY_OK);
        check_equal(gty_regex_snapshot_at(regex_opening.snapshot,0u,&target),GTY_OK);
        check_true(vstr_eq(target->text[1],vstr_from_cstr("\xe4\xb8\xad")));
    }
    it("rejects overwritten and inactive-bank targets while retaining an unaffected real child match") {
        tstr command = tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        gty_session *session = gty_app_active_session(&f.app);
        const uint32_t pattern[] = {'(','w','o','r','d',')'};
        const gty_regex_snapshot_limits limits = {8u,65536u,4096u,1024u*1024u};
        check_equal(gty_session_regex_capture(session,pattern,6u,limits,&regex_list),GTY_OK);
        check_equal(gty_regex_snapshot_count(regex_list.snapshot),(size_t)2u);
        check_equal(gty_session_enqueue_input(session,vstr_from_cstr("o")),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-overwritten"),GTY_OK);
        check_equal(gty_session_regex_take(&regex_list,session,0u,&regex_opening),GTY_OK); check_null(regex_opening.snapshot);
        check_equal(gty_session_enqueue_input(session,vstr_from_cstr("a")),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-alternate"),GTY_OK);
        check_equal(gty_session_regex_take(&regex_list,session,1u,&regex_opening),GTY_OK); check_null(regex_opening.snapshot);
        check_equal(gty_session_enqueue_input(session,vstr_from_cstr("m")),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-primary"),GTY_OK);
        check_equal(gty_session_regex_take(&regex_list,session,1u,&regex_opening),GTY_OK); check_not_null(regex_opening.snapshot);
    }
    it("expires pre-resize namespaces even at identical dimensions and rejects another active Session") {
        tstr command = tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        gty_session *session = gty_app_active_session(&f.app);
        const uint32_t pattern[] = {'w','o','r','d'};
        const gty_regex_snapshot_limits limits = {8u,65536u,4096u,1024u*1024u};
        check_equal(gty_session_regex_capture(session,pattern,4u,limits,&regex_list),GTY_OK);
        uint32_t rows, cols; check_equal(gty_session_dimensions(session,&rows,&cols),GTY_OK);
        check_equal(gty_termio_resize(gty_session_io(session),(uint16_t)cols,(uint16_t)rows),GTY_OK);
        check_equal(gty_session_regex_take(&regex_list,session,0u,&regex_opening),GTY_OK); check_null(regex_opening.snapshot);
        gty_session_regex_reset(&regex_list);
        check_equal(gty_session_regex_capture(session,pattern,4u,limits,&regex_list),GTY_OK);
        check_equal(gty_app_new_tab(&f.app),GTY_OK);
        check_equal(gty_session_regex_take(&regex_list,gty_app_active_session(&f.app),0u,&regex_opening),GTY_INVALID_STATE);
        check_null(regex_opening.snapshot); check_not_null(regex_list.snapshot);
        check_equal(gty_session_regex_take(&regex_list,session,0u,&regex_opening),GTY_OK); check_not_null(regex_opening.snapshot);
    }
    }

    group("browse integration:") {
    it("isolates translated keys, Kitty releases, text, paste and IME from a real child until explicit exit") {
        tstr command = tstr_format("\"{}\" --browse-keyboard",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        check_true(GetKeyboardState(saved_keyboard) != 0); keyboard_saved = true;
        BYTE state[256] = {0}; state[VK_CONTROL] = state[VK_SHIFT] = 0x80u;
        f.app.input.high_surrogate = 0xd83du;
        check_true(SetKeyboardState(state) != 0);
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,VK_SPACE,(LPARAM)(1u|(0x39u<<16u))) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        gty_browse_request request = {.operation=GTY_BROWSE_GET}; gty_browse_state browse;
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_true(browse.cursor.active);
        check_equal(f.app.input.high_surrogate,(uint16_t)0u);
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,VK_SPACE,(LPARAM)(UINT32_C(0x40000001)|(0x39u<<16u))) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_true(browse.cursor.active);
        memset(state,0,sizeof(state)); check_true(SetKeyboardState(state) != 0);
        check_true(PostMessageW(f.app.window,WM_KEYUP,VK_SPACE,(LPARAM)(UINT32_C(0xc0000001)|(0x39u<<16u))) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        request.operation = GTY_BROWSE_SEEK; request.point = (gty_text_point){0u,1u};
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK);
        f.app.input.host.copy = startup_vi_copy; /* Explicit native clipboard boundary; no OS clipboard claim. */
        check_equal(startup_vi_chars(&f.app,"vlly"),GTY_OK);
        check_equal(vi_clipboard.calls,(size_t)1u); check_equal(vi_clipboard.text,"ord");
        request.operation = GTY_BROWSE_GET;
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_false(browse.selecting);
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,'J',(LPARAM)(1u|(0x24u<<16u))) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_equal(browse.cursor.point.row,1u);
        bool handled = false; vstr empty = {0};
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_PASTE,empty,&handled),GTY_OK); check_true(handled);
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_TEXT,vstr_from_cstr("bad"),&handled),GTY_OK);
        check_equal(gty_app_commit(&f.app,vstr_from_cstr("bad")),GTY_OK);
        (void)SendMessageW(f.app.window,WM_IME_STARTCOMPOSITION,0u,0);
        (void)SendMessageW(f.app.window,WM_IME_COMPOSITION,0u,GCS_RESULTSTR);
        (void)SendMessageW(f.app.window,WM_IME_CHAR,'z',0);
        (void)SendMessageW(f.app.window,WM_CHAR,0xd83du,0);
        (void)SendMessageW(f.app.window,WM_CHAR,0xde00u,0);
        (void)SendMessageW(f.app.window,WM_MOUSEMOVE,0u,MAKELPARAM(1,1));
        check_equal(SendMessageW(f.app.window,WM_UNICHAR,UNICODE_NOCHAR,0),(LRESULT)TRUE);
        check_false(f.app.input.composing); check_equal(f.app.input.high_surrogate,(uint16_t)0u);
        check_equal(f.app.lifecycle.failure,GTY_OK);
        check_true(PostMessageW(f.app.window,WM_CHAR,'a',1) != 0);
        check_true(PostMessageW(f.app.window,WM_DEADCHAR,'^',1) != 0);
        check_equal(startup_vi_chars(&f.app,"q"),GTY_OK); /* Drops the queued old-mode character. */
        check_false(f.app.keyboard.dead);
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,'J',(LPARAM)(UINT32_C(0x40000001)|(0x24u<<16u))) != 0);
        check_true(PostMessageW(f.app.window,WM_KEYUP,'J',(LPARAM)(UINT32_C(0xc0000001)|(0x24u<<16u))) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_false(browse.cursor.active);
        check_equal(gty_session_enqueue_input(gty_app_active_session(&f.app),vstr_from_cstr("z")),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-keyboard-clean"),GTY_OK);
        check_equal(gty_app_commit(&f.app,vstr_from_cstr("X")),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-keyboard-done"),GTY_OK);
    }
    it("keeps count and stroke ownership from replaying into another real Session") {
        tstr command = tstr_format("\"{}\" --browse-keyboard",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        check_true(GetKeyboardState(saved_keyboard) != 0); keyboard_saved = true;
        BYTE state[256] = {0}; check_true(SetKeyboardState(state) != 0);
        gty_session *first = gty_app_active_session(&f.app); bool handled; vstr empty = {0};
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_TOGGLE_VI,empty,&handled),GTY_OK);
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,'J',(LPARAM)(1u|(0x24u<<16u))) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_equal(startup_vi_chars(&f.app,"2"),GTY_OK); check_equal(f.app.vi.count,2u);
        check_true(PostMessageW(f.app.window,WM_CHAR,'a',1) != 0);
        /* A configured management action commits before the stale text, just as
         * a native context switch can occur before queued character delivery. */
        check_equal(gty_app_new_tab(&f.app),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        gty_session *second = gty_app_active_session(&f.app); check_true(first != second);
        check_equal(f.app.vi.count,0u);
        check_true(PostMessageW(f.app.window,WM_KEYUP,'J',(LPARAM)(UINT32_C(0xc0000001)|(0x24u<<16u))) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_equal(gty_session_enqueue_input(first,vstr_from_cstr("z")),GTY_OK);
        check_equal(gty_session_enqueue_input(second,vstr_from_cstr("z")),GTY_OK);
        check_equal(sync_output_wait_title(gty_session_io(first),"browse-keyboard-clean"),GTY_OK);
        check_equal(sync_output_wait_title(gty_session_io(second),"browse-keyboard-clean"),GTY_OK);
        gty_browse_request request = {.operation=GTY_BROWSE_GET}; gty_browse_state browse;
        check_equal(gty_session_browse(first,&request,&browse),GTY_OK); check_true(browse.cursor.active);
        check_equal(gty_session_browse(second,&request,&browse),GTY_OK); check_false(browse.cursor.active);
    }
    it("routes counted movement, all visual units and Escape through the actual native key owner") {
        tstr command = tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        check_true(GetKeyboardState(saved_keyboard) != 0); keyboard_saved = true;
        BYTE state[256] = {0}; check_true(SetKeyboardState(state) != 0);
        bool handled; vstr empty = {0};
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_TOGGLE_VI,empty,&handled),GTY_OK);
        check_equal(startup_vi_chars(&f.app,"gg3l"),GTY_OK);
        gty_browse_request request = {.operation=GTY_BROWSE_GET}; gty_browse_state browse;
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_equal(browse.cursor.point.col,3u);
        check_equal(startup_vi_chars(&f.app,"0v"),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_true(browse.selecting); check_equal(browse.unit,GTY_SELECT_CHARACTER);
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,VK_ESCAPE,1) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_true(browse.cursor.active); check_false(browse.selecting);
        check_equal(startup_vi_chars(&f.app,"V"),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_equal(browse.unit,GTY_SELECT_LINE);
        state[VK_CONTROL] = 0x80u; check_true(SetKeyboardState(state) != 0);
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,'V',1) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_equal(browse.unit,GTY_SELECT_RECTANGLE);
        memset(state,0,sizeof(state)); check_true(SetKeyboardState(state) != 0);
        check_equal(startup_vi_chars(&f.app,"iw"),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_equal(browse.unit,GTY_SELECT_WORD);
        f.app.input.host.copy = startup_vi_copy;
        check_equal(startup_vi_chars(&f.app,"y"),GTY_OK); check_equal(vi_clipboard.text,"word");
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,VK_ESCAPE,1) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_false(browse.cursor.active);
    }
    it("propagates native composition cancellation failure without entering mode or keeping its reentrant fence") {
        tstr command = tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        f.detached_ime = ImmAssociateContext(f.app.window,NULL); f.app.input.composing = true;
        bool handled = false; vstr empty = {0};
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_TOGGLE_VI,empty,&handled),GTY_DEPENDENCY_ERROR); check_false(handled);
        check_false(f.app.vi_transition);
        gty_browse_request request = {.operation=GTY_BROWSE_GET}; gty_browse_state browse;
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_false(browse.cursor.active);
        f.app.input.composing = false; /* Restore only the authored fault before teardown. */
    }
    it("uses the native Find owner for slash direction and n N without requiring the dialog to stay open") {
        tstr command = tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        bool handled; vstr empty = {0};
        check_equal(gty_input_action(&f.app.input,GTY_ACTION_TOGGLE_VI,empty,&handled),GTY_OK);
        check_equal(startup_vi_chars(&f.app,"gg/"),GTY_OK); check_not_null(f.app.find_dialog);
        check_true((f.app.find.Flags&FR_DOWN) != 0u);
        const wchar_t query[] = L"word";
        memcpy(f.app.find_text,query,sizeof(query)); f.app.find.Flags |= FR_FINDNEXT;
        (void)SendMessageW(f.app.window,f.app.find_message,0u,(LPARAM)&f.app.find);
        check_equal(f.app.lifecycle.failure,GTY_OK);
        (void)SendMessageW(f.app.find_dialog,WM_CLOSE,0u,0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK); check_null(f.app.find_dialog);
        gty_browse_request request = {.operation=GTY_BROWSE_GET}; gty_browse_state browse;
        check_equal(startup_vi_chars(&f.app,"n"),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_equal(browse.cursor.point.row,3u);
        check_equal(startup_vi_chars(&f.app,"N"),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&browse),GTY_OK); check_equal(browse.cursor.point.row,0u);
        check_equal(startup_vi_chars(&f.app,"?"),GTY_OK); check_not_null(f.app.find_dialog);
        check_equal(f.app.find.Flags&FR_DOWN,(DWORD)0u);
        (void)SendMessageW(f.app.find_dialog,WM_CLOSE,0u,0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_equal(startup_vi_chars(&f.app,"q"),GTY_OK);
    }
    it("copies whole Chinese text and navigates search through the real Session and ConPTY") {
        tstr command = tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        gty_session *session = gty_app_active_session(&f.app);
        gty_browse_request request = {.operation=GTY_BROWSE_ENTER}; gty_browse_state state;
        check_equal(gty_session_browse(session,&request,&state),GTY_OK); check_true(state.cursor.active);
        gty_search_match match;
        check_equal(gty_termio_find(f.app.termio,vstr_from_cstr("\xe4\xb8\xad"),false,true,&match),GTY_OK); check_true(match.found);
        request.operation = GTY_BROWSE_SELECT; request.unit = GTY_SELECT_CHARACTER;
        check_equal(gty_session_browse(session,&request,&state),GTY_OK); check_true(state.selecting);
        char output[256]; size_t length;
        check_equal(gty_session_copy_for_clipboard(session,output,sizeof(output),&length),GTY_OK); check_equal(output,"\xe4\xb8\xad");
        request.operation = GTY_BROWSE_MOVE; request.motion = GTY_TEXT_LEFT; request.count = 1u;
        check_equal(gty_session_browse(session,&request,&state),GTY_OK);
        check_equal(gty_session_copy_for_clipboard(session,output,sizeof(output),&length),GTY_OK); check_equal(output,"A\xe4\xb8\xad");
        request.operation = GTY_BROWSE_SEEK; request.point = (gty_text_point){0u,0u};
        check_equal(gty_session_browse(session,&request,&state),GTY_OK);
        check_equal(gty_termio_find(f.app.termio,vstr_from_cstr("word"),false,true,&match),GTY_OK); check_true(match.found);
        uint32_t first = match.row;
        check_equal(gty_termio_find(f.app.termio,vstr_from_cstr("word"),false,false,&match),GTY_OK); check_true(match.found); check_greater(match.row,first);
        request.operation = GTY_BROWSE_GET;
        check_equal(gty_session_browse(session,&request,&state),GTY_OK); check_false(state.selecting); check_equal(state.cursor.point.row,match.row);
        check_equal(gty_session_copy_for_clipboard(session,output,sizeof(output),&length),GTY_OK); check_equal(output,"word");
        request.operation = GTY_BROWSE_LEAVE;
        check_equal(gty_session_browse(session,&request,&state),GTY_OK); check_false(state.cursor.active);
    }
    it("cancels changed selections but retains mode across real output and screen-bank transitions") {
        tstr command = tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        gty_session *session = gty_app_active_session(&f.app);
        gty_browse_request request = {.operation=GTY_BROWSE_ENTER}; gty_browse_state state;
        check_equal(gty_session_browse(session,&request,&state),GTY_OK);
        request.operation = GTY_BROWSE_SEEK; request.point = (gty_text_point){0u,0u};
        check_equal(gty_session_browse(session,&request,&state),GTY_OK);
        request.operation = GTY_BROWSE_SELECT; request.unit = GTY_SELECT_WORD;
        check_equal(gty_session_browse(session,&request,&state),GTY_OK); check_true(state.selecting);
        check_equal(gty_session_enqueue_input(session,vstr_from_cstr("o")),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-overwritten"),GTY_OK);
        request.operation = GTY_BROWSE_GET;
        check_equal(gty_session_browse(session,&request,&state),GTY_OK); check_true(state.cursor.active); check_false(state.selecting);
        const char *commands[] = {"a","m","r"};
        const char *titles[] = {"browse-alternate","browse-primary","browse-reset"};
        for (size_t i = 0u; i < 3u; ++i) {
            request.operation = GTY_BROWSE_SELECT; request.unit = GTY_SELECT_CHARACTER;
            check_equal(gty_session_browse(session,&request,&state),GTY_OK);
            check_equal(gty_session_enqueue_input(session,vstr_from_cstr(commands[i])),GTY_OK);
            check_equal(sync_output_wait_title(f.app.termio,titles[i]),GTY_OK);
            request.operation = GTY_BROWSE_GET;
            check_equal(gty_session_browse(session,&request,&state),GTY_OK); check_true(state.cursor.active); check_false(state.selecting);
        }
    }
    it("queries the original per-Session mode when switching actual native tabs") {
        tstr command = tstr_format("\"{}\" --browse-session",CLEARTTY_PTY_CHILD_PATH); check_not_null(command);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),command,INT_MAX,&f.app.command),GTY_OK); f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        gty_session *first = gty_app_active_session(&f.app);
        gty_browse_request request = {.operation=GTY_BROWSE_ENTER}; gty_browse_state state;
        check_equal(gty_session_browse(first,&request,&state),GTY_OK);
        request.operation = GTY_BROWSE_SEEK; request.point = (gty_text_point){0u,1u};
        check_equal(gty_session_browse(first,&request,&state),GTY_OK);
        check_equal(gty_app_new_tab(&f.app),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"browse-ready"),GTY_OK);
        gty_session *second = gty_app_active_session(&f.app); check_true(first != second);
        request.operation = GTY_BROWSE_GET;
        check_equal(gty_session_browse(second,&request,&state),GTY_OK); check_false(state.cursor.active);
        check_equal(gty_app_select_tab(&f.app,0u),GTY_OK); check_true(gty_app_active_session(&f.app) == first);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&state),GTY_OK); check_true(state.cursor.active); check_equal(state.cursor.point.col,1u);
        check_equal(gty_app_select_tab(&f.app,1u),GTY_OK);
        check_equal(gty_session_browse(gty_app_active_session(&f.app),&request,&state),GTY_OK); check_false(state.cursor.active);
    }
    }
    group("keyboard integration:") {
    it("keyboard protocol: sends native repeat release and UTF-16 IME commits to a real child once") {
        char command[1024];
        int length = fmt(command,sizeof(command),"\"{}\" --keyboard-window",CLEARTTY_PTY_CHILD_PATH);
        check_true(length > 0 && (size_t)length < sizeof(command));
        tstr selected = tstr_from_v(vstr_from_cstr(command)); check_not_null(selected);
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),selected,INT_MAX,&f.app.command),GTY_OK);
        f.failure = 4u;
        check_equal(gty_app_setup_input(&f.app,NULL),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"keyboard-ready"),GTY_OK);
        check_true(GetKeyboardState(saved_keyboard) != 0); keyboard_saved = true;
        BYTE state[256] = {0}; state[VK_SHIFT] = state[VK_LSHIFT] = 0x80u;
        check_true(SetKeyboardState(state) != 0);
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,'A',(LPARAM)(2u|(30u<<16u))) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        check_true(PostMessageW(f.app.window,WM_KEYUP,'A',(LPARAM)(UINT32_C(0xc0000001)|(30u<<16u))) != 0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        memset(state,0,sizeof(state)); check_true(SetKeyboardState(state) != 0);
        (void)SendMessageW(f.app.window,WM_CHAR,0x4e2du,0);
        (void)SendMessageW(f.app.window,WM_CHAR,0xd83du,0);
        (void)SendMessageW(f.app.window,WM_CHAR,0xde00u,0);
        check_equal(f.app.input.high_surrogate,(uint16_t)0u);
        check_equal(gty_app_commit(&f.app,vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80")),GTY_OK);
        check_true(f.app.input.host.context == &f.app);
        check_true(f.app.input.host.text == gty_app_text);
        check_equal(sync_output_wait_title(f.app.termio,"keyboard-events"),GTY_OK);
        check_equal(gty_session_enqueue_input(gty_app_active_session(&f.app),vstr_from_cstr("g")),GTY_OK);
        check_equal(sync_output_wait_title(f.app.termio,"keyboard-reset"),GTY_OK);
        check_equal(gty_session_enqueue_input(gty_app_active_session(&f.app),vstr_from_cstr("z")),GTY_OK);
        check_equal(gty_termio_last_status(f.app.termio),GTY_OK);
        check_equal(f.app.lifecycle.failure,GTY_OK);
    }
    it("keyboard context: preserves queued composition commits and following text in order") {
        f.failure=4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_true(KillTimer(f.app.window,1u)!=0);
        check_true(CreateCaret(f.app.window,NULL,1,1)!=0);
        static startup_composition_probe probe;
        probe=(startup_composition_probe){0};
        const gty_input_host input_host={.context=&probe,.text=startup_composition_text,
            .copy=startup_keyboard_noop,.paste=startup_keyboard_noop};
        check_equal(gty_input_init(&f.app.input,input_host,NULL,0u),GTY_OK);
        check_true(GetKeyboardState(saved_keyboard)!=0); keyboard_saved=true;
        BYTE state[256]={0}; check_true(SetKeyboardState(state)!=0);
        f.app.input.high_surrogate=0xd800u; f.app.input.prefix_pending=true;
        f.app.keyboard.slots[30]=(gty_win32_key_slot){.key='a',.active=true};
        /* Queue the whole transaction before dispatching START. No between-event
         * drain or sent-message ordering can conceal a queue purge. */
        check_true(PostMessageW(f.app.window,WM_IME_STARTCOMPOSITION,0u,0)!=0);
        check_true(PostMessageW(f.app.window,WM_KEYDOWN,VK_LEFT,0)!=0);
        check_true(PostMessageW(f.app.window,WM_IME_CHAR,0x4e2du,0)!=0);
        check_true(PostMessageW(f.app.window,WM_IME_CHAR,0xd83du,0)!=0);
        check_true(PostMessageW(f.app.window,WM_IME_CHAR,0xde00u,0)!=0);
        check_true(PostMessageW(f.app.window,WM_IME_ENDCOMPOSITION,0u,0)!=0);
        check_true(PostMessageW(f.app.window,WM_CHAR,'x',0)!=0);
        check_true(PostMessageW(f.app.window,WM_CHAR,'\r',0)!=0);
        check_equal(startup_keyboard_drain(&f.process),GTY_OK);
        static const char expected[]="\xe4\xb8\xad\xf0\x9f\x98\x80x\r";
        check_equal(probe.length,sizeof(expected)-1u);
        check_equal(probe.bytes,expected,sizeof(expected)-1u);
        check_equal(probe.calls,(size_t)4u);
        check_false(f.app.input.composing); check_false(f.app.input.prefix_pending);
        check_equal(f.app.input.high_surrogate,(uint16_t)0u);
        check_false(f.app.keyboard.slots[30].active);
        check_equal(f.app.lifecycle.failure,GTY_OK);
        check_true(DestroyCaret()!=0);
    }
    it("keyboard context: cancels key and surrogate correlations on native context loss") {
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_true(CreateCaret(f.app.window,NULL,1,1) != 0);
        const UINT messages[] = {WM_CANCELMODE,WM_INPUTLANGCHANGE,WM_ENTERMENULOOP,
            WM_ENTERSIZEMOVE,WM_ACTIVATEAPP,WM_IME_STARTCOMPOSITION};
        for (size_t i = 0u; i < sizeof(messages)/sizeof(*messages); ++i) {
            f.app.keyboard.slots[30] = (gty_win32_key_slot){.key = 'a',.active = true};
            f.app.keyboard_session = gty_session_identity(gty_app_active_session(&f.app));
            f.app.input.high_surrogate = 0xd800u; f.app.input.prefix_pending = true;
            (void)SendMessageW(f.app.window,messages[i],0u,0);
            check_equal(f.app.lifecycle.failure,GTY_OK);
            check_false(f.app.keyboard.slots[30].active);
            check_equal(f.app.keyboard_session.id,UINT64_C(0));
            check_equal(f.app.input.high_surrogate,(uint16_t)0u);
            check_false(f.app.input.prefix_pending);
        }
        (void)SendMessageW(f.app.window,WM_IME_ENDCOMPOSITION,0u,0);
        check_false(f.app.input.composing);
        check_true(DestroyCaret() != 0);
    }
    it("keyboard prefix: consumes both strokes before TranslateMessage and ignores held-prefix repeats") {
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        keyboard_probe = (startup_keyboard_probe){0};
        const gty_input_host input_host = {.context = &keyboard_probe, .text = startup_keyboard_text,
            .copy = startup_keyboard_noop, .paste = startup_keyboard_noop, .new_tab = startup_keyboard_tab};
        check_equal(gty_input_init(&f.app.input, input_host, NULL, 0u), GTY_OK);
        check_equal(gty_input_parse_keys(vstr_from_cstr("Ctrl+B=prefix\nPrefix+C=new_tab\n"
            "Prefix+Ctrl+B=send_prefix"), &f.app.input.keys), GTY_OK);
        check_true(GetKeyboardState(saved_keyboard) != 0); keyboard_saved = true;
        BYTE state[256] = {0}; state[VK_CONTROL] = 0x80u;
        check_true(SetKeyboardState(state) != 0);
        check_true(PostMessageW(f.app.window, WM_KEYDOWN, 'B', 1) != 0);
        check_equal(startup_keyboard_drain(&f.process), GTY_OK);
        check_true(f.app.input.prefix_pending); check_equal(keyboard_probe.texts, (size_t)0u);
        check_true(PostMessageW(f.app.window, WM_KEYDOWN, 'B', (LPARAM)1u << 30u) != 0);
        check_equal(startup_keyboard_drain(&f.process), GTY_OK);
        check_true(f.app.input.prefix_pending); check_equal(keyboard_probe.texts, (size_t)0u);
        state[VK_CONTROL] = 0u; check_true(SetKeyboardState(state) != 0);
        check_true(PostMessageW(f.app.window, WM_KEYDOWN, 'C', 1) != 0);
        check_equal(startup_keyboard_drain(&f.process), GTY_OK);
        check_equal(keyboard_probe.tabs, (size_t)1u); check_false(f.app.input.prefix_pending);
        check_equal(keyboard_probe.texts, (size_t)0u);
        check_true(PostMessageW(f.app.window, WM_KEYDOWN, 'C', (LPARAM)1u << 30u) != 0);
        check_equal(startup_keyboard_drain(&f.process), GTY_OK);
        check_equal(keyboard_probe.tabs, (size_t)1u); check_equal(keyboard_probe.texts, (size_t)0u);
        check_true(PostMessageW(f.app.window, WM_KEYUP, 'C', (LPARAM)0xc0000001u) != 0);
        check_equal(startup_keyboard_drain(&f.process), GTY_OK);
        check_equal(f.app.prefix_held_keys['C' / 32u] & (UINT32_C(1) << ('C' % 32u)), UINT32_C(0));
        check_equal(keyboard_probe.texts, (size_t)0u);
        state[VK_CONTROL] = 0x80u; check_true(SetKeyboardState(state) != 0);
        for (unsigned i = 0u; i < 2u; ++i) {
            check_true(PostMessageW(f.app.window, WM_KEYDOWN, 'B', 1) != 0);
            check_equal(startup_keyboard_drain(&f.process), GTY_OK);
        }
        check_equal(keyboard_probe.texts, (size_t)1u); check_equal(keyboard_probe.byte, (char)2);
        check_false(f.app.input.prefix_pending); check_equal(f.app.lifecycle.failure, GTY_OK);
        check_true(PostMessageW(f.app.window, WM_KEYDOWN, 'B', 1) != 0);
        check_equal(startup_keyboard_drain(&f.process), GTY_OK); check_true(f.app.input.prefix_pending);
        check_true(CreateCaret(f.app.window, NULL, 1, 1) != 0);
        (void)SendMessageW(f.app.window, WM_IME_STARTCOMPOSITION, 0u, 0);
        check_false(f.app.input.prefix_pending); check_true(f.app.input.composing);
        (void)SendMessageW(f.app.window, WM_IME_ENDCOMPOSITION, 0u, 0);
        check_equal(f.app.lifecycle.failure, GTY_OK);
        check_true(DestroyCaret() != 0);
    }
    it("keyboard focus: commits directional focus through the native owner including while zoomed") {
        check_equal(startup_tab_command(&f), GTY_OK);
        /* This case asserts ownership/focus, not a100ms presentation SLA.
         * Use an explicit multi-session deadline, as in the dynamic-tab case. */
        f.app.config.surface.resize_wait_ms = 1000;
        const gty_input_host input_host = {.context = &f.app, .text = gty_app_text,
            .copy = gty_app_copy, .paste = gty_app_paste, .focus_pane = gty_app_focus_direction};
        check_equal(gty_input_init(&f.app.input, input_host, NULL, 0u), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        gty_termio *left = f.app.termio;
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        gty_termio *right = f.app.termio;
        check_true(left != right);
        check_equal(gty_app_focus_direction(&f.app, true, false), GTY_OK); check_true(f.app.termio == left);
        check_equal(gty_app_focus_direction(&f.app, true, false), GTY_OK); check_true(f.app.termio == left);
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_OK);
        check_equal(gty_app_focus_direction(&f.app, true, true), GTY_OK); check_true(f.app.termio == right);
        check_true(f.app.tab_set.items[0].topology.zoomed); check_equal(f.app.render_layout.count, 1u);
        check_equal(gty_app_focus_direction(&f.app, false, true), GTY_OK); check_true(f.app.termio == right);
        check_equal(f.app.lifecycle.failure, GTY_OK);
    }
    }
    group("interaction cases:") {
    it("stops before dispatching queued text and actions after the first input failure") {
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        const gty_input_host input_host = {.context = &f.app, .text = gty_app_text,
            .copy = gty_app_copy, .paste = gty_app_paste, .new_tab = gty_app_new_tab};
        check_equal(gty_input_init(&f.app.input, input_host, NULL, 0u), GTY_OK);
        check_equal(gty_input_parse_keys(vstr_from_cstr("F1=new_tab"), &f.app.input.keys), GTY_OK);
        check_true(PostMessageW(f.app.window, WM_CHAR, 0xdc00u, 0) != 0);
        check_true(PostMessageW(f.app.window, WM_CHAR, 0xd800u, 0) != 0);
        check_true(PostMessageW(f.app.window, WM_KEYDOWN, VK_F1, 0) != 0);
        check_equal(gty_app_components_run(f.process.components), 1);
        check_equal(f.app.input.high_surrogate, (uint16_t)0u);
        check_equal(f.ptys, 1u);
        check_equal(f.app.lifecycle.failure, GTY_INVALID_DATA);
    }

    it("rejects sent input after failure while preserving the first error") {
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        const gty_input_host input_host = {.context = &f.app, .text = gty_app_text,
            .copy = gty_app_copy, .paste = gty_app_paste};
        check_equal(gty_input_init(&f.app.input, input_host, NULL, 0u), GTY_OK);
        gty_app_input_result(&f.app, GTY_INVALID_DATA);
        gty_app_input_result(&f.app, GTY_IO_ERROR);
        (void)SendMessageW(f.app.window, WM_CHAR, 0xd800u, 0);
        (void)SendMessageW(f.app.window, WM_IME_STARTCOMPOSITION, 0u, 0);
        check_equal(f.app.input.high_surrogate, (uint16_t)0u);
        check_false(f.app.input.composing);
        check_equal(gty_app_components_run(f.process.components), 1);
        check_equal(f.app.lifecycle.failure, GTY_INVALID_DATA);
    }

    it("propagates a failed hyperlink preview read from the timer") {
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        f.app.link_source = gty_session_identity(gty_app_active_session(&f.app));
        f.app.link_row = UINT32_MAX;
        (void)SendMessageW(f.app.window, WM_TIMER, 1u, 0);
        check_equal(f.app.lifecycle.exit_code, 1);
        check_equal(f.app.lifecycle.failure, GTY_INVALID_ARGUMENT);
    }

    }
    group("tab cases:") {
    it("rejects changed native title bindings after a callback replaces the tab vector") {
        static tab_title_reentry probe;
        check_equal(startup_tab_command(&f), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        uint32_t original = f.app.tab_set.items[0].id;
        probe = (tab_title_reentry){.app = &f.app};
        check_true(SetWindowSubclass(f.app.tab_control, startup_reorder_title, 100u, (DWORD_PTR)&probe) != 0);
        check_equal(gty_app_set_tab_name(&f.app, original, vstr_from_cstr("committed before dispatch")), GTY_INVALID_STATE);
        check_true(probe.fired); check_equal(probe.status, GTY_OK);
        check_equal(f.app.tab_set.items[1].id, original);
        check_equal(f.app.tab_set.items[1].name.bytes.data, "committed before dispatch");
        check_equal(f.app.lifecycle.failure, GTY_INVALID_STATE); check_equal(f.process.tabs.used, UINT64_C(2));
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_equal(f.process.tabs.used, UINT64_C(0)); check_equal(gty_app_cpu_bytes(&f.process),component_memory.bytes+app_fixture_option_bytes(&f.app));
    }
    it("publishes appended tab state and ownership before synchronous post-ACK title callbacks") {
        static startup_ack_view view;
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        view = (startup_ack_view){.app = &f.app, .previous = f.app.termio};
        check_true(SetWindowSubclass(f.app.window, startup_observe_ack, 77u, (DWORD_PTR)&view) != 0);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_true(view.seen); check_true(view.coherent);
        check_equal(gty_app_active_tab(&f.app), (size_t)1u);
    }
    it("keeps the live model and ID allocator when a synchronous dialog callback fails before ACK") {
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(gty_app_rename_tab(&f.app), GTY_OK); check_not_null(f.app.rename_dialog);
        gty_window_tabs original = f.app.tab_set.model;
        gty_termio *termio = f.app.termio; gty_render_thread *worker = f.app.render_thread;
        check_true(SetWindowSubclass(f.app.rename_dialog, startup_fail_dialog_destroy, 78u, (DWORD_PTR)&f.app) != 0);
        check_equal(gty_app_new_tab(&f.app), GTY_IO_ERROR);
        check_equal(memcmp(&f.app.tab_set.model, &original, sizeof(original)), 0);
        check_true(f.app.termio == termio); check_true(f.app.render_thread == worker);
        check_equal(gty_app_session_count(&f.app), (size_t)1u); check_equal(f.ptys, 2u);
        check_equal(f.process.control.failure, GTY_IO_ERROR); check_null(f.app.rename_dialog);
    }
    it("rejects duplicate tab IDs identities and oversized native bundles before changing the live worker") {
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(gty_app_tabs_clone(&f.app, f.app.tab_set.model.count, &tab_candidate), GTY_OK);
        gty_termio *termio = f.app.termio; bool committed = true;
        tab_candidate.items[1].id = tab_candidate.items[0].id;
        check_equal(gty_app_activate(&f.app, &tab_candidate, NULL, &committed), GTY_INVALID_DATA); check_false(committed);
        tab_candidate.items[1].id = f.app.tab_set.items[1].id;
        tab_candidate.items[1].identity = tab_candidate.items[0].identity;
        check_equal(gty_app_activate(&f.app, &tab_candidate, NULL, &committed), GTY_INVALID_DATA); check_false(committed);
        tab_candidate.items[1].identity = f.app.tab_set.items[1].identity;
        gty_app other_window = {.process = &f.process};
        const gty_app_tab_adoption alias = {&other_window, &tab_candidate};
        check_equal(gty_app_activate(&f.app, &tab_candidate, &alias, &committed), GTY_INVALID_DATA); check_false(committed);
        gty_app_tabs_discard(&tab_candidate); tab_candidate = gty_app_tabs_borrow(&f.app.tab_set);
        check_equal(gty_window_tabs_init(&tab_candidate.model, tab_candidate.capacity+1u, 0u, (uint32_t)tab_candidate.capacity+2u), GTY_OK);
        check_equal(gty_app_activate(&f.app, &tab_candidate, NULL, &committed), GTY_CAPACITY_EXCEEDED); check_false(committed);
        check_true(f.app.termio == termio); check_equal(f.app.tab_set.model.count, (size_t)2u);
        check_equal(gty_app_active_tab(&f.app), (size_t)1u); check_equal(f.app.lifecycle.failure, GTY_OK);
        check_equal(gty_tab_registry_used(f.process.tab_registry), (size_t)2u);
    }
    }
    group("tab editing cases:") {
    it("edits a double-clicked background tab and retains native numbered text and close-button ink") {
        check_equal(startup_tab_command(&f),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_true(KillTimer(f.app.window,1u) != 0);
        check_true((GetWindowLongPtrW(f.app.tab_control,GWL_STYLE)&WS_VISIBLE) != 0);
        check_true((GetClassLongPtrW(f.app.tab_control,GCL_STYLE)&CS_DBLCLKS) != 0);
        check_equal(f.app.cols,80u); check_equal(f.app.rows,12u);
        check_equal(startup_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        check_true(startup_tab_close_ink(&f.app,0u));
        uint32_t original = f.app.tab_set.items[0].id;
        check_equal(gty_app_new_tab(&f.app),GTY_OK);
        check_equal(startup_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        LPARAM body; check_true(startup_tab_point(f.app.tab_control,0u,&body));
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONDBLCLK,MK_LBUTTON,body);
        check_equal(f.app.lifecycle.failure,GTY_OK); check_not_null(f.app.rename_dialog);
        check_equal(f.app.tab_set.items[gty_app_active_tab(&f.app)].id,original);
        check_true(SetDlgItemTextW(f.app.rename_dialog,GTY_IDC_TAB_NAME,L"\u9879\u76ee \xd83d\xde00") != 0);
        (void)SendMessageW(f.app.rename_dialog,WM_COMMAND,IDOK,0);
        check_null(f.app.rename_dialog);
        wchar_t label[64]; TCITEMW item = {.mask=TCIF_TEXT,.pszText=label,.cchTextMax=64};
        check_true(SendMessageW(f.app.tab_control,TCM_GETITEMW,0u,(LPARAM)&item) != 0);
        check_true(wcscmp(label,L"1: \u9879\u76ee \xd83d\xde00") == 0);
        check_true(startup_tab_close_ink(&f.app,0u));
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONDBLCLK,MK_LBUTTON,body);
        check_not_null(f.app.rename_dialog);
        (void)SendMessageW(f.app.rename_dialog,WM_COMMAND,GTY_IDC_TAB_NAME_RESET,0);
        check_null(f.app.rename_dialog); check_null(f.app.tab_set.items[0].name.bytes.data);
        check_true(SendMessageW(f.app.tab_control,TCM_GETITEMW,0u,(LPARAM)&item) != 0);
        check_true(wcscmp(label,L"1: tab-blue") == 0); check_equal(f.app.lifecycle.failure,GTY_OK);
    }

    it("closes the clicked background tab without switching sessions and renumbers survivors") {
        check_equal(startup_tab_command(&f),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_true(KillTimer(f.app.window,1u) != 0);
        for (unsigned i=0u;i<3u;++i) {
            if (i != 0u) check_equal(gty_app_new_tab(&f.app),GTY_OK);
            check_equal(startup_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        }
        uint32_t survivor = f.app.tab_set.items[1].id;
        gty_termio *active = f.app.termio;
        LPARAM close; check_true(startup_tab_close_point(&f.app,0u,&close));
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONDOWN,MK_LBUTTON,close);
        check_true(f.app.termio == active); check_equal(f.app.tab_set.model.count,(size_t)3u);
        check_equal(f.app.tab_drag_id,0u); check_true(GetCapture() == f.app.tab_control);
        check_true(startup_tab_close_ink(&f.app,0u));
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONUP,0u,close);
        check_equal(f.app.lifecycle.failure,GTY_OK); check_equal(f.app.tab_set.model.count,(size_t)2u);
        check_equal(f.app.tab_set.items[0].id,survivor); check_true(f.app.termio == active);
        check_equal(gty_app_session_count(&f.app),(size_t)2u); check_false(GetCapture() == f.app.tab_control);
        for (size_t i=0u;i<2u;++i) {
            wchar_t label[64]; TCITEMW item = {.mask=TCIF_TEXT,.pszText=label,.cchTextMax=64};
            check_true(SendMessageW(f.app.tab_control,TCM_GETITEMW,i,(LPARAM)&item) != 0);
            check_true(wcscmp(label,i == 0u ? L"1: tab-blue" : L"2: tab-blue") == 0);
        }
        /* The second press belongs to the old double-click, not its neighbour. */
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONDBLCLK,MK_LBUTTON,close);
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONUP,0u,close);
        check_equal(f.app.tab_set.model.count,(size_t)2u); check_null(f.app.rename_dialog);
        check_equal(f.app.lifecycle.failure,GTY_OK);
    }

    for (unsigned cancel=0u;cancel<7u;++cancel) {
    it("cancels close-button ownership on release capture escape layout reorder or IME cancel=%u",cancel) {
        check_equal(startup_tab_command(&f),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_true(KillTimer(f.app.window,1u) != 0);
        check_equal(startup_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        check_equal(gty_app_new_tab(&f.app),GTY_OK);
        check_equal(startup_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        LPARAM close,body; check_true(startup_tab_close_point(&f.app,0u,&close));
        check_true(startup_tab_point(f.app.tab_control,0u,&body));
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONDOWN,MK_LBUTTON,close);
        if (cancel == 0u) close = body;
        else if (cancel == 1u) close = MAKELPARAM(-20,-20);
        else if (cancel == 2u) { (void)SetCapture(f.app.window); check_true(ReleaseCapture() != 0); }
        else if (cancel == 3u) (void)SendMessageW(f.app.window,WM_KEYDOWN,VK_ESCAPE,0);
        else if (cancel == 4u) check_equal(gty_app_tab_layout(&f.app),GTY_OK);
        else if (cancel == 5u) check_equal(gty_app_reorder_tab(&f.app,0u,1u),GTY_OK);
        else { f.app.input.composing = true; (void)SendMessageW(f.app.tab_control,WM_CANCELMODE,0u,0); }
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONUP,0u,close);
        f.app.input.composing = false;
        check_equal(f.app.tab_set.model.count,(size_t)2u); check_equal(gty_app_session_count(&f.app),(size_t)2u);
        check_equal(f.app.tab_close_id,0u); check_false(GetCapture() == f.app.tab_control);
        check_equal(f.app.lifecycle.failure,GTY_OK);
    }
    }

    it("routes the last close button through normal native window shutdown") {
        check_equal(startup_tab_command(&f),GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host,&factories,&f.process.components),GTY_OK);
        check_true(KillTimer(f.app.window,1u) != 0);
        check_equal(startup_wait_title(f.app.termio,"tab-blue"),GTY_OK);
        LPARAM close; check_true(startup_tab_close_point(&f.app,0u,&close));
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONDOWN,MK_LBUTTON,close);
        (void)SendMessageW(f.app.tab_control,WM_LBUTTONUP,0u,close);
        check_equal(f.app.lifecycle.failure,GTY_OK);
        MSG message;
        check_true(PeekMessageW(&message,f.app.window,WM_CLOSE,WM_CLOSE,PM_REMOVE) != 0);
        (void)DispatchMessageW(&message);
        check_null(f.app.window); check_null(f.app.tab_control);
        check_equal(f.app.tab_close_id,0u); check_equal(f.app.lifecycle.failure,GTY_OK);
    }
    }
    group("tab cases:") {
    it("reorders complete native tabs with keyboard and palette without replacing sessions") {
        check_equal(startup_tab_command(&f), GTY_OK);
        const gty_input_host input_host = {.context = &f.app, .text = gty_app_text,
            .copy = gty_app_copy, .paste = gty_app_paste, .move_tab = gty_app_move_tab};
        check_equal(gty_input_init(&f.app.input, input_host, NULL, 0u), GTY_OK);
        check_equal(gty_input_parse_keys(vstr_from_cstr(
            "Ctrl+Shift+Left=move_tab_left\nCtrl+Shift+Right=move_tab_right"), &f.app.input.keys), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_move_tab(&f.app, true), GTY_INVALID_STATE);
        check_equal(gty_app_move_tab(&f.app, false), GTY_INVALID_STATE);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_resize_pane(&f.app, true, false), GTY_OK);
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_OK);
        gty_app_tab original = f.app.tab_set.items[0];
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_termio_enqueue_input(f.app.termio, (const uint8_t *)"g", 1u), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-green"), GTY_OK);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_termio_enqueue_input(f.app.termio, (const uint8_t *)"r", 1u), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-red"), GTY_OK);
        gty_termio *active = f.app.termio;
        gty_render_thread *worker = f.app.render_thread;
        gty_render_layout before = f.app.render_layout;
        bool handled = false;
        uint64_t available;
        check_equal(gty_app_palette_available(&f.app, &available), GTY_OK);
        check_true((available & gty_action_mask(GTY_ACTION_MOVE_TAB_LEFT)) != 0u);
        check_equal(available & gty_action_mask(GTY_ACTION_MOVE_TAB_RIGHT), UINT64_C(0));
        check_equal(gty_input_key(&f.app.input, VK_LEFT, GTY_MOD_CONTROL | GTY_MOD_SHIFT, &handled), GTY_OK);
        check_true(handled); check_equal(gty_app_active_tab(&f.app), (size_t)1u);
        check_equal(gty_app_command_palette(&f.app), GTY_OK);
        check_true(SetDlgItemTextW(f.app.palette_dialog, GTY_IDC_PALETTE_FILTER, L"move_tab_right") != 0);
        check_equal(f.app.palette_result.count, (size_t)1u);
        (void)SendMessageW(f.app.palette_dialog, WM_COMMAND, IDOK, 0);
        check_null(f.app.palette_dialog); check_equal(gty_app_active_tab(&f.app), (size_t)2u);
        uint32_t ids[3] = {f.app.tab_set.items[0].id, f.app.tab_set.items[1].id, f.app.tab_set.items[2].id};
        const struct {size_t from, to; unsigned order[3];} moves[] = {
            {0u, 1u, {1u, 0u, 2u}}, {1u, 2u, {1u, 2u, 0u}},
            {0u, 1u, {2u, 1u, 0u}}, {1u, 2u, {2u, 0u, 1u}},
            {0u, 1u, {0u, 2u, 1u}}, {1u, 2u, {0u, 1u, 2u}}
        };
        for (size_t move = 0u; move < sizeof(moves) / sizeof(moves[0]); ++move) {
            check_equal(gty_app_reorder_tab(&f.app, moves[move].from, moves[move].to), GTY_OK);
            for (size_t i = 0u; i < 3u; ++i) {
                check_equal(f.app.tab_set.items[i].id, ids[moves[move].order[i]]);
                wchar_t label[64]; TCITEMW item = {.mask = TCIF_TEXT, .pszText = label, .cchTextMax = 64};
                check_true(SendMessageW(f.app.tab_control, TCM_GETITEMW, i, (LPARAM)&item) != 0);
                const wchar_t *expected[] = {L"tab-blue", L"tab-green", L"tab-red"};
                check_true(label[0] == L'1'+(wchar_t)i && label[1] == L':' && label[2] == L' ');
                check_true(wcscmp(label+3, expected[moves[move].order[i]]) == 0);
            }
            check_true(f.app.termio == active); check_true(f.app.render_thread == worker);
            check_equal(SendMessageW(f.app.tab_control, TCM_GETCURSEL, 0u, 0), (LRESULT)gty_app_active_tab(&f.app));
            check_equal(f.app.render_layout.count, before.count);
            check_true(f.app.render_layout.panes[0].termio == before.panes[0].termio);
            check_equal(f.app.render_layout.cols, before.cols); check_equal(f.app.render_layout.rows, before.rows);
        }
        check_true(f.app.tab_set.items[0].topology.zoomed); check_true(gty_app_tab_termio(&f.app.tab_set.items[0]) == gty_app_tab_termio(&original));
        for (size_t i = 0u; i < GTY_SPLIT_MAX_PANES; ++i) check_true(f.app.tab_set.items[0].owners[i] == original.owners[i]);
        check_equal(f.app.tab_set.items[0].topology.split.nodes[0].ratio, original.topology.split.nodes[0].ratio);
        check_equal(f.ptys, 4u); check_equal(gty_app_session_count(&f.app), (size_t)4u);
        f.app.input.composing = true;
        check_equal(gty_app_move_tab(&f.app, true), GTY_INVALID_STATE); f.app.input.composing = false;
        check_equal(gty_app_reorder_tab(&f.app, 3u, 0u), GTY_INVALID_ARGUMENT);
        check_equal(gty_app_reorder_tab(&f.app, 0u, 3u), GTY_INVALID_ARGUMENT);
        check_equal(gty_app_reorder_tab(&f.app, 2u, 2u), GTY_OK);
        check_equal(gty_app_reorder_tab(&f.app, 0u, 2u), GTY_OK);
        check_equal(gty_app_active_tab(&f.app), (size_t)1u);
        check_equal(gty_app_close_tab(&f.app), GTY_OK);
        check_equal(f.app.tab_set.model.count, (size_t)2u);
        check_true(f.app.termio == gty_app_tab_termio(&original)); check_true(f.app.tab_set.items[1].topology.zoomed);
        check_equal(f.app.lifecycle.failure, GTY_OK);
    }

    it("drags native tabs by stable ID and cancels outside threshold capture and geometry changes") {
        check_equal(startup_tab_command(&f), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        for (unsigned i = 0u; i < 3u; ++i) {
            if (i != 0u) check_equal(gty_app_new_tab(&f.app), GTY_OK);
            check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        }
        uint32_t ids[3] = {f.app.tab_set.items[0].id, f.app.tab_set.items[1].id, f.app.tab_set.items[2].id};
        LPARAM first, last;
        check_true(startup_tab_point(f.app.tab_control, 0u, &first));
        check_true(startup_tab_point(f.app.tab_control, 2u, &last));
        (void)SendMessageW(f.app.tab_control, WM_LBUTTONDOWN, MK_LBUTTON, first);
        check_equal(f.app.lifecycle.failure, GTY_OK); check_equal(f.app.tab_drag_id, ids[0]);
        check_true(GetCapture() == f.app.tab_control); check_equal(gty_app_active_tab(&f.app), (size_t)0u);
        (void)SendMessageW(f.app.tab_control, WM_MOUSEMOVE, MK_LBUTTON, last);
        check_true(f.app.tab_dragging); check_equal(f.app.tab_set.items[0].id, ids[0]);
        (void)SendMessageW(f.app.tab_control, WM_LBUTTONUP, 0u, last);
        check_equal(f.app.lifecycle.failure, GTY_OK); check_equal(f.app.tab_set.items[2].id, ids[0]);
        check_equal(f.app.tab_set.items[0].id, ids[1]); check_equal(f.app.tab_set.items[1].id, ids[2]);
        check_equal(gty_app_active_tab(&f.app), (size_t)2u); check_equal(f.app.tab_drag_id, 0u);
        check_false(GetCapture() == f.app.tab_control);
        for (unsigned cancel = 0u; cancel < 9u; ++cancel) {
            check_true(startup_tab_point(f.app.tab_control, 0u, &first));
            check_true(startup_tab_point(f.app.tab_control, 2u, &last));
            (void)SendMessageW(f.app.tab_control, WM_LBUTTONDOWN, MK_LBUTTON, first);
            check_equal(f.app.tab_drag_id, ids[1]);
            if (cancel != 0u) (void)SendMessageW(f.app.tab_control, WM_MOUSEMOVE, MK_LBUTTON, last);
            if (cancel == 0u) (void)SendMessageW(f.app.tab_control, WM_LBUTTONUP, 0u, first);
            else if (cancel == 1u) (void)SendMessageW(f.app.tab_control, WM_LBUTTONUP, 0u, MAKELPARAM(10, -20));
            else if (cancel == 2u) (void)SendMessageW(f.app.window, WM_KEYDOWN, VK_ESCAPE, 0);
            else if (cancel == 3u) {
                (void)SetCapture(f.app.window);
                check_true(GetCapture() == f.app.window); check_true(ReleaseCapture() != 0);
            } else if (cancel == 4u) check_equal(gty_app_tab_layout(&f.app), GTY_OK);
            else if (cancel == 5u) {
                check_equal(gty_app_command_palette(&f.app), GTY_OK);
                check_not_null(f.app.palette_dialog);
                (void)SendMessageW(f.app.palette_dialog, WM_COMMAND, IDCANCEL, 0);
            } else if (cancel == 6u) (void)SendMessageW(f.app.tab_control, WM_MOUSEMOVE, 0u, last);
            else if (cancel == 7u) {
                check_equal(gty_app_new_tab(&f.app), GTY_OK);
                check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
                check_equal(gty_app_close_tab(&f.app), GTY_OK);
            } else (void)SendMessageW(f.app.tab_control, WM_LBUTTONUP, 0u, MAKELPARAM(20, -40));
            check_equal(f.app.tab_drag_id, 0u); check_false(f.app.tab_dragging);
            check_false(GetCapture() == f.app.tab_control);
            (void)SendMessageW(f.app.tab_control, WM_LBUTTONUP, 0u, last);
            check_equal(f.app.tab_set.items[0].id, ids[1]); check_equal(f.app.tab_set.items[1].id, ids[2]);
            check_equal(f.app.tab_set.items[2].id, ids[0]); check_equal(f.app.lifecycle.failure, GTY_OK);
        }
        check_true(startup_tab_point(f.app.tab_control, 0u, &first));
        (void)SendMessageW(f.app.tab_control, WM_LBUTTONDOWN, MK_LBUTTON, first);
        check_not_equal(f.app.tab_drag_id, 0u);
        HWND control = f.app.tab_control;
        gty_app_components_close_surface(f.process.components);
        check_null(f.app.window); check_null(f.app.tab_control);
        check_equal(f.app.tab_drag_id, 0u); check_false(GetCapture() == control);
    }

    for (unsigned reject = 0u; reject < 2u; ++reject) {
    it("stops on native reordered-item failure without reverting session owners reject=%u", reject) {
        check_equal(startup_tab_command(&f), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        uint32_t first = f.app.tab_set.items[0].id, last = f.app.tab_set.items[1].id;
        gty_termio *active = f.app.termio;
        check_true(SetWindowSubclass(f.app.tab_control, startup_reject_tab_item, 99u, reject) != 0);
        gty_status expected = reject == 0u ? GTY_OUT_OF_MEMORY : GTY_DEPENDENCY_ERROR;
        check_equal(gty_app_move_tab(&f.app, true), expected);
        check_equal(f.app.tab_set.items[0].id, last); check_equal(f.app.tab_set.items[1].id, first);
        check_true(f.app.termio == active); check_equal(f.app.lifecycle.failure, expected);
        check_equal(gty_app_session_count(&f.app), (size_t)2u);
        check_equal(gty_app_move_tab(&f.app, false), GTY_INVALID_STATE);
        check_equal(f.app.tab_set.items[0].id, last); check_equal(f.app.tab_set.items[1].id, first);
        check_equal(f.app.lifecycle.failure, expected);
        check_equal(gty_app_components_run(f.process.components), 1);
    }
    }

    it("keeps real cmd TITLE updates independent across tabs and reordering") {
        check_equal(startup_tab_command(&f), GTY_OK);
        const gty_input_host input_host = {.context = &f.app, .text = gty_app_text,
            .copy = gty_app_copy, .paste = gty_app_paste, .rename_tab = gty_app_rename_tab};
        check_equal(gty_input_init(&f.app.input, input_host, NULL, 0u), GTY_OK);
        check_equal(gty_input_parse_keys(vstr_from_cstr("Ctrl+Shift+F2=rename_tab"), &f.app.input.keys), GTY_OK);
        f.app.rename_gate.allowed_actions = gty_action_mask(GTY_ACTION_RENAME_TAB);
        gty_action_interceptor_hook rename_hook = {&f.app.rename_gate, gty_action_modal_before, NULL, NULL};
        gty_status hooked = gty_action_chain_add(&f.app.input.actions, rename_hook);
        check_equal(hooked, GTY_OK);
        f.app.config.font.file = (vstr){0}; f.app.config.font.family = vstr_from_cstr("SimSun");
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_from_v(vstr_from_cstr("cmd.exe /d")),INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        const char alpha[] = "title cleartty-cmd-alpha\r";
        const char beta[] = "title cleartty-cmd-beta\r";
        const char gamma[] = "title cleartty-cmd-gamma\r";
        gty_termio *first = f.app.termio;
        check_equal(gty_termio_enqueue_input(first, (const uint8_t *)alpha, sizeof(alpha) - 1u), GTY_OK);
        check_equal(startup_wait_title(first, "cleartty-cmd-alpha"), GTY_OK);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        gty_termio *second = f.app.termio;
        check_equal(gty_termio_enqueue_input(second, (const uint8_t *)beta, sizeof(beta) - 1u), GTY_OK);
        check_equal(startup_wait_title(second, "cleartty-cmd-beta"), GTY_OK);
        check_equal(startup_wait_title(first, "cleartty-cmd-alpha"), GTY_OK);
        check_equal(gty_app_tab_titles(&f.app), GTY_OK);
        for (size_t index = 0u; index < 2u; ++index) {
            wchar_t label[64]; TCITEMW item = {.mask = TCIF_TEXT, .pszText = label, .cchTextMax = 64};
            check_true(SendMessageW(f.app.tab_control, TCM_GETITEMW, index, (LPARAM)&item) != 0);
            check_true(wcscmp(label, index == 0u ? L"1: cleartty-cmd-alpha" : L"2: cleartty-cmd-beta") == 0);
        }
        check_equal(gty_app_select_tab(&f.app, 0u), GTY_OK);
        check_true(f.app.termio == first);
        check_equal(gty_termio_enqueue_input(first, (const uint8_t *)gamma, sizeof(gamma) - 1u), GTY_OK);
        check_equal(startup_wait_title(first, "cleartty-cmd-gamma"), GTY_OK);
        check_equal(gty_app_title(&f.app, false), GTY_OK);
        check_equal(gty_app_reorder_tab(&f.app, 0u, 1u), GTY_OK);
        check_true(f.app.termio == first); check_true(gty_app_tab_termio(&f.app.tab_set.items[0]) == second);
        wchar_t label[64], window_title[64];
        TCITEMW item = {.mask = TCIF_TEXT, .pszText = label, .cchTextMax = 64};
        check_true(SendMessageW(f.app.tab_control, TCM_GETITEMW, 0u, (LPARAM)&item) != 0);
        check_true(wcscmp(label, L"1: cleartty-cmd-beta") == 0);
        check_true(SendMessageW(f.app.tab_control, TCM_GETITEMW, 1u, (LPARAM)&item) != 0);
        check_true(wcscmp(label, L"2: cleartty-cmd-gamma") == 0);
        check_true(GetWindowTextW(f.app.window, window_title, 64) > 0);
        check_true(wcscmp(window_title, L"cleartty-cmd-gamma") == 0);
        bool handled = false;
        check_equal(gty_input_key(&f.app.input, VK_F2, GTY_MOD_CONTROL | GTY_MOD_SHIFT, &handled), GTY_OK);
        check_true(handled); check_not_null(f.app.rename_dialog);
        check_false(IsWindowEnabled(f.app.window) != 0);
        check_false(IsWindowEnabled(GetDlgItem(f.app.rename_dialog, IDOK)) != 0);
        (void)SendMessageW(f.app.window, WM_CHAR, 0xd800u, 0);
        check_equal(f.app.input.high_surrogate, (uint16_t)0u);
        size_t consumed = f.app.rename_gate.consumed_count;
        check_equal(gty_input_action(&f.app.input, GTY_ACTION_TEXT, vstr_from_cstr("leak"), &handled), GTY_OK);
        check_true(handled); check_equal(f.app.rename_gate.consumed_count, consumed + 1u);
        check_true(SetDlgItemTextW(f.app.rename_dialog, GTY_IDC_TAB_NAME, L"\u9879\u76ee A") != 0);
        check_true(IsWindowEnabled(GetDlgItem(f.app.rename_dialog, IDOK)) != 0);
        (void)SendMessageW(f.app.rename_dialog, WM_COMMAND, IDOK, 0);
        check_null(f.app.rename_dialog); check_false(f.app.rename_gate.active);
        check_true(IsWindowEnabled(f.app.window) != 0);
        check_equal(f.app.tab_set.items[1].name.bytes.data, "\xe9\xa1\xb9\xe7\x9b\xae A");
        check_true(GetWindowTextW(f.app.window, window_title, 64) > 0);
        check_true(wcscmp(window_title, L"\u9879\u76ee A") == 0);
        const char delta[] = "title cleartty-cmd-delta\r";
        check_equal(gty_termio_enqueue_input(first, (const uint8_t *)delta, sizeof(delta) - 1u), GTY_OK);
        check_equal(startup_wait_title(first, "cleartty-cmd-delta"), GTY_OK);
        check_equal(gty_app_tab_titles(&f.app), GTY_OK);
        check_equal(gty_app_title(&f.app, false), GTY_OK);
        check_true(GetWindowTextW(f.app.window, window_title, 64) > 0);
        check_true(wcscmp(window_title, L"\u9879\u76ee A") == 0);
        check_true(SendMessageW(f.app.tab_control, TCM_GETITEMW, 1u, (LPARAM)&item) != 0);
        check_true(wcscmp(label, L"2: \u9879\u76ee A") == 0);
        const char *owned = f.app.tab_set.items[1].name.bytes.data;
        check_equal(gty_app_reorder_tab(&f.app, 1u, 0u), GTY_OK);
        check_true(f.app.tab_set.items[0].name.bytes.data == owned); check_true(gty_app_tab_termio(&f.app.tab_set.items[0]) == first);
        check_equal(gty_app_command_palette(&f.app), GTY_OK);
        check_true(SetDlgItemTextW(f.app.palette_dialog, GTY_IDC_PALETTE_FILTER, L"rename_tab") != 0);
        check_equal(f.app.palette_result.count, (size_t)1u);
        (void)SendMessageW(f.app.palette_dialog, WM_COMMAND, IDOK, 0);
        check_null(f.app.palette_dialog); check_not_null(f.app.rename_dialog);
        check_true(GetDlgItemTextW(f.app.rename_dialog, GTY_IDC_TAB_NAME, label, 64) > 0);
        check_true(wcscmp(label, L"\u9879\u76ee A") == 0);
        HWND editor = f.app.rename_dialog;
        check_equal(gty_app_rename_tab(&f.app), GTY_OK); check_true(f.app.rename_dialog == editor);
        check_true(SetDlgItemTextW(editor, GTY_IDC_TAB_NAME, L"discarded edit") != 0);
        (void)SendMessageW(editor, WM_COMMAND, IDCANCEL, 0);
        check_true(f.app.tab_set.items[0].name.bytes.data == owned);
        check_equal(gty_app_rename_tab(&f.app), GTY_OK);
        (void)SendMessageW(f.app.rename_dialog, WM_COMMAND, GTY_IDC_TAB_NAME_RESET, 0);
        check_null(f.app.tab_set.items[0].name.bytes.data); check_null(f.app.rename_dialog);
        check_true(SendMessageW(f.app.tab_control, TCM_GETITEMW, 0u, (LPARAM)&item) != 0);
        check_true(wcscmp(label, L"1: cleartty-cmd-delta") == 0);
        check_true(GetWindowTextW(f.app.window, window_title, 64) > 0);
        check_true(wcscmp(window_title, L"cleartty-cmd-delta") == 0);
        check_equal(f.app.lifecycle.failure, GTY_OK);
    }

    it("retains bounded Unicode tab names through pane zoom and tab closure") {
        check_equal(startup_tab_command(&f), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        uint32_t id = f.app.tab_set.items[0].id;
        check_equal(gty_app_set_tab_name(&f.app, id, vstr_from_cstr("retained")), GTY_OK);
        check_true(f.app.tab_set.items[0].name.allocator.context==&f.process);
        check_true(f.app.tab_set.items[0].name.allocator.allocate==gty_app_cpu_allocate);
        check_equal(f.app.tab_set.items[0].name.bytes.len,strlen("retained"));
        const char *original = f.app.tab_set.items[0].name.bytes.data;
        char long_name[33]; memset(long_name, 'x', sizeof(long_name));
        const char embedded_nul[] = {'a', 0, 'b'};
        check_equal(gty_app_set_tab_name(&f.app, id, vstr_from_buf(long_name, sizeof(long_name))), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_app_set_tab_name(&f.app, id, vstr_from_cstr("\xc0\xaf")), GTY_INVALID_DATA);
        check_equal(gty_app_set_tab_name(&f.app, id, vstr_from_cstr("\xc2\x85")), GTY_INVALID_DATA);
        check_equal(gty_app_set_tab_name(&f.app, id, vstr_from_buf(embedded_nul, sizeof(embedded_nul))), GTY_INVALID_DATA);
        check_equal(gty_app_set_tab_name(&f.app, 0u, vstr_from_cstr("invalid")), GTY_INVALID_STATE);
        check_true(f.app.tab_set.items[0].name.bytes.data == original);
        check_equal(gty_app_set_tab_name(&f.app, id, vstr_from_buf(long_name, 32u)), GTY_OK);
        char emoji[17u * 4u];
        for (size_t i = 0u; i < 17u; ++i) memcpy(emoji + 4u * i, "\xf0\x9f\x98\x80", 4u);
        check_equal(gty_app_set_tab_name(&f.app, id, vstr_from_buf(emoji, 16u * 4u)), GTY_OK);
        check_equal(f.app.tab_set.items[0].name.bytes.len,(size_t)64u);
        check_equal(f.app.tab_set.items[0].name.bytes.data[64],'\0');
        original = f.app.tab_set.items[0].name.bytes.data;
        check_equal(gty_app_set_tab_name(&f.app, id, vstr_from_buf(emoji, sizeof(emoji))), GTY_CAPACITY_EXCEEDED);
        check_true(f.app.tab_set.items[0].name.bytes.data == original);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_OK);
        check_equal(gty_app_cycle_pane(&f.app, true), GTY_OK);
        check_true(f.app.tab_set.items[0].name.bytes.data == original);
        wchar_t window_name[GTY_APP_MAX_TAB_NAME_UNITS + 1u];
        check_equal(GetWindowTextW(f.app.window, window_name, GTY_APP_MAX_TAB_NAME_UNITS + 1), 32);
        for (size_t i = 0u; i < 16u; ++i) {
            check_equal(window_name[2u * i], (wchar_t)0xd83du);
            check_equal(window_name[2u * i + 1u], (wchar_t)0xde00u);
        }
        check_equal(gty_app_close_pane(&f.app), GTY_OK); check_true(f.app.tab_set.items[0].name.bytes.data == original);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[1].id, vstr_from_cstr("second")), GTY_OK);
        check_equal(gty_app_rename_tab(&f.app), GTY_OK);
        check_equal(gty_app_close_index(&f.app, 1u), GTY_OK);
        check_null(f.app.rename_dialog); check_true(f.app.tab_set.items[0].name.bytes.data == original);
        check_equal(f.process.tabs.used, UINT64_C(1)); check_equal(f.app.tab_set.model.count, (size_t)1u);
        check_equal(f.app.lifecycle.failure, GTY_OK);
    }

    it("terminates on custom-name native label failure without reverting its committed owner") {
        check_equal(startup_tab_command(&f), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[0].id, vstr_from_cstr("previous")), GTY_OK);
        check_true(SetWindowSubclass(f.app.tab_control, startup_reject_tab_item, 99u, 2u) != 0);
        check_equal(gty_app_set_tab_name(&f.app, f.app.tab_set.items[0].id, vstr_from_cstr("committed")), GTY_DEPENDENCY_ERROR);
        check_equal(f.app.tab_set.items[0].name.bytes.data, "committed"); check_equal(f.app.lifecycle.failure, GTY_DEPENDENCY_ERROR);
        check_equal(gty_app_components_run(f.process.components), 1);
        check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        check_null(f.app.tab_set.items); check_null(f.app.tab_set.storage); check_null(f.app.rename_dialog);
    }

    it("projects zoom without hiding malformed topology or losing split ratios") {
        /* Borrow actual Session owners; local projection records never destroy them. */
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        gty_session *first = f.app.tab_set.items[0].owners[0], *second = f.app.tab_set.items[0].owners[1];
        gty_app_tab tab;
        gty_render_layout layout = {.cols = 777u};
        check_equal(gty_app_tab_init(&tab, first, 1u), GTY_OK);
        check_equal(gty_tab_topology_split(&tab.topology, 1u, true), GTY_OK);
        tab.owners[1] = second;
        check_equal(gty_tab_topology_toggle_zoom(&tab.topology), GTY_OK);
        check_equal(gty_split_set_ratio(&tab.topology.split, 0u, 3500u), GTY_OK);
        check_equal(gty_app_make_layout(&tab, 1u, 1u, &layout), GTY_OK);
        check_equal(layout.count, 1u); check_equal(layout.focused, 0u);
        check_equal(layout.cols, 1u); check_equal(layout.rows, 1u);
        check_true(layout.panes[0].termio == gty_session_io(second));
        check_equal(layout.panes[0].col, 0u); check_equal(layout.panes[0].row, 0u);
        tab.owners[0] = NULL;
        check_equal(gty_app_make_layout(&tab, 80u, 24u, &layout), GTY_INVALID_STATE);
        check_equal(layout.cols, 1u);
        tab.owners[0] = first;
        tab.owners[1] = first;
        check_equal(gty_app_make_layout(&tab, 80u, 24u, &layout), GTY_INVALID_STATE);
        check_equal(layout.cols, 1u); tab.owners[1] = second;
        tab.owners[3] = first; /* A native owner outside the graph is also invalid. */
        check_equal(gty_app_make_layout(&tab, 80u, 24u, &layout), GTY_INVALID_STATE);
        check_equal(layout.cols, 1u); tab.owners[3] = NULL;
        tab.topology.split.nodes[tab.topology.split.nodes[0].second].pane = 0u;
        check_equal(gty_app_make_layout(&tab, 80u, 24u, &layout), GTY_INVALID_DATA);
        check_equal(layout.cols, 1u); tab.topology.split.nodes[tab.topology.split.nodes[0].second].pane = 1u;
        tab.topology.split.nodes[0].ratio = 0u;
        check_equal(gty_app_make_layout(&tab, 80u, 24u, &layout), GTY_INVALID_DATA);
        check_equal(layout.cols, 1u);
        tab.topology.split.nodes[0].ratio = 3500u; tab.topology.zoomed = false;
        check_equal(gty_app_make_layout(&tab, 80u, 24u, &layout), GTY_OK);
        check_equal(layout.count, 2u); check_equal(layout.focused, 1u);
        check_equal(layout.panes[0].cols, 27u); check_equal(layout.panes[1].col, 28u);
        check_equal(tab.topology.split.nodes[0].ratio, (uint16_t)3500u);
        check_equal(gty_app_make_layout(&tab, 0u, 24u, &layout), GTY_INVALID_ARGUMENT);
        check_equal(layout.count, 2u);
    }

    it("zooms real ConPTY panes through input and retains hidden IO and per-tab state") {
        char command[1024];
        int length = fmt(command, sizeof(command), "\"{}\" --tab-session", CLEARTTY_PTY_CHILD_PATH);
        check_true(length > 0 && (size_t)length < sizeof(command));
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_from_v(vstr_from_cstr(command)),INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        f.app.rows = 12u; f.app.cols = 80u;
        f.app.config.surface.rows = 12; f.app.config.surface.cols = 80;
        f.failure = 4u;
        const gty_input_host input_host = {.context = &f.app, .text = gty_app_text,
            .copy = gty_app_copy, .paste = gty_app_paste, .toggle_pane_zoom = gty_app_toggle_pane_zoom};
        check_equal(gty_input_init(&f.app.input, input_host, NULL, 0u), GTY_OK);
        check_equal(gty_input_parse_keys(vstr_from_cstr("F8=toggle_pane_zoom"), &f.app.input.keys), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_INVALID_STATE);
        check_false(f.app.tab_set.items[0].topology.zoomed);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_resize_pane(&f.app, true, false), GTY_OK);
        gty_render_layout before = f.app.render_layout;
        gty_termio *focused = f.app.termio, *hidden = gty_session_io(f.app.tab_set.items[0].owners[0]);
        uint16_t ratio = f.app.tab_set.items[0].topology.split.nodes[0].ratio;
        uint32_t hidden_rows, hidden_cols, rows, cols;
        uint64_t available;
        check_equal(gty_termio_dimensions(hidden, &hidden_rows, &hidden_cols), GTY_OK);
        bool handled = false;
        check_equal(gty_input_key(&f.app.input, VK_F8, 0u, &handled), GTY_OK); check_true(handled);
        check_equal(f.app.lifecycle.failure, GTY_OK); check_true(f.app.tab_set.items[0].topology.zoomed);
        check_equal(f.app.render_layout.count, 1u);
        check_true(f.app.render_layout.panes[0].termio == focused);
        check_equal(gty_termio_dimensions(focused, &rows, &cols), GTY_OK);
        check_equal(cols, before.cols); check_equal(rows, before.rows);
        check_equal(gty_termio_dimensions(hidden, &rows, &cols), GTY_OK);
        check_equal(cols, hidden_cols); check_equal(rows, hidden_rows);
        check_equal(gty_app_palette_available(&f.app, &available), GTY_OK);
        check_true((available & gty_action_mask(GTY_ACTION_TOGGLE_PANE_ZOOM)) != 0u);
        check_true((available & gty_action_mask(GTY_ACTION_NEXT_PANE)) != 0u);
        check_true((available & gty_action_mask(GTY_ACTION_CLOSE_PANE)) != 0u);
        check_equal(available & gty_action_mask(GTY_ACTION_EQUALIZE_PANES), UINT64_C(0));
        check_equal(gty_app_equalize_panes(&f.app), GTY_INVALID_STATE);
        gty_split_divider divider; bool hit = true;
        check_equal(gty_app_divider_at(&f.app, 1, 1, &divider, &hit), GTY_OK); check_false(hit);
        check_equal(gty_termio_enqueue_input(hidden, (const uint8_t *)"g", 1u), GTY_OK);
        check_equal(startup_wait_title(hidden, "tab-green"), GTY_OK);
        check_true(f.app.termio == focused);
        check_equal(gty_app_cycle_pane(&f.app, false), GTY_OK);
        check_true(f.app.tab_set.items[0].topology.zoomed); check_true(f.app.termio == hidden);
        check_equal(f.app.render_layout.count, 1u);
        check_equal(gty_app_command_palette(&f.app), GTY_OK);
        check_not_null(f.app.palette_dialog);
        check_true(SetDlgItemTextW(f.app.palette_dialog, GTY_IDC_PALETTE_FILTER, L"toggle_pane_zoom") != 0);
        check_equal(f.app.palette_result.count, (size_t)1u);
        check_equal(f.app.palette_result.commands[0]->action, GTY_ACTION_TOGGLE_PANE_ZOOM);
        (void)SendMessageW(f.app.palette_dialog, WM_COMMAND, IDOK, 0);
        check_null(f.app.palette_dialog);
        check_equal(f.app.lifecycle.failure, GTY_OK); check_false(f.app.tab_set.items[0].topology.zoomed);
        check_equal(f.app.render_layout.count, 2u);
        for (uint32_t i = 0u; i < before.count; ++i) {
            check_equal(f.app.render_layout.panes[i].cols, before.panes[i].cols);
            check_equal(f.app.render_layout.panes[i].rows, before.panes[i].rows);
            check_equal(f.app.render_layout.panes[i].col, before.panes[i].col);
        }
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_OK);
        check_equal(gty_app_new_tab(&f.app), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_false(f.app.tab_set.items[1].topology.zoomed);
        check_equal(gty_app_cycle_tab(&f.app, true), GTY_OK);
        check_true(f.app.termio == hidden); check_true(f.app.tab_set.items[0].topology.zoomed);
        check_equal(f.app.render_layout.count, 1u);
        check_equal(f.app.tab_set.items[0].topology.split.nodes[0].ratio, ratio);
        check_equal(gty_app_close_index(&f.app, 1u), GTY_OK);
        check_true(f.app.tab_set.items[0].topology.zoomed);
        check_equal(gty_app_close_pane_at(&f.app, 0u, 1u), GTY_OK);
        check_false(f.app.tab_set.items[0].topology.zoomed); check_equal(gty_app_session_count(&f.app), (size_t)1u);
        check_equal(f.app.lifecycle.failure, GTY_OK);
    }

    it("handles zoom resize and topology edits and preserves committed state on worker failure") {
        char command[1024];
        int length = fmt(command, sizeof(command), "\"{}\" --tab-session", CLEARTTY_PTY_CHILD_PATH);
        check_true(length > 0 && (size_t)length < sizeof(command));
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_from_v(vstr_from_cstr(command)),INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        f.app.rows = 12u; f.app.cols = 80u;
        f.app.config.surface.rows = 12; f.app.config.surface.cols = 80;
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_equal(gty_app_split(&f.app, false), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        f.app.input.composing = true;
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_INVALID_STATE);
        check_false(f.app.tab_set.items[0].topology.zoomed); f.app.input.composing = false;
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_OK);
        RECT window;
        check_true(GetWindowRect(f.app.window, &window) != 0);
        uint32_t old_cols = f.app.cols, old_rows = f.app.rows;
        check_true(SetWindowPos(f.app.window, NULL, 0, 0,
            window.right - window.left + 120, window.bottom - window.top + 40,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != 0);
        check_equal(f.app.lifecycle.failure, GTY_OK);
        check_true(f.app.cols > old_cols); check_true(f.app.rows > old_rows);
        check_true(f.app.tab_set.items[0].topology.zoomed); check_equal(f.app.render_layout.count, 1u);
        gty_termio *focused = f.app.termio;
        check_equal(gty_app_close_pane_at(&f.app, 0u, 0u), GTY_OK);
        check_true(f.app.tab_set.items[0].topology.zoomed); check_true(f.app.termio == focused);
        check_equal(gty_app_session_count(&f.app), (size_t)2u);
        check_equal(gty_app_split(&f.app, true), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "tab-blue"), GTY_OK);
        check_false(f.app.tab_set.items[0].topology.zoomed); check_equal(f.app.render_layout.count, 3u);
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_OK);
        check_equal(gty_app_close_pane(&f.app), GTY_OK);
        check_false(f.app.tab_set.items[0].topology.zoomed); check_equal(f.app.render_layout.count, 2u);
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_OK);
        focused = f.app.termio;
        check_equal(gty_render_thread_stop(f.app.render_thread), GTY_OK);
        check_equal(gty_app_toggle_pane_zoom(&f.app), GTY_INVALID_STATE);
        check_true(f.app.tab_set.items[0].topology.zoomed); check_true(f.app.termio == focused);
        check_equal(f.app.render_layout.count, 1u);
        check_equal(gty_app_session_count(&f.app), (size_t)2u);
        check_equal(f.app.lifecycle.failure, GTY_INVALID_STATE);
    }

    it("reports actual production split activation status after a real child has painted") {
        char command[1024];
        int length = fmt(command, sizeof(command), "\"{}\" --tab-session", CLEARTTY_PTY_CHILD_PATH);
        check_true(length > 0 && (size_t)length < sizeof(command));
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_from_v(vstr_from_cstr(command)),INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        f.app.rows = 12u; f.app.cols = 80u;
        f.app.config.surface.rows = 12; f.app.config.surface.cols = 80;
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        for (unsigned split = 0u; split < 3u; ++split) {
            char title[GTY_VT_MAX_TITLE_BYTES + 1u] = {0}; size_t bytes; uint64_t generation;
            ULONGLONG deadline = GetTickCount64() + 3000u;
            do {
                check_equal(gty_termio_copy_title(f.app.termio, title, sizeof(title), &bytes, &generation), GTY_OK);
                if (strcmp(title, "tab-blue") == 0) break;
                Sleep(10u);
            } while (GetTickCount64() < deadline);
            check_equal(title, "tab-blue");
            gty_status status = gty_app_split(&f.app, true);
            info("Split=%u activation=%s first-failure=%s renderer=%s reader=%s", split,
                gty_status_string(status), gty_status_string(f.app.lifecycle.failure),
                gty_status_string(gty_render_thread_last_status(f.app.render_thread)),
                gty_status_string(gty_termio_last_status(f.app.termio)));
            check_equal(status, GTY_OK); check_equal(f.app.lifecycle.failure, GTY_OK);
        }
    }

    for (unsigned visible = 0u; visible < 2u; ++visible) {
    it("routes queued split commands through the production loop with visible=%u", visible) {
        char command[1024];
        int length = fmt(command, sizeof(command), "\"{}\" --tab-session", CLEARTTY_PTY_CHILD_PATH);
        check_true(length > 0 && (size_t)length < sizeof(command));
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_from_v(vstr_from_cstr(command)),INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        f.app.rows = 12u; f.app.cols = 80u;
        f.app.config.surface.rows = 12; f.app.config.surface.cols = 80;
        f.failure = 4u;
        const gty_input_host input_host = {.context = &f.app, .text = gty_app_text,
            .copy = gty_app_copy, .paste = gty_app_paste, .split = gty_app_split};
        check_equal(gty_input_init(&f.app.input, input_host, NULL, 0u), GTY_OK);
        check_equal(gty_input_parse_keys(vstr_from_cstr("F2=split_vertical"), &f.app.input.keys), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        if (visible != 0u)
            check_true(SetWindowPos(f.app.window, HWND_TOPMOST, 0, 0, 0, 0,
                SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW) != 0);
        check_true(SetWindowSubclass(f.app.window, startup_split_driver, 2u, (DWORD_PTR)&f) != 0);
        f.split_deadline = GetTickCount64() + 3000u;
        check_true(SetTimer(f.app.window, 2u, 10u, NULL) != 0u);
        int result = gty_app_run(&f.process);
        info("Queued split result=%d step=%u driver=%s first-failure=%s", result, f.split_step,
            gty_status_string(f.split_driver_status), gty_status_string(f.app.lifecycle.failure));
        check_equal(result, 0); check_equal(f.split_step, 4u); check_equal(f.split_driver_status, GTY_OK);
    }
    }

    }
    group("interaction cases:") {
    it("propagates malformed split state instead of silently hiding palette actions") {
        gty_split_layout saved;
        uint64_t available = UINT64_C(0xabcdef);
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        saved = f.app.tab_set.items[0].topology.split;
        f.app.tab_set.items[0].topology.split.nodes[0].used = false;
        gty_status status = gty_app_palette_available(&f.app, &available);
        f.app.tab_set.items[0].topology.split = saved;
        check_equal(status, GTY_INVALID_DATA);
        check_equal(available, UINT64_C(0xabcdef));
    }

    it("fails a palette timer check and blocks a later command before modal teardown") {
        gty_split_layout saved;
        const gty_input_host input_host = {.context = &f.app, .text = gty_app_text,
            .copy = gty_app_copy, .paste = gty_app_paste, .new_tab = gty_app_new_tab};
        f.failure = 4u;
        check_equal(gty_input_init(&f.app.input, input_host, NULL, 0u), GTY_OK);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_equal(gty_app_command_palette(&f.app), GTY_OK);
        check_not_null(f.app.palette_dialog);
        check_true(SetDlgItemTextW(f.app.palette_dialog, GTY_IDC_PALETTE_FILTER, L"new_tab") != 0);
        check_equal(f.app.palette_result.count, (size_t)1u);
        check_equal(f.app.palette_result.commands[0]->action, GTY_ACTION_NEW_TAB);
        saved = f.app.tab_set.items[0].topology.split;
        f.app.tab_set.items[0].topology.split.nodes[0].used = false;
        (void)SendMessageW(f.app.window, WM_TIMER, 1u, 0);
        f.app.tab_set.items[0].topology.split = saved;
        check_equal(f.app.lifecycle.failure, GTY_INVALID_DATA);
        (void)SendMessageW(f.app.palette_dialog, WM_COMMAND, IDOK, 0);
        check_equal(f.ptys, 1u);
        check_equal(gty_app_components_run(f.process.components), 1);
    }

    it("propagates invalid font queries through pointer hit testing without mutating outputs") {
        uint32_t row = 7u, col = 9u;
        bool hit = true;
        check_equal(gty_app_selection_point(&f.app, 0, &row, &col), GTY_INVALID_ARGUMENT);
        check_equal(row, 7u); check_equal(col, 9u);
        check_equal(gty_app_link_point(&f.app, 0, &row, &col, &hit), GTY_INVALID_ARGUMENT);
        check_equal(row, 7u); check_equal(col, 9u); check_true(hit);
        check_equal(gty_app_ime_position(&f.app), GTY_INVALID_ARGUMENT);
        bool committed = true;
        check_equal(gty_app_activate(&f.app, &f.app.tab_set, NULL, &committed), GTY_INVALID_ARGUMENT);
        check_false(committed);
    }

    it("reports configuration title failures instead of returning success") {
        char long_reason[1024];
        char boundary[GTY_APP_MAX_CONFIG_REASON_BYTES + 1u];
        wchar_t title[192];
        memset(long_reason, 'x', sizeof(long_reason) - 1u); long_reason[sizeof(long_reason) - 1u] = '\0';
        check_equal(gty_app_config_title(&f.app, NULL, 0u), GTY_INVALID_STATE);
        check_equal(gty_app_config_title(&f.app, long_reason, 0u), GTY_CAPACITY_EXCEEDED);
        memset(boundary, 'x', sizeof(boundary) - 1u); boundary[sizeof(boundary) - 1u] = '\0';
        f.app.window = CreateWindowExW(0u, L"STATIC", L"owned title fixture", 0u,
            0, 0, 1, 1, NULL, NULL, f.app.instance, NULL);
        check_not_null(f.app.window);
        check_equal(gty_app_config_title(&f.app, boundary, SIZE_MAX), GTY_OK);
        int length = GetWindowTextW(f.app.window, title, 192);
        check_true(length > GTY_APP_MAX_CONFIG_REASON_BYTES);
        check_equal(title[length - 1], L')');
        check_true(wcsstr(title, L"(line ") != NULL);
    }

    it("stops a composing session when its caret positioning fails") {
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_true(CreateCaret(f.app.window, NULL, 1, 1) != 0);
        check_true(DestroyCaret() != 0);
        f.app.input.composing = true;
        (void)SendMessageW(f.app.window, WM_TIMER, 1u, 0);
        check_equal(f.app.lifecycle.failure, GTY_DEPENDENCY_ERROR);
        check_equal(gty_app_components_run(f.process.components), 1);
    }

    }
    group("startup cases:") {
    for (unsigned cycle = 0u; cycle < 2u; ++cycle) {
    it("loads real include sources and native file identities cycle=%u", cycle) {
        int n = fmt(include_directory, sizeof(include_directory), CLEARTTY_TEST_DUMP_DIR "/includes-\xe4\xb8\xad-{}-{}",
            GetCurrentProcessId(), GetTickCount64());
        check_true(n > 0 && (size_t)n < sizeof(include_directory));
        check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, include_directory, -1, include_root, 1024) > 0);
        check_true(CreateDirectoryW(include_root, NULL) != 0); include_root_created = true;
        check_true(startup_path(include_directory, "sub", include_sub));
        check_true(CreateDirectoryW(include_sub, NULL) != 0); include_sub_created = true;
        const char *names[] = {"root.ini", "sub/child.ini", "sub/font.ttf", "alias.ini"};
        for (unsigned i = 0u; i < 4u; ++i) check_true(startup_path(include_directory, names[i], include_files[i]));
        tstr option_text_1=tstr_format("{}/root.ini", include_directory);
        check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),option_text_1,GTY_CONFIG_MAX_PATH_BYTES,&f.app.config_path),GTY_OK); check_not_null(f.app.config_path.bytes.data);
        if (cycle != 0u) {
            check_true(startup_text(include_files[0], "include=\"alias.ini\"\n")); include_created[0] = true;
            check_true(CreateHardLinkW(include_files[3], include_files[0], NULL) != 0); include_created[3] = true;
            gty_config before = f.app.config;
            stl_allocator config_file_allocator_2 = gty_heap_allocator();
            check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),f.app.config_path.bytes, 1, gty_app_config_reader, &config_file_allocator_2,
                &f.app.config, &f.app.config_source, &f.app.config_error), GTY_INVALID_DATA);
            check_equal(f.app.config_error.kind, GTY_CONFIG_ERROR_INCLUDE_CYCLE);
            check_equal(f.app.config_error.line, (size_t)1u);
            check_true(strcmp(f.app.config_error.token.data, "alias.ini") == 0);
            check_null(f.app.config_source); check_equal(memcmp(&f.app.config, &before, sizeof(before)), 0);
        } else {
            check_true(startup_text(include_files[0], "include=\"sub/child.ini\"\n")); include_created[0] = true;
            const char initial[] = "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfile=\"font.ttf\"\nsize_pt=10\n[surface]\nrows=4\ncols=40\nscrollback_lines=32\n";
            const char changed[] = "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n[font]\nfile=\"font.ttf\"\nsize_pt=14\nfallback_families=SimSun\n[surface]\nrows=4\ncols=40\nscrollback_lines=32\n";
            check_true(startup_text(include_files[1], initial)); include_created[1] = true;
            wchar_t font_path[1024];
            check_true(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, CLEARTTY_PRIMARY_FONT_PATH, -1, font_path, 1024) > 0);
            check_true(CopyFileW(font_path, include_files[2], TRUE) != 0); include_created[2] = true;
            stl_allocator config_file_allocator_3 = gty_heap_allocator();
            check_equal(gty_config_load(gty_heap_allocator(),gty_heap_allocator(),f.app.config_path.bytes, 1, gty_app_config_reader, &config_file_allocator_3,
                &f.app.config, &f.app.config_source, &f.app.config_error), GTY_OK);
            f.failure = 4u;
            check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
            gty_font_metrics initial_metrics, changed_metrics;
            check_equal(gty_font_get_metrics(f.app.font, &initial_metrics), GTY_OK);
            check_true(startup_text(include_files[1], changed));
            check_equal(gty_app_reload_config(&f.app), GTY_OK);
            check_equal(f.app.config.generation, 2); check_equal(f.app.config.font.size_pt, 14.0f);
            bool chinese; check_equal(gty_font_has_codepoint(f.app.font,0x4e2du,&chinese),GTY_OK); check_true(chinese);
            check_equal(gty_font_get_metrics(f.app.font, &changed_metrics), GTY_OK);
            check_greater(changed_metrics.cell_height, initial_metrics.cell_height);
            gty_config_source *committed = f.app.config_source;
            RECT rect; check_true(GetWindowRect(f.app.window, &rect) != 0);
            check_equal(gty_app_dpi_changed(&f.app, 96u, &rect), GTY_OK);
            check_true(f.app.config_source == committed);
            check_true(DeleteFileW(include_files[1]) != 0); include_created[1] = false;
            gty_status status = gty_app_reload_config(&f.app);
            check_equal(status, GTY_IO_ERROR); check_equal(f.app.config.generation, 2);
            check_true(f.app.config_source == committed); check_equal(f.app.config_error.line, (size_t)1u);
            check_true(strcmp(f.app.config_error.token.data, "sub/child.ini") == 0);
            gty_app_input_result(&f.app, status);
            check_equal(gty_app_components_run(f.process.components), 1);
        }
    }
    }

    it("keeps the normally shown surface alive through initial native focus") {
        f.failure = 4u;
        f.app.show = SW_SHOWNORMAL;
        f.app.config.font.file = (vstr){0}; f.app.config.font.family = vstr_from_cstr("SimSun");
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        info("Shown startup failure=%s focus=%p window=%p", gty_status_string(f.app.lifecycle.failure),
            (void *)GetFocus(), (void *)f.app.window);
        check_equal(f.app.lifecycle.failure, GTY_OK);
        check_true(IsWindowVisible(f.app.window) != 0);
        uint64_t frame;
        check_equal(gty_render_thread_request_frame(f.app.render_thread, &frame), GTY_OK);
        check_equal(gty_render_thread_wait_presented(f.app.render_thread, frame, 3000u), GTY_OK);
        check_equal(f.app.lifecycle.failure, GTY_OK);
    }

    for (unsigned chinese_primary = 0u; chinese_primary < 2u; ++chinese_primary) {
    it("renders interactive shell startup with Chinese primary=%u", chinese_primary) {
        f.failure = 4u; f.app.show = SW_SHOWNORMAL; f.inspect_shell_startup = true;
        f.app.config.surface.rows = 30; f.app.rows = 30u;
        f.app.config.surface.cols = 120; f.app.cols = 120u;
        if (chinese_primary != 0u) {
            f.app.config.font.file = (vstr){0}; f.app.config.font.family = vstr_from_cstr("SimSun");
        }
        gty_owned_bytes_destroy(&f.app.command); check_equal(app_fixture_option_take(gty_app_retained_allocator(f.app.process),tstr_from_v(vstr_from_cstr("cmd.exe /d")),INT_MAX,&f.app.command),GTY_OK);
        check_not_null(f.app.command.bytes.data);
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        if (chinese_primary != 0u) check_equal(f.shell_missing, UINT32_C(0));
        info("System shell startup first-uncovered=U+%04X", f.shell_missing);
        uint64_t frame;
        check_equal(gty_render_thread_request_frame(f.app.render_thread, &frame), GTY_OK);
        check_equal(gty_render_thread_wait_presented(f.app.render_thread, frame, 3000u), GTY_OK);
        (void)SendMessageW(f.app.window, WM_TIMER, 1u, 0);
        check_equal(f.app.lifecycle.failure, GTY_OK); check_equal(f.process.control.failure, GTY_OK);
        check_equal(gty_render_thread_last_status(f.app.render_thread), GTY_OK);
    }
    }

    it("prepares a Unicode preedit through the actual native adapter and render owner") {
        f.failure = 4u;
        f.app.config.font.file = (vstr){0}; f.app.config.font.family = vstr_from_cstr("SimSun");
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_equal(startup_wait_title(f.app.termio, "strict-ready"), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_true(CreateCaret(f.app.window, NULL, 1, 1) != 0);
        gty_status status = gty_app_ime_preedit(&f.app, 0x4e2du, CS_INSERTCHAR);
        check_equal(status, GTY_OK);
        check_equal(gty_app_ime_position(&f.app), GTY_OK);
        uint64_t frame;
        check_equal(gty_render_thread_request_frame(f.app.render_thread, &frame), GTY_OK);
        check_equal(gty_render_thread_wait_presented(f.app.render_thread, frame, 3000u), GTY_OK);
        uint32_t row, col, base_row, base_col;
        uint32_t composed_row, composed_col;
        check_equal(gty_session_ime_cursor(gty_app_active_session(&f.app), &composed_row, &composed_col), GTY_OK);
        const uint8_t attrs[2] = {0u, 0u};
        check_equal(gty_session_preedit(gty_app_active_session(&f.app), vstr_from_cstr("\xf0\x9f\x98\x80"), attrs, 2u, 1u), GTY_INVALID_DATA);
        check_equal(gty_session_ime_cursor(gty_app_active_session(&f.app), &row, &col), GTY_OK);
        check_equal(row, composed_row); check_equal(col, composed_col);
        check_equal(gty_termio_cursor(f.app.termio, &base_row, &base_col), GTY_OK);
        (void)SendMessageW(f.app.window, WM_KILLFOCUS, 0u, 0);
        check_equal(gty_session_ime_cursor(gty_app_active_session(&f.app), &row, &col), GTY_OK);
        check_equal(row, base_row); check_equal(col, base_col);
    }
    it("rejects missing IME context without falling through to composition processing") {
        f.failure = 4u;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), GTY_OK);
        check_true(KillTimer(f.app.window, 1u) != 0);
        check_true(CreateCaret(f.app.window, NULL, 1, 1) != 0);
        f.detached_ime = ImmAssociateContext(f.app.window, NULL);
        check_not_null(f.detached_ime);
        gty_status position = gty_app_ime_position(&f.app);
        gty_status result = gty_app_ime_result(&f.app);
        gty_status preedit = gty_app_ime_preedit(&f.app, 0u, GCS_COMPSTR);
        (void)ImmAssociateContext(f.app.window, f.detached_ime); f.detached_ime = NULL;
        check_equal(position, GTY_DEPENDENCY_ERROR);
        check_equal(result, GTY_DEPENDENCY_ERROR);
        check_equal(preedit, GTY_DEPENDENCY_ERROR);
    }

    it("passes committed variable coordinates through the native font factory and rejects bad preparation") {
        check_equal(gty_app_process_prepare(&f.process), GTY_OK);
        gty_config variable = f.app.config;
        f.failure = 4u; f.app.services = factories;
        variable.font.file = (vstr){0}; variable.font.family = vstr_from_cstr("Bahnschrift");
        check_equal(gty_font_axes_parse(vstr_from_cstr("wght:650,wdth:85"), &variable.font.axes), GTY_OK);
        check_equal(gty_app_load_font(&f.app, &variable, f.app.config_source, 144u, &candidate_font), GTY_OK);
        check_not_null(candidate_font); gty_font_destroy(candidate_font); candidate_font = NULL;
        check_equal(gty_font_axes_parse(vstr_from_cstr("XXXX:1"), &variable.font.axes), GTY_OK);
        check_equal(gty_app_load_font(&f.app, &variable, f.app.config_source, 144u, &candidate_font), GTY_INVALID_DATA);
        check_null(candidate_font);
    }

    

    for (unsigned stage = 0u; stage < 5u; ++stage) {
    it("settles native resource owners once for startup stage %u", stage) {
        const gty_status errors[] = {GTY_INVALID_DATA, GTY_OUT_OF_MEMORY, GTY_IO_ERROR,
            GTY_DEPENDENCY_ERROR, GTY_OK};
        WNDCLASSW registered;
        f.failure = stage;
        check_equal(gty_app_components_start(component_owner_allocator(&component_memory,gty_app_retained_allocator(&f.process)),&host, &factories, &f.process.components), errors[stage]);
        if (stage == 4u) {
            check_not_null(f.process.components);
            check_not_null(f.app.render_thread);
            check_not_null(f.app.termio);
            check_equal(gty_app_components_run(f.process.components), 0);
            check_equal(gty_app_components_stop(f.process.components), GTY_OK);
            check_equal(gty_app_components_stop(f.process.components), GTY_OK);
        } else check_null(f.process.components);
        check_equal(f.fonts, 1u);
        check_equal(f.renderers, stage == 0u ? 0u : 1u);
        check_equal(f.ptys, stage <= 1u ? 0u : 1u);
        check_equal(f.closes, 1u);
        check_null(f.app.font); check_null(f.app.renderer);
        check_null(f.app.render_thread); check_null(f.app.termio);
        check_null(f.app.window); check_null(f.app.tab_control);
        check_equal(f.app.tab_set.model.count, (size_t)0u);
        check_equal(f.app.render_layout.count, 0u);
        check_null(f.app.tab_set.storage); check_null(f.app.tab_set.items);
        check_equal(f.app.tab_set.capacity, (size_t)0u);
        check_equal(f.process.window_class, (ATOM)0u);
        if (f.observed_window != NULL) check_false(IsWindow(f.observed_window) != 0);
        check_false(GetClassInfoW(f.app.instance, L"ClearTTY_Surface", &registered) != 0);
        gty_app_components_close_surface(f.process.components);
        check_equal(f.closes, 1u);
    }
    }
    }
}
