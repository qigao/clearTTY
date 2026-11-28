/* Observe actual locked Screen metadata after a real PowerShell/ConPTY round
 * trip, following termio_test.c's existing private native owner fixture. */
#include "../src/platform/win32/termio_win32.c"
#include <tinytest.h>
#include <core/fmt.h>

typedef struct powershell_observation {
    gty_shell_state state;
    uint32_t commands, prompts, inputs;
} powershell_observation;

static powershell_observation observe_shell(gty_termio *io) {
    powershell_observation result = {0};
    EnterCriticalSection(&io->terminal_lock);
    const gty_screen *screen = &io->terminal.screen;
    result.state = screen->shell_state[0];
    for (uint32_t row = 0u; row < screen->history_count+screen->rows; ++row) {
        const uint8_t *marks = row < screen->history_count ? screen->history_semantic_marks+
            (size_t)((screen->history_start+row)%screen->history_capacity)*(screen->cols+1u) :
            screen->semantic_marks+(size_t)(row-screen->history_count)*(screen->cols+1u);
        for (uint32_t col = 0u; col <= screen->cols; ++col) {
            if ((marks[col] & GTY_SEMANTIC_OUTPUT) != 0u) ++result.commands;
            if ((marks[col] & GTY_SEMANTIC_PROMPT) != 0u) ++result.prompts;
            if ((marks[col] & GTY_SEMANTIC_INPUT) != 0u) ++result.inputs;
        }
    }
    LeaveCriticalSection(&io->terminal_lock);
    return result;
}

static gty_status wait_prompt(gty_termio *io, uint32_t commands, uint32_t inputs) {
    ULONGLONG deadline = GetTickCount64()+15000u;
    for (;;) {
        powershell_observation result = observe_shell(io);
        if (result.state.phase == GTY_SHELL_INPUT && result.commands >= commands && result.inputs >= inputs) return GTY_OK;
        uint32_t code;
        gty_status polled = gty_termio_poll_exit(io,&code);
        if (polled == GTY_OK) return GTY_CLOSED;
        if (polled != GTY_TIMEOUT) return polled;
        if (GetTickCount64() >= deadline) {
            char buffer[16384]; size_t length;
            EnterCriticalSection(&io->terminal_lock);
            gty_status copied = gty_screen_copy_transcript(&io->terminal.screen,buffer,sizeof(buffer),&length);
            LeaveCriticalSection(&io->terminal_lock);
            info("Timed out: phase=%u C=%u B=%u expected C>=%u B>=%u",(unsigned)result.state.phase,
                result.commands,result.inputs,commands,inputs);
            if (copied == GTY_OK) info("Actual terminal transcript: %s",buffer);
            return GTY_TIMEOUT;
        }
        gty_status waited = gty_termio_wait_damage(io,50u);
        if (waited != GTY_OK && waited != GTY_TIMEOUT) return waited;
    }
}

static gty_status send_line(gty_termio *io, const char *line) {
    powershell_observation before = observe_shell(io);
    gty_status status = gty_termio_enqueue_input(io,(const uint8_t *)line,strlen(line));
    return status != GTY_OK ? status : wait_prompt(io,before.commands,before.inputs+1u);
}

static gty_status selected_output(gty_termio *io, char *buffer, size_t capacity) {
    bool changed; size_t length;
    gty_status status = gty_termio_scroll_view(io,INT64_MIN);
    if (status != GTY_OK) return status;
    status = gty_termio_selection_clear(io,&changed);
    if (status != GTY_OK) return status;
    status = gty_termio_shell_action(io,true,true,&changed);
    if (status != GTY_OK) return status;
    if (!changed) return GTY_INVALID_STATE;
    return gty_termio_copy_for_clipboard(io,buffer,capacity,&length);
}

static gty_status wait_text(gty_termio *io, const char *expected) {
    ULONGLONG deadline = GetTickCount64()+5000u;
    char buffer[16384];
    for (;;) {
        size_t length;
        EnterCriticalSection(&io->terminal_lock);
        gty_status status = gty_screen_copy_transcript(&io->terminal.screen,buffer,sizeof(buffer),&length);
        LeaveCriticalSection(&io->terminal_lock);
        if (status != GTY_OK) return status;
        if (strstr(buffer,expected) != NULL) return GTY_OK;
        if (GetTickCount64() >= deadline) return GTY_TIMEOUT;
        status = gty_termio_wait_damage(io,50u);
        if (status != GTY_OK && status != GTY_TIMEOUT) return status;
    }
}

static gty_status wait_exit(gty_termio *io, uint32_t *out_code) {
    ULONGLONG deadline = GetTickCount64()+15000u;
    for (;;) {
        gty_status status = gty_termio_poll_exit(io,out_code);
        if (status == GTY_OK) return GTY_OK;
        if (status != GTY_TIMEOUT) return status;
        if (GetTickCount64() >= deadline) return GTY_TIMEOUT;
        status = gty_termio_wait_damage(io,50u);
        if (status != GTY_OK && status != GTY_TIMEOUT && status != GTY_CLOSED) return status;
    }
}

suite("explicit native PowerShell shell integration") {
    static gty_termio *io;
    static tstr command, history, directory, expected;
    static wchar_t directory_wide[4096], history_wide[4096];
    static bool directory_created;
    static unsigned sequence;
    static char output[16384];
    static uint32_t code;
    before_each() {
        io = NULL; command = history = directory = expected = NULL; directory_created = false; code = UINT32_MAX;
        history = tstr_format("{}/powershell-history-{}-{}.txt",CLEARTTY_POWERSHELL_OUTPUT,GetCurrentProcessId(),++sequence);
        check_not_null(history);
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,history,-1,history_wide,4096) > 0);
    }
    after_each() {
        gty_termio_destroy(io); io = NULL;
        if (directory_created) check_true(RemoveDirectoryW(directory_wide) != 0);
        /* A real shell test must never spill commands into a user history file. */
        check_equal(GetFileAttributesW(history_wide),(DWORD)INVALID_FILE_ATTRIBUTES);
        tstr_free(command); tstr_free(history); tstr_free(directory); tstr_free(expected);
        command = history = directory = expected = NULL;
    }
    it("marks real accepted output and preserves custom prompt status after success and failure") {
        command = tstr_format("\"{}\" -NoLogo -NoProfile -NoExit -File \"{}\" -Integration \"{}\" -HistoryPath \"{}\"",
            CLEARTTY_TEST_PWSH,CLEARTTY_POWERSHELL_FIXTURE,CLEARTTY_POWERSHELL_INTEGRATION,history);
        check_not_null(command);
        check_equal(gty_termio_create_with_history(gty_heap_allocator(),180u,16u,tstr_to_v(command),256u,&io),GTY_OK);
        check_equal(wait_prompt(io,0u,1u),GTY_OK);
        powershell_observation first = observe_shell(io);
        check_false(first.state.exit_known); check_equal(first.prompts,1u); check_equal(first.inputs,1u);
        check_equal(send_line(io,"Write-Output ('pwsh-' + 'one')\r"),GTY_OK);
        check_equal(selected_output(io,output,sizeof(output)),GTY_OK); check_equal(output,"pwsh-one");
        powershell_observation state = observe_shell(io); check_true(state.state.exit_known); check_equal(state.state.exit_status,INT64_C(0));
        check_equal(send_line(io,"Write-Error ('pwsh-' + 'failure') -ErrorAction Continue\r"),GTY_OK);
        state = observe_shell(io); check_true(state.state.exit_known); check_equal(state.state.exit_status,INT64_C(1));
        check_equal(selected_output(io,output,sizeof(output)),GTY_OK); check_not_null(strstr(output,"pwsh-failure"));
        check_equal(send_line(io,"Write-Output ('prompt-status-' + $global:__ClearTTYTestPromptStatus); Write-Output ('reader-status-' + $global:__ClearTTYTestReaderStatus)\r"),GTY_OK);
        check_equal(selected_output(io,output,sizeof(output)),GTY_OK); check_equal(output,"prompt-status-False\r\nreader-status-False");
        check_equal(send_line(io,"Write-Output ('error-count-' + $global:__ClearTTYTestErrorCount)\r"),GTY_OK);
        check_equal(selected_output(io,output,sizeof(output)),GTY_OK); check_equal(output,"error-count-1");
    }
    it("reports logical native failure without overwriting the actual LASTEXITCODE") {
        command = tstr_format("\"{}\" -NoLogo -NoProfile -NoExit -File \"{}\" -Integration \"{}\" -HistoryPath \"{}\"",
            CLEARTTY_TEST_PWSH,CLEARTTY_POWERSHELL_FIXTURE,CLEARTTY_POWERSHELL_INTEGRATION,history); check_not_null(command);
        check_equal(gty_termio_create_with_history(gty_heap_allocator(),180u,16u,tstr_to_v(command),256u,&io),GTY_OK);
        check_equal(wait_prompt(io,0u,1u),GTY_OK);
        check_equal(send_line(io,"& $env:ComSpec /d /c 'exit 17'\r"),GTY_OK);
        powershell_observation state = observe_shell(io); check_true(state.state.exit_known); check_equal(state.state.exit_status,INT64_C(1));
        check_equal(send_line(io,"Write-Output ('native-code-' + $global:LASTEXITCODE)\r"),GTY_OK);
        check_equal(selected_output(io,output,sizeof(output)),GTY_OK); check_equal(output,"native-code-17");
    }
    it("encodes a local Unicode directory and explicitly clears non-FileSystem provider metadata") {
        directory = tstr_format("{}/powershell dir #%2F%20'中-{}-{}",CLEARTTY_POWERSHELL_OUTPUT,GetCurrentProcessId(),sequence);
        check_not_null(directory);
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,directory,-1,directory_wide,4096) > 0);
        check_true(CreateDirectoryW(directory_wide,NULL) != 0); directory_created = true;
        command = tstr_format("\"{}\" -NoLogo -NoProfile -NoExit -File \"{}\" -Integration \"{}\" -HistoryPath \"{}\" -Directory \"{}\"",
            CLEARTTY_TEST_PWSH,CLEARTTY_POWERSHELL_FIXTURE,CLEARTTY_POWERSHELL_INTEGRATION,history,directory); check_not_null(command);
        check_equal(gty_termio_create_with_history(gty_heap_allocator(),180u,16u,tstr_to_v(command),256u,&io),GTY_OK);
        check_equal(wait_prompt(io,0u,1u),GTY_OK);
        check_equal(send_line(io,"Set-Location -LiteralPath $global:__ClearTTYTestDirectory\r"),GTY_OK);
        gty_shell_directory report;
        check_equal(gty_termio_directory(io,&report),GTY_OK);
        expected = tstr_format("/{}",directory); check_not_null(expected); check_equal(report.path,expected);
        check_equal(send_line(io,"Set-Location HKCU:\\Software\r"),GTY_OK);
        check_equal(gty_termio_directory(io,&report),GTY_OK); check_equal(report.path_length,(uint16_t)0u);
        check_equal(send_line(io,"Set-Location -LiteralPath $global:__ClearTTYTestDirectory\r"),GTY_OK);
        check_equal(gty_termio_directory(io,&report),GTY_OK); check_equal(report.path,expected);
    }
    it("marks completed multiline and alternate-key input once and leaves canceled input unexecuted") {
        command = tstr_format("\"{}\" -NoLogo -NoProfile -NoExit -File \"{}\" -Integration \"{}\" -HistoryPath \"{}\"",
            CLEARTTY_TEST_PWSH,CLEARTTY_POWERSHELL_FIXTURE,CLEARTTY_POWERSHELL_INTEGRATION,history); check_not_null(command);
        check_equal(gty_termio_create_with_history(gty_heap_allocator(),180u,16u,tstr_to_v(command),256u,&io),GTY_OK);
        check_equal(wait_prompt(io,0u,1u),GTY_OK);
        const uint8_t incomplete[] = "if ($true) {\r";
        check_equal(gty_termio_enqueue_input(io,incomplete,sizeof(incomplete)-1u),GTY_OK);
        check_equal(wait_text(io,"ctty-more>"),GTY_OK);
        powershell_observation state = observe_shell(io); check_equal(state.commands,0u); check_equal(state.state.phase,GTY_SHELL_INPUT);
        check_equal(send_line(io,"Write-Output ('multi-' + 'ok')\r}\r"),GTY_OK);
        state = observe_shell(io); check_equal(state.commands,1u);
        check_equal(selected_output(io,output,sizeof(output)),GTY_OK); check_equal(output,"multi-ok");
        check_equal(send_line(io,"Write-Output ('alternate-' + $global:__ClearTTYTestAccepts)\x1b[24~"),GTY_OK);
        state = observe_shell(io); check_equal(state.commands,2u);
        check_equal(selected_output(io,output,sizeof(output)),GTY_OK); check_equal(output,"alternate-1");
        const uint8_t canceled[] = "Write-Output ('must-' + 'not-run')";
        uint32_t inputs = state.inputs;
        check_equal(gty_termio_enqueue_input(io,canceled,sizeof(canceled)-1u),GTY_OK);
        check_equal(wait_text(io,(const char *)canceled),GTY_OK);
        check_equal(gty_termio_enqueue_input(io,(const uint8_t *)"\x03",1u),GTY_OK);
        check_equal(wait_prompt(io,2u,inputs+1u),GTY_OK);
        state = observe_shell(io); check_equal(state.commands,2u);
        check_equal(send_line(io,"Write-Output ('after-' + 'cancel')\r"),GTY_OK);
        check_equal(selected_output(io,output,sizeof(output)),GTY_OK); check_equal(output,"after-cancel");
    }
    static const char *const modes[] = {"Duplicate","BadPrompt","BadReader"};
    static const char *const failures[] = {"already installed","authored prompt failure","authored reader failure"};
    for (size_t i = 0u; i < sizeof(modes)/sizeof(*modes); ++i) {
    it("terminates the selected shell on an explicit integration failure mode=%s",modes[i]) {
        command = tstr_format("\"{}\" -NoLogo -NoProfile -NoExit -File \"{}\" -Integration \"{}\" -HistoryPath \"{}\" -Mode {}",
            CLEARTTY_TEST_PWSH,CLEARTTY_POWERSHELL_FIXTURE,CLEARTTY_POWERSHELL_INTEGRATION,history,modes[i]); check_not_null(command);
        check_equal(gty_termio_create_with_history(gty_heap_allocator(),180u,16u,tstr_to_v(command),256u,&io),GTY_OK);
        check_equal(wait_exit(io,&code),GTY_OK); check_equal(code,1u);
        check_equal(wait_text(io,failures[i]),GTY_OK);
        powershell_observation state = observe_shell(io); check_equal(state.commands,0u);
    }
    }
    it("fails an explicitly selected unsupported PowerShell host before any prompt hook") {
        const char *windows = getenv("SystemRoot"); check_not_null(windows);
        command = tstr_format("\"{}/System32/WindowsPowerShell/v1.0/powershell.exe\" -NoLogo -NoProfile -NoExit -File \"{}\"",
            windows,CLEARTTY_POWERSHELL_INTEGRATION); check_not_null(command);
        check_equal(gty_termio_create_with_history(gty_heap_allocator(),180u,16u,tstr_to_v(command),256u,&io),GTY_OK);
        check_equal(wait_exit(io,&code),GTY_OK); check_equal(code,1u);
        check_equal(wait_text(io,"requires PowerShell7.2"),GTY_OK);
        powershell_observation state = observe_shell(io); check_equal(state.prompts,0u); check_equal(state.commands,0u);
    }
    it("reports an unrepresentable actual directory instead of retaining misleading OSC7 metadata") {
        directory = tstr_format("{}/powershell-control-{}-{}-\xc2\x85",CLEARTTY_POWERSHELL_OUTPUT,GetCurrentProcessId(),sequence);
        check_not_null(directory);
        check_true(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,directory,-1,directory_wide,4096) > 0);
        check_true(CreateDirectoryW(directory_wide,NULL) != 0); directory_created = true;
        command = tstr_format("\"{}\" -NoLogo -NoProfile -NoExit -File \"{}\" -Integration \"{}\" -HistoryPath \"{}\" -Directory \"{}\"",
            CLEARTTY_TEST_PWSH,CLEARTTY_POWERSHELL_FIXTURE,CLEARTTY_POWERSHELL_INTEGRATION,history,directory); check_not_null(command);
        check_equal(gty_termio_create_with_history(gty_heap_allocator(),180u,16u,tstr_to_v(command),256u,&io),GTY_OK);
        check_equal(wait_prompt(io,0u,1u),GTY_OK);
        const uint8_t change[] = "Set-Location -LiteralPath $global:__ClearTTYTestDirectory\r";
        check_equal(gty_termio_enqueue_input(io,change,sizeof(change)-1u),GTY_OK);
        check_equal(wait_exit(io,&code),GTY_OK); check_equal(code,1u);
        check_equal(wait_text(io,"contains an OSC7 control character"),GTY_OK);
    }
}
