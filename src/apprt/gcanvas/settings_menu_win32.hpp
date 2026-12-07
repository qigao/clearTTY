#ifndef CLEARTTY_GCANVAS_SETTINGS_MENU_WIN32_HPP
#define CLEARTTY_GCANVAS_SETTINGS_MENU_WIN32_HPP

namespace cleartty {

#ifdef _WIN32
// The HWND and subclass live on the gCanvas window thread.
class SettingsMenuHook {
public:
    SettingsMenuHook() = default;
    ~SettingsMenuHook();
    SettingsMenuHook(const SettingsMenuHook&) = delete;
    SettingsMenuHook& operator=(const SettingsMenuHook&) = delete;

    // Attach immediately after creating this window's OpenGL context.
    bool attach_title_menu();
    bool take_title_menu_request();

private:
    void* window_ = nullptr;
    bool requested_ = false;
};
#endif

}

#endif
