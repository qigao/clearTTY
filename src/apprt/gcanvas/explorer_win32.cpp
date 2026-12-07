#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <filesystem>
#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int) {
    const auto report = [](const wchar_t* message) {
        MessageBoxW(nullptr, message, L"Open with ClearTTY", MB_OK | MB_ICONERROR);
        return 1;
    };
    try {
        constexpr DWORD max_path_units = 32768;
        std::wstring module(max_path_units, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, module.data(), max_path_units);
        if (length == 0 || length >= max_path_units)
            return report(L"Could not locate the ClearTTY installation.");
        module.resize(length);
        const auto app = std::filesystem::path(module).parent_path() / L"cleartty.exe";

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
