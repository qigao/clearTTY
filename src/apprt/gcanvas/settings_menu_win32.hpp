#ifndef CLEARTTY_GCANVAS_SETTINGS_MENU_WIN32_HPP
#define CLEARTTY_GCANVAS_SETTINGS_MENU_WIN32_HPP

struct GLFWwindow;

namespace cleartty {

#ifdef _WIN32
// The HWND and subclass live on the gCanvas window thread.
class SettingsMenuHook {
public:
    SettingsMenuHook() = default;
    ~SettingsMenuHook();
    SettingsMenuHook(const SettingsMenuHook&) = delete;
    SettingsMenuHook& operator=(const SettingsMenuHook&) = delete;

    bool attach_title_menu(GLFWwindow* native);
    bool take_title_menu_request();

private:
    void* window_ = nullptr;
    bool requested_ = false;
};
#endif

}

#endif
