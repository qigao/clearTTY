#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "executable_path_win32.hpp"

#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int) {
    const auto report = [](const wchar_t* message) {
        MessageBoxW(nullptr, message, L"Open with ClearTTY", MB_OK | MB_ICONERROR);
        return 1;
    };
    try {
        const auto module = cleartty::windows_executable_path();
        if (module.empty())
            return report(L"Could not locate the ClearTTY installation.");
        const auto app = module.parent_path() / L"cleartty.exe";

        std::wstring command = L"\"" + app.native() + L"\" " + arguments;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(app.c_str(), command.data(), nullptr, nullptr, FALSE,
                CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
            return report(L"Could not start cleartty.exe.");
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return 0;
    } catch (...) {
        return report(L"Could not prepare the ClearTTY launch.");
    }
}
