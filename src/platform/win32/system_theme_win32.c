#include <cleartty/system_theme.h>
#include <windows.h>

cleartty_status cleartty_system_theme_query(bool *out_dark) {
    if (out_dark == NULL) return CLEARTTY_INVALID_ARGUMENT;
    DWORD value, bytes = sizeof(value);
    LSTATUS status = RegGetValueW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &value, &bytes);
    if (status == ERROR_UNSUPPORTED_TYPE || status == ERROR_MORE_DATA) return CLEARTTY_INVALID_DATA;
    if (status != ERROR_SUCCESS) return CLEARTTY_IO_ERROR;
    if (bytes != sizeof(value) || value > 1u) return CLEARTTY_INVALID_DATA;
    *out_dark = value == 0u; return CLEARTTY_OK;
}
