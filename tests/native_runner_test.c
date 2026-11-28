#include <tinytest.h>
#include <core/tstr.h>
#include <core/fmt.h>
#include <windows.h>

static char *output_path, *error_path, *report_path, *output, *errors, *report;
static tstr command;
static HANDLE job, process;
static bool assigned;

static bool runner_path(const char *path, wchar_t *wide) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, 32768) > 0;
}

/* One synchronous fixture child, no shell. Only these three temporary streams
 * are inherited. The suspended child is assigned before it can execute tests. */
static bool runner_execute(const char *arguments, unsigned failed_stream, DWORD *code) {
    SECURITY_ATTRIBUTES security = {sizeof(security), NULL, TRUE};
    HANDLE input = INVALID_HANDLE_VALUE, out = INVALID_HANDLE_VALUE, err = INVALID_HANDLE_VALUE;
    PROCESS_INFORMATION child = {0}; wchar_t wide[32768]; bool ok = false;
    LPPROC_THREAD_ATTRIBUTE_LIST attributes = NULL; bool attributes_live = false;
    job = CreateJobObjectW(NULL, NULL);
    if (job == NULL) goto cleanup;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) goto cleanup;
    if (!runner_path(output_path, wide)) goto cleanup;
    out = CreateFileW(wide, failed_stream == 1u ? GENERIC_READ : GENERIC_WRITE,
        FILE_SHARE_READ, &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (!runner_path(error_path, wide)) goto cleanup;
    err = CreateFileW(wide, failed_stream == 2u ? GENERIC_READ : GENERIC_WRITE,
        FILE_SHARE_READ, &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &security, OPEN_EXISTING, 0u, NULL);
    if (out == INVALID_HANDLE_VALUE || err == INVALID_HANDLE_VALUE || input == INVALID_HANDLE_VALUE) goto cleanup;
    command = tstr_format("\"{}\" {} --junit \"{}\"", CLEARTTY_NATIVE_RUNNER_FIXTURE, arguments, report_path);
    if (command == NULL || !runner_path(command, wide)) goto cleanup;
    SIZE_T attribute_bytes = 0u;
    (void)InitializeProcThreadAttributeList(NULL, 1u, 0u, &attribute_bytes);
    if (attribute_bytes == 0u) goto cleanup;
    attributes = malloc(attribute_bytes); if (attributes == NULL) goto cleanup;
    if (!InitializeProcThreadAttributeList(attributes, 1u, 0u, &attribute_bytes)) goto cleanup;
    attributes_live = true;
    HANDLE inherited[] = {input, out, err};
    if (!UpdateProcThreadAttribute(attributes, 0u, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        inherited, sizeof(inherited), NULL, NULL)) goto cleanup;
    STARTUPINFOEXW startup = {0}; startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input; startup.StartupInfo.hStdOutput = out; startup.StartupInfo.hStdError = err;
    startup.lpAttributeList = attributes;
    if (!CreateProcessW(NULL, wide, NULL, NULL, TRUE,
        EXTENDED_STARTUPINFO_PRESENT | DETACHED_PROCESS | CREATE_SUSPENDED,
        NULL, NULL, &startup.StartupInfo, &child)) goto cleanup;
    process = child.hProcess;
    if (!AssignProcessToJobObject(job, process)) goto cleanup;
    assigned = true;
    if (ResumeThread(child.hThread) == (DWORD)-1 ||
        WaitForSingleObject(process, 10000u) != WAIT_OBJECT_0 || !GetExitCodeProcess(process, code)) goto cleanup;
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting;
    if (!QueryInformationJobObject(job, JobObjectBasicAccountingInformation,
        &accounting, sizeof(accounting), NULL) || accounting.TotalProcesses != 1u) goto cleanup;
    ok = true;
cleanup:
    if (!ok) info("native runner fixture failed, Win32=%lu", (unsigned long)GetLastError());
    if (attributes_live) DeleteProcThreadAttributeList(attributes);
    free(attributes);
    if (child.hThread != NULL) (void)CloseHandle(child.hThread);
    if (input != INVALID_HANDLE_VALUE) (void)CloseHandle(input);
    if (out != INVALID_HANDLE_VALUE) (void)CloseHandle(out);
    if (err != INVALID_HANDLE_VALUE) (void)CloseHandle(err);
    if (process != NULL && !assigned) (void)TerminateProcess(process, ERROR_PROCESS_ABORTED);
    if (job != NULL) { (void)CloseHandle(job); job = NULL; }
    if (process != NULL) {
        if (WaitForSingleObject(process, 5000u) != WAIT_OBJECT_0) ok = false;
        (void)CloseHandle(process); process = NULL;
    }
    assigned = false;
    if (ok) {
        output = tt_read_file(output_path, NULL); errors = tt_read_file(error_path, NULL);
        report = tt_read_file(report_path, NULL);
        ok = output != NULL && errors != NULL && report != NULL;
    }
    return ok;
}

suite("native test runner completion") {
    before_each() {
        output_path = tt_make_temp_file("cleartty-runner-", ".out"); check_not_null(output_path);
        error_path = tt_make_temp_file("cleartty-runner-", ".err"); check_not_null(error_path);
        report_path = tt_make_temp_file("cleartty-runner-", ".xml"); check_not_null(report_path);
    }
    after_each() {
        if (process != NULL && !assigned) (void)TerminateProcess(process, ERROR_PROCESS_ABORTED);
        if (job != NULL) { check_true(CloseHandle(job) != 0); job = NULL; }
        if (process != NULL) {
            check_equal(WaitForSingleObject(process, 5000u), (DWORD)WAIT_OBJECT_0);
            check_true(CloseHandle(process) != 0); process = NULL;
        }
        assigned = false;
        if (output_path != NULL) { check_equal(tt_remove_file(output_path), 0); free(output_path); output_path = NULL; }
        if (error_path != NULL) { check_equal(tt_remove_file(error_path), 0); free(error_path); error_path = NULL; }
        if (report_path != NULL) { check_equal(tt_remove_file(report_path), 0); free(report_path); report_path = NULL; }
        free(output); output = NULL; free(errors); errors = NULL; free(report); report = NULL;
        tstr_free(command); command = NULL;
    }
    for (unsigned tap = 0u; tap < 2u; ++tap) {
    it("publishes the last cleanup result and complete report before returning success, TAP=%u", tap) {
        DWORD code;
        check_true(runner_execute(tap ? "--tap --filter successful" : "--filter successful", 0u, &code));
        check_equal(code, (DWORD)0u);
        check_contains(output, "fixture-cleanup-stdout"); check_contains(errors, "fixture-cleanup-stderr");
        check_contains(output, tap ? "ok 1 - successful assertion" : "==All Tests Summary==");
        if (!tap) check_contains(output, "1 passed, 0 failed");
        check_contains(report, "failures=\"0\""); check_contains(report, "name=\"successful assertion\"");
        check_contains(report, "</testsuites>");
    }
    }
    it("keeps assertion failure nonzero while flushing its final result and teardown") {
        DWORD code; check_true(runner_execute("--filter intentional", 0u, &code)); check_equal(code, (DWORD)1u);
        check_contains(output, "0 passed, 1 failed"); check_contains(output, "fixture-cleanup-stdout");
        check_contains(errors, "fixture-cleanup-stderr"); check_contains(report, "failures=\"1\"");
        check_contains(report, "<failure"); check_contains(report, "</testsuites>");
    }
    it("preserves the runtime argument-error code and publishes its diagnostic") {
        DWORD code; check_true(runner_execute("--unknown", 0u, &code)); check_equal(code, (DWORD)2u);
        check_contains(errors, "unknown option '--unknown'"); check_equal(output, ""); check_equal(report, "");
    }
    for (unsigned stream = 1u; stream < 3u; ++stream) {
    it("returns failure when a successful suite cannot write its inherited stream, stream=%u", stream) {
        DWORD code; check_true(runner_execute("--filter successful", stream, &code)); check_equal(code, (DWORD)1u);
        check_contains(report, "failures=\"0\""); check_contains(report, "</testsuites>");
        if (stream == 1u) { check_equal(output, ""); check_contains(errors, "fixture-cleanup-stderr"); }
        else { check_contains(output, "==All Tests Summary=="); check_equal(errors, ""); }
    }
    }
}
