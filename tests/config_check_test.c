#include "../src/platform/file_internal.h"
/* Compile the actual private CLI text path into the fixture; retain the
 * subprocess scenarios for the shipped entry point and OS handles. */
#define wmain checker_fixture_entry
#include "../src/apprt/win32/config_check.c"
#undef wmain
#include "bdf_font_fixture.h"
#include "font_style_fixture.h"
#include "allocation_fixture.h"
#include <tinytest.h>
#include <core/fmt.h>
#include <windows.h>
#include <wchar.h>

static tstr directory,ini_path,font_path,key_path,output_path,error_path,configuration,command;
static cleartty_owned_bytes output,errors;
static tstr include_directory,include_path;
static tstr style_paths[3];
static hb_blob_t *blob;
static HANDLE job,process;
static cleartty_config_source *loaded_source;
static app_font_assets prepared;
static cleartty_font *prepared_font;
static allocation_probe prepared_memory,report_memory;
static HANDLE report_sink;
static wchar_t wide[32768];
static bool check_wide(const char *text) {
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,wide,32768) > 0;
}
static bool check_write_file(const char *path,vstr text) {
    if (!check_wide(path)) return false;
    HANDLE handle = CreateFileW(wide,GENERIC_WRITE,0u,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD count = 0u; bool ok = WriteFile(handle,text.data,(DWORD)text.len,&count,NULL) != 0 && count == text.len;
    if (!CloseHandle(handle)) ok = false;
    return ok;
}
static bool check_write_styles(void) {
    for (unsigned i = 0u; i < 3u; ++i) {
        style_paths[i] = tstr_format("{}/style{}.bdf",directory,i);
        if (style_paths[i] == NULL) return false;
        hb_blob_t *face = test_style_font(i+1u,false);
        if (face == NULL) return false;
        unsigned length; const char *bytes = hb_blob_get_data(face,&length);
        bool ok = check_write_file(style_paths[i],vstr_from_buf(bytes,length));
        hb_blob_destroy(face); if (!ok) return false;
    }
    tstr changed = tstr_format("{}[font]\nbold_file=style0.bdf\nitalic_file=style1.bdf\nbold_italic_file=style2.bdf\n",configuration);
    if (changed == NULL) return false;
    bool ok = check_write_file(ini_path,tstr_to_v(changed)); tstr_free(changed); return ok;
}
static bool check_run(const char *arguments,DWORD *code) {
    SECURITY_ATTRIBUTES security = {sizeof(security),NULL,TRUE};
    HANDLE input = INVALID_HANDLE_VALUE,out = INVALID_HANDLE_VALUE,err = INVALID_HANDLE_VALUE;
    PROCESS_INFORMATION child = {0}; bool ok = false; const char *phase = "job";
    job = CreateJobObjectW(NULL,NULL); if (job == NULL) goto cleanup;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {0}; limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limit,sizeof(limit))) goto cleanup;
    if (!check_wide(output_path)) goto cleanup;
    out = CreateFileW(wide,GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if (!check_wide(error_path)) goto cleanup;
    err = CreateFileW(wide,GENERIC_WRITE,FILE_SHARE_READ,&security,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    input = CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,OPEN_EXISTING,0u,NULL);
    if (out == INVALID_HANDLE_VALUE || err == INVALID_HANDLE_VALUE || input == INVALID_HANDLE_VALUE) goto cleanup;
    command = tstr_format("\"{}\" {}",CLEARTTY_CONFIG_CHECK_PATH,arguments);
    if (command == NULL || !check_wide(command)) goto cleanup;
    STARTUPINFOW startup = {0}; startup.cb = sizeof(startup); startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input; startup.hStdOutput = out; startup.hStdError = err;
    phase = "create";
    if (!CreateProcessW(NULL,wide,NULL,NULL,TRUE,DETACHED_PROCESS|CREATE_SUSPENDED,NULL,NULL,&startup,&child)) goto cleanup;
    process = child.hProcess;
    phase = "assign/resume";
    if (!AssignProcessToJobObject(job,process) || ResumeThread(child.hThread) == (DWORD)-1) goto cleanup;
    phase = "wait";
    if (WaitForSingleObject(process,20000u) != WAIT_OBJECT_0 || !GetExitCodeProcess(process,code)) goto cleanup;
    info("checker exit=%lu",(unsigned long)*code);
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting;
    phase = "accounting";
    if (!QueryInformationJobObject(job,JobObjectBasicAccountingInformation,&accounting,sizeof(accounting),NULL)) goto cleanup;
    info("checker job processes=%lu",(unsigned long)accounting.TotalProcesses);
    if (accounting.TotalProcesses != 1u) goto cleanup;
    ok = true;
cleanup:
    if (!ok) info("checker failed phase=%s native=%lu",phase,(unsigned long)GetLastError());
    if (child.hThread != NULL) (void)CloseHandle(child.hThread);
    if (input != INVALID_HANDLE_VALUE) (void)CloseHandle(input);
    if (out != INVALID_HANDLE_VALUE) (void)CloseHandle(out);
    if (err != INVALID_HANDLE_VALUE) (void)CloseHandle(err);
    if (job != NULL) { (void)CloseHandle(job); job = NULL; }
    if (process != NULL) { (void)WaitForSingleObject(process,5000u); (void)CloseHandle(process); process = NULL; }
    if (ok) {
        cleartty_status a = read_regular_file(cleartty_heap_allocator(),output_path,256u*1024u,&output);
        cleartty_status b = read_regular_file(cleartty_heap_allocator(),error_path,256u*1024u,&errors);
        info("checker captured output=%d errors=%d",(int)a,(int)b);
        ok = a == CLEARTTY_OK && b == CLEARTTY_OK;
        if (ok && *code != 0u && errors.bytes.len != 0u) info("checker stderr=%s",errors.bytes.data);
    }
    return ok;
}
static tstr check_arguments(const char *extra) {
    return tstr_format("--config \"{}\" --dpi 96 {}",ini_path,extra);
}
suite("configuration preflight executable") {
    static tstr arguments;
    before_each() {
        directory = tstr_format("{}/check-{}-{}-中文",CLEARTTY_TEST_DUMP_DIR,GetCurrentProcessId(),GetTickCount64()); check_not_null(directory);
        check_true(check_wide(directory)); check_true(CreateDirectoryW(wide,NULL) != 0);
        ini_path = tstr_format("{}/设置.ini",directory); font_path = tstr_format("{}/主字体.bdf",directory);
        key_path = tstr_format("{}/bindings.keys",directory); output_path = tstr_format("{}/stdout.txt",directory); error_path = tstr_format("{}/stderr.txt",directory);
        check_not_null(ini_path); check_not_null(font_path); check_not_null(key_path); check_not_null(output_path); check_not_null(error_path);
        blob = test_bdf_font(TEST_BDF_REGULAR); check_not_null(blob); unsigned length; const char *bytes = hb_blob_get_data(blob,&length);
        tstr primary = tstr_new_len(bytes,length); check_not_null(primary);
        char *chinese = strstr(primary,"ENCODING 19968"); check_not_null(chinese); chinese[13] = '9';
        check_true(check_write_file(font_path,tstr_to_v(primary))); tstr_free(primary);
        configuration = tstr_dup("[app]\ncommand=cmd.exe /d /c exit 79\nkeybinds=bindings.keys\n"
            "[font]\nfile=主字体.bdf\nsize_pt=12\nfallback_families=none\n[renderer]\natlas_size=512\n"
            "[limits]\nwindows_max=10\nsessions_max=128\ntabs_max=128\nruntime_threads_max=267\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n");
        check_not_null(configuration); check_true(check_write_file(ini_path,tstr_to_v(configuration)));
        check_true(check_write_file(key_path,vstr_from_cstr("Ctrl+Shift+V = paste\n")));
    }
    after_each() {
        cleartty_font_destroy(prepared_font); prepared_font = NULL;
        if (report_sink!=NULL) { check_true(CloseHandle(report_sink)!=0); report_sink=NULL; }
        check_equal(report_memory.used,(size_t)0u); check_equal(report_memory.live,(size_t)0u);
        app_font_assets_destroy(&prepared);
        cleartty_config_source_destroy(loaded_source); loaded_source = NULL;
        check_equal(prepared_memory.used,(size_t)0u); check_equal(prepared_memory.live,(size_t)0u);
        if (job != NULL) { (void)CloseHandle(job); job = NULL; }
        if (process != NULL) { (void)CloseHandle(process); process = NULL; }
        for (unsigned i = 0u; i < 3u; ++i) if (style_paths[i] != NULL) {
            check_true(check_wide(style_paths[i])); check_true(DeleteFileW(wide) != 0);
            tstr_free(style_paths[i]); style_paths[i] = NULL;
        }
        const tstr paths[] = {ini_path,font_path,key_path,output_path,error_path,include_path};
        for (size_t i = 0u; i < sizeof(paths)/sizeof(*paths); ++i) if (paths[i] != NULL && check_wide(paths[i])) {
            if (!DeleteFileW(wide)) check_equal(GetLastError(),(DWORD)ERROR_FILE_NOT_FOUND);
        }
        if (include_directory != NULL) { check_true(check_wide(include_directory)); check_true(RemoveDirectoryW(wide) != 0); }
        if (directory != NULL) { check_true(check_wide(directory)); check_true(RemoveDirectoryW(wide) != 0); }
        tstr_free(directory); tstr_free(ini_path); tstr_free(font_path); tstr_free(key_path); tstr_free(output_path); tstr_free(error_path);
        directory = ini_path = font_path = key_path = output_path = error_path = NULL;
        tstr_free(include_directory); tstr_free(include_path); include_directory = include_path = NULL;
        tstr_free(configuration); cleartty_owned_bytes_destroy(&output); cleartty_owned_bytes_destroy(&errors); tstr_free(command); tstr_free(arguments);
        configuration = command = arguments = NULL; hb_blob_destroy(blob); blob = NULL;
    }
    it("prints help without opening a session") {
        DWORD code; check_true(check_run("--help",&code)); check_equal(code,(DWORD)0u);
        check_not_null(strstr(output.bytes.data,"Usage: cleartty-config")); check_equal(errors.bytes.len,(size_t)0u);
    }
    it("rolls back every selected asset allocation and keeps constructed fonts independent") {
        check_true(check_write_styles());
        cleartty_config config; cleartty_config_diagnostic diagnostic = {0}; stl_allocator heap = cleartty_heap_allocator();
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),tstr_to_v(ini_path),1,app_config_reader,&heap,&config,&loaded_source,&diagnostic),CLEARTTY_OK);
        prepared_memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_equal(app_font_prepare(allocation_probe_allocator(&prepared_memory),&config,loaded_source,96u,&prepared),CLEARTTY_OK);
        size_t retained=prepared.primary_path.bytes.len+1u;
        check_true(prepared.primary_path.allocator.context==&prepared_memory);
        check_equal(prepared.primary_path.bytes.data[prepared.primary_path.bytes.len],'\0');
        for (size_t i=0u;i<CLEARTTY_FONT_CHAIN_MAX;++i) if (prepared.items[i].bytes.data!=NULL) retained+=prepared.items[i].bytes.len+1u;
        for (size_t i=0u;i<3u;++i) {
            check_true(prepared.style_paths[i].allocator.context==&prepared_memory);
            check_equal(prepared.style_paths[i].bytes.data[prepared.style_paths[i].bytes.len],'\0');
            retained+=prepared.style_paths[i].bytes.len+1u+prepared.styled[i].bytes.len+1u;
        }
        check_equal(prepared_memory.used,retained);
        size_t calls = prepared_memory.calls; check_true(calls > 0u); app_font_assets_destroy(&prepared);
        check_equal(prepared_memory.used,(size_t)0u);
        for (unsigned failure = 0u; failure < 2u; ++failure) for (size_t point = 1u; point <= calls; ++point) {
            prepared_memory = (allocation_probe){.limit=SIZE_MAX,.fail_at=point,
                .failure=failure ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY};
            check_equal(app_font_prepare(allocation_probe_allocator(&prepared_memory),&config,loaded_source,96u,&prepared),
                failure ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
            check_equal(prepared.request.source_count,(size_t)0u); check_null(prepared.primary_path.bytes.data);
            check_equal(prepared_memory.used,(size_t)0u); check_equal(prepared_memory.live,(size_t)0u);
        }
        prepared_memory = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_equal(app_font_prepare(allocation_probe_allocator(&prepared_memory),&config,loaded_source,96u,&prepared),CLEARTTY_OK);
        check_equal(app_font_create(&prepared.request,&prepared_font),CLEARTTY_OK);
        app_font_assets_destroy(&prepared); cleartty_config_source_destroy(loaded_source); loaded_source = NULL;
        const uint32_t letter = 'A'; cleartty_grapheme_view view = {&letter,1u}; size_t slot;
        check_equal(cleartty_font_resolve_grapheme(prepared_font,view,&slot),CLEARTTY_OK); check_equal(slot,(size_t)0u);
        size_t atlas_count; check_equal(cleartty_font_get_atlas_count(prepared_font,&atlas_count),CLEARTTY_OK); check_equal(atlas_count,(size_t)4u);
    }
    it("releases every selected full report allocation on native output refusal") {
        check_true(check_write_styles()); cleartty_config config; cleartty_config_diagnostic diagnostic={0}; stl_allocator heap=cleartty_heap_allocator();
        check_equal(cleartty_config_load(heap,heap,tstr_to_v(ini_path),1,app_config_reader,&heap,&config,&loaded_source,&diagnostic),CLEARTTY_OK);
        prepared_memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_equal(app_font_prepare(allocation_probe_allocator(&prepared_memory),&config,loaded_source,96u,&prepared),CLEARTTY_OK);
        check_equal(app_font_create(&prepared.request,&prepared_font),CLEARTTY_OK);
        report_sink=CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0u,NULL);
        check_true(report_sink!=INVALID_HANDLE_VALUE);
        report_memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_output report={.handle=report_sink,.allocator=allocation_probe_allocator(&report_memory)};
        check_equal(check_report(&report,&config,loaded_source,&prepared,prepared_font,96u),CLEARTTY_OK);
        size_t calls=report_memory.calls; check_greater(calls,(size_t)0u); check_less_equal(calls,(size_t)64u);
        check_equal(report_memory.used,(size_t)0u); size_t prefix[64]={0};
        for (unsigned capacity=0u;capacity<2u;++capacity) for (size_t point=1u;point<=calls;++point) {
            report_memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            report.bytes=0u;
            check_equal(check_report(&report,&config,loaded_source,&prepared,prepared_font,96u),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_equal(report_memory.calls,point); check_equal(report_memory.used,(size_t)0u); check_equal(report_memory.live,(size_t)0u);
            if (capacity==0u) prefix[point-1u]=report.bytes;
            else check_equal(report.bytes,prefix[point-1u]);
        }
    }
    it("constructs and reports all three explicitly configured physical style files") {
        check_true(check_write_styles());
        arguments = check_arguments("--text A"); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)0u);
        check_not_null(strstr(output.bytes.data,"Font[1] style=bold")); check_not_null(strstr(output.bytes.data,"Font[2] style=italic"));
        check_not_null(strstr(output.bytes.data,"Font[3] style=bold-italic")); check_equal(errors.bytes.len,(size_t)0u);
    }
    it("reports explicitly enabled OSC52 permissions without starting native clipboard or shell access") {
        tstr changed = tstr_format("{}[clipboard]\nosc52_read=true\nosc52_write=true\n",configuration); check_not_null(changed);
        check_true(check_write_file(ini_path,tstr_to_v(changed))); tstr_free(changed);
        arguments = check_arguments(""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)0u);
        check_not_null(strstr(output.bytes.data,"clipboard.osc52_read=true")); check_not_null(strstr(output.bytes.data,"clipboard.osc52_write=true"));
        check_equal(errors.bytes.len,(size_t)0u);
    }
    it("reports the validated hint catalogue selected from its INI source") {
        tstr changed=tstr_format("{}[hint.copy]\nsource=hyperlink\naction=copy\ntarget=0\nalphabet=ab\nmatches=64\n",configuration);check_not_null(changed);
        check_true(check_write_file(ini_path,tstr_to_v(changed)));tstr_free(changed);
        arguments=check_arguments("");check_not_null(arguments);DWORD code;
        check_true(check_run(arguments,&code));check_equal(code,(DWORD)0u);check_not_null(strstr(output.bytes.data,"hints: 1"));
        check_equal(errors.bytes.len,(size_t)0u);
    }
    it("rejects a missing configured hint executable before font construction or any launch") {
        tstr changed=tstr_format("{}[hint.command]\nsource=hyperlink\naction=command\ntarget=0\nalphabet=ab\nmatches=64\nexecutable=C:/__cleartty_no_such__/editor.exe\n",configuration);check_not_null(changed);
        check_true(check_write_file(ini_path,tstr_to_v(changed)));tstr_free(changed);
        arguments=check_arguments("");check_not_null(arguments);DWORD code;
        check_true(check_run(arguments,&code));check_equal(code,(DWORD)1u);check_equal(output.bytes.len,(size_t)0u);
        check_not_null(strstr(errors.bytes.data,"hint commands:"));check_not_null(strstr(errors.bytes.data,"command"));
    }
    for (unsigned invalid = 0u; invalid < 3u; ++invalid) {
    it("rejects explicit style-file errors instead of substituting regular invalid=%u",invalid) {
        const char *bad[] = {"[font]\nitalic_file=主字体.bdf\n","[font]\nbold_file=missing.bdf\n","[font]\nbold_file=主字体.bdf\n"};
        tstr changed = tstr_format("{}{}",configuration,bad[invalid]); check_not_null(changed);
        check_true(check_write_file(ini_path,tstr_to_v(changed))); tstr_free(changed);
        arguments = check_arguments(""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)1u); check_equal(output.bytes.len,(size_t)0u);
        check_not_null(strstr(errors.bytes.data,invalid == 0u ? "font construction:" : "font assets:"));
    }
    }
    it("loads Unicode paths and reports configured resources and font construction") {
        arguments = check_arguments(""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)0u);
        check_not_null(strstr(output.bytes.data,"设置.ini")); check_not_null(strstr(output.bytes.data,"主字体.bdf"));
        check_not_null(strstr(output.bytes.data,"limits.sessions_max=128")); check_not_null(strstr(output.bytes.data,"font pixels: 16"));
        check_not_null(strstr(output.bytes.data,"Font[0] file=")); check_equal(errors.bytes.len,(size_t)0u);
        check_not_null(strstr(output.bytes.data,"clipboard.osc52_read=false")); check_not_null(strstr(output.bytes.data,"clipboard.osc52_write=false"));
    }
    it("reports the selected primary face for complete graphemes") {
        arguments = check_arguments("--text \"A\""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)0u);
        check_not_null(strstr(output.bytes.data,"U+0041 -> font[0]")); check_not_null(strstr(output.bytes.data,"Coverage: 1/1 graphemes"));
    }
    it("resolves a font path against its defining included file") {
        include_directory = tstr_format("{}/definitions",directory); check_not_null(include_directory);
        check_true(check_wide(include_directory)); check_true(CreateDirectoryW(wide,NULL) != 0);
        include_path = tstr_format("{}/font.ini",include_directory); check_not_null(include_path);
        check_true(check_write_file(include_path,vstr_from_cstr("[font]\nfile=../主字体.bdf\n")));
        tstr changed = tstr_format("{}include=definitions/font.ini\n",configuration); check_not_null(changed);
        check_true(check_write_file(ini_path,tstr_to_v(changed))); tstr_free(changed);
        arguments = check_arguments("--text A"); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)0u);
        check_not_null(strstr(output.bytes.data,"Sources: 2")); check_not_null(strstr(output.bytes.data,"U+0041 -> font[0]"));
    }
    it("reports missing coverage as exit2 while successful configuration remains usable") {
        arguments = check_arguments("--text \"一\""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)2u);
        check_not_null(strstr(output.bytes.data,"U+4E00 -> MISSING")); check_not_null(strstr(output.bytes.data,"Coverage: 0/1 graphemes"));
        check_equal(errors.bytes.len,(size_t)0u);
    }
    it("selects the explicitly configured CJK family for the complete cluster") {
        tstr append = tstr_format("{}[font]\nfallback_families=SimSun\n[renderer]\natlas_size=4096\n",configuration); check_not_null(append);
        check_true(check_write_file(ini_path,tstr_to_v(append))); tstr_free(append);
        arguments = check_arguments("--text \"A一\""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)0u);
        check_not_null(strstr(output.bytes.data,"Font[1] family=SimSun")); check_not_null(strstr(output.bytes.data,"U+4E00 -> font[1]"));
        check_not_null(strstr(output.bytes.data,"Coverage: 2/2 graphemes"));
    }
    const char *bad_arguments[] = {"","--config","--dpi 0","--dpi 4294967296","--unknown","--help --dpi 96"};
    for (size_t i = 0u; i < sizeof(bad_arguments)/sizeof(*bad_arguments); ++i) {
    it("rejects malformed arguments case=%zu",i) {
        DWORD code; check_true(check_run(bad_arguments[i],&code)); check_equal(code,(DWORD)1u);
        check_not_null(strstr(errors.bytes.data,"arguments:")); check_equal(output.bytes.len,(size_t)0u);
    }
    }
    const char *bad_fields[] = {"[limits]\nwindows_max=0\n","[font]\nfallback_families=NotInstalled_ClearTTY_Test\n","[font]\nfile=missing.ttf\n"};
    for (size_t i = 0u; i < 3u; ++i) {
    it("rejects invalid limits or unresolved explicit fonts case=%zu",i) {
        tstr changed = tstr_format("{}{}",configuration,bad_fields[i]); check_not_null(changed);
        check_true(check_write_file(ini_path,tstr_to_v(changed))); tstr_free(changed);
        arguments = check_arguments(""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)1u); check_true(errors.bytes.len > 0u);
        check_equal(output.bytes.len,(size_t)0u);
    }
    }
    it("requires every configured startup quota even when the INI parser accepts a partial source") {
        check_true(check_write_file(ini_path,vstr_from_cstr("[app]\ncommand=cmd.exe\n[font]\nfamily=SimSun\n")));
        arguments = check_arguments(""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)1u); check_not_null(strstr(errors.bytes.data,"resource limits:"));
    }
    it("rejects an invalid keybinding before loading fonts") {
        check_true(check_write_file(key_path,vstr_from_cstr("NotAKey = paste\n")));
        arguments = check_arguments(""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)1u); check_not_null(strstr(errors.bytes.data,"keybindings:"));
    }
    it("bounds text grapheme count before reading the configuration") {
        tstr text = tstr_new_len(NULL,257u); check_not_null(text); memset(text,'A',257u);
        arguments = check_arguments(""); check_not_null(arguments);
        tstr full = tstr_format("{} --text \"{}\"",arguments,text); check_not_null(full); tstr_free(arguments); arguments = full; tstr_free(text);
        DWORD code; check_true(check_run(arguments,&code)); check_equal(code,(DWORD)1u); check_not_null(strstr(errors.bytes.data,"coverage input:"));
    }
    it("bounds the scalar count inside one combining grapheme") {
        arguments = check_arguments("--text \"Á́́́́́́́́́́́́́́́\""); check_not_null(arguments); DWORD code;
        check_true(check_run(arguments,&code)); check_equal(code,(DWORD)1u); check_not_null(strstr(errors.bytes.data,"coverage input:"));
    }
    it("rejects excess UTF8 bytes before allocating the converted argument or loading fonts") {
        tstr text = tstr_new_len(NULL,4097u); check_not_null(text); memset(text,'A',4097u);
        arguments = tstr_format("--config \"{}\" --dpi 96 --text \"{}\"",ini_path,text); tstr_free(text); check_not_null(arguments);
        DWORD code; check_true(check_run(arguments,&code)); check_equal(code,(DWORD)1u);
        check_not_null(strstr(errors.bytes.data,"arguments:")); check_equal(output.bytes.len,(size_t)0u);
    }
}


suite("config checker selected text resources") {
    static allocation_probe memory;
    static cleartty_owned_bytes argument;
    static check_output report;
    static HANDLE input_pipe,output_pipe;
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_true(CreatePipe(&input_pipe,&output_pipe,NULL,0u)!=0);
        report=(check_output){.handle=output_pipe,.allocator=allocation_probe_allocator(&memory)};
    }
    after_each() {
        cleartty_owned_bytes_destroy(&argument);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        if (input_pipe!=NULL) { check_true(CloseHandle(input_pipe)!=0); input_pipe=NULL; }
        if (output_pipe!=NULL) { check_true(CloseHandle(output_pipe)!=0); output_pipe=NULL; }
    }
    it("writes the exact fixed-schema Unicode line from borrowed nonterminated fields") {
        const char input[]="\xe4\xb8\xad\xf0\x9f\x98\x80suffix"; vstr field=vstr_from_buf(input,7u);
        check_equal(check_line(&report,4u,"[{}]\r\n",&field,1u),CLEARTTY_OK);
        char actual[64]; DWORD bytes;
        check_true(ReadFile(input_pipe,actual,sizeof(actual),&bytes,NULL)!=0);
        const char expected[]="[\xe4\xb8\xad\xf0\x9f\x98\x80]\r\n";
        check_equal(bytes,(DWORD)(sizeof(expected)-1u)); check_equal(actual,expected,sizeof(expected)-1u);
        check_equal(report.bytes,sizeof(expected)-1u); check_equal(memory.peak,sizeof(expected)); check_equal(memory.calls,(size_t)1u);
    }
    it("keeps UINT64 maximum decimal report values exact") {
        check_equal(check_limit_line(&report,"limits.max",UINT64_MAX),CLEARTTY_OK);
        char actual[64]; DWORD bytes; const char expected[]="limits.max=18446744073709551615\r\n";
        check_true(ReadFile(input_pipe,actual,sizeof(actual),&bytes,NULL)!=0);
        check_equal(bytes,(DWORD)(sizeof(expected)-1u)); check_equal(actual,expected,sizeof(expected)-1u);
    }
    for (unsigned console=0u;console<2u;++console) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=(console?2u:1u);++point) {
    it("propagates each formatted line and native wide-buffer refusal console=%u capacity=%u point=%zu",console,capacity,point) {
        memory.fail_at=point; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY; report.console=console!=0u;
        const vstr field=vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80");
        check_equal(check_line(&report,4u,"[{}]\r\n",&field,1u),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls,point); check_equal(report.bytes,(size_t)0u);
        DWORD available; check_true(PeekNamedPipe(input_pipe,NULL,0u,NULL,&available,NULL)!=0); check_equal(available,(DWORD)0u);
    }
    }
    }
    }
    it("charges UTF8 and UTF16 together and retires both after a real console handle error") {
        report.console=true; const vstr field=vstr_from_cstr("\xe4\xb8\xad\xf0\x9f\x98\x80");
        /* A pipe cannot accept WriteConsoleW. It would accept a forbidden byte
         * retry, so inspect the real pipe as well as the error and byte charge. */
        check_equal(check_line(&report,4u,"[{}]\r\n",&field,1u),CLEARTTY_IO_ERROR);
        check_equal(memory.calls,(size_t)2u); check_equal(memory.peak,(size_t)26u); check_equal(report.bytes,(size_t)0u);
        DWORD available; check_true(PeekNamedPipe(input_pipe,NULL,0u,NULL,&available,NULL)!=0); check_equal(available,(DWORD)0u);
    }
    it("refuses a full logical line before allocation or a partial write") {
        report.bytes=CHECK_REPORT_BYTES-10u; const vstr field=vstr_from_cstr("1234567");
        check_equal(check_line(&report,4u,"[{}]\r\n",&field,1u),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)0u); check_equal(report.bytes,(size_t)CHECK_REPORT_BYTES-10u);
        DWORD available; check_true(PeekNamedPipe(input_pipe,NULL,0u,NULL,&available,NULL)!=0); check_equal(available,(DWORD)0u);
    }
    it("admits exactly the cumulative report maximum without allocating a literal") {
        report.bytes=CHECK_REPORT_BYTES-5u;
        check_equal(check_emit(&report,vstr_from_cstr("hello")),CLEARTTY_OK); check_equal(report.bytes,(size_t)CHECK_REPORT_BYTES);
        check_equal(check_emit(&report,vstr_from_cstr("!")),CLEARTTY_CAPACITY_EXCEEDED); check_equal(memory.calls,(size_t)0u);
        char actual[16]; DWORD bytes; check_true(ReadFile(input_pipe,actual,sizeof(actual),&bytes,NULL)!=0);
        check_equal(bytes,(DWORD)5u); check_equal(actual,"hello",5u);
    }
    it("propagates byte-write failure with the logical count unchanged") {
        report.handle=INVALID_HANDLE_VALUE;
        check_equal(check_emit(&report,vstr_from_cstr("borrowed")),CLEARTTY_IO_ERROR);
        check_equal(report.bytes,(size_t)0u); check_equal(memory.calls,(size_t)0u);
    }
    it("rejects invalid borrowed output views descriptors and report state before IO") {
        vstr invalid={.data=NULL,.len=1u};
        check_equal(check_emit(&report,invalid),CLEARTTY_INVALID_ARGUMENT);
        report.allocator=(stl_allocator){0}; check_equal(check_emit(&report,vstr_from_cstr("x")),CLEARTTY_INVALID_ARGUMENT);
        report.allocator=allocation_probe_allocator(&memory); report.bytes=CHECK_REPORT_BYTES+1u;
        check_equal(check_emit(&report,vstr_from_cstr("x")),CLEARTTY_INVALID_STATE);
        check_equal(check_line(&report,0u,"x",NULL,0u),CLEARTTY_INVALID_STATE); check_equal(memory.calls,(size_t)0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates selected nonempty CLI argument refusal capacity=%u",capacity) {
        memory.fail_at=1u; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(check_argument(report.allocator,L"\x4e2d\xd83d\xde00",7u,&argument),capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_true(owned_bytes_empty(&argument)); check_equal(memory.calls,(size_t)1u);
    }
    }
    it("rejects empty malformed or oversized CLI arguments and preserves an occupied owner") {
        check_equal(check_argument(report.allocator,L"",10u,&argument),CLEARTTY_INVALID_DATA);
        check_true(owned_bytes_empty(&argument)); check_equal(memory.used,(size_t)0u);
        check_equal(check_argument(report.allocator,L"\xd800",10u,&argument),CLEARTTY_INVALID_DATA);
        check_equal(check_argument(report.allocator,L"\x4e2d",2u,&argument),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(memory.calls,(size_t)0u);
        check_equal(check_argument(report.allocator,L"kept",4u,&argument),CLEARTTY_OK);
        const char *before=argument.bytes.data;
        check_equal(check_argument(report.allocator,L"other",5u,&argument),CLEARTTY_INVALID_STATE);
        check_true(argument.bytes.data==before); check_equal(argument.bytes.data,"kept");
    }
}
