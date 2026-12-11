#ifndef CLEARTTY_GCANVAS_SETTINGS_PAGE_HPP
#define CLEARTTY_GCANVAS_SETTINGS_PAGE_HPP

#include "settings_config.hpp"
#include <gcanvas/event.hpp>
#include <optional>

namespace gcanvas { class Context; }

namespace cleartty {

enum class SettingsResult { Continue, Cancel, Saved };

class SettingsPage {
public:
    explicit SettingsPage(const char* path, const std::string& installed_themes = {}) : config_(path, installed_themes) {}

    SettingsResult key(const gcanvas::key_event& event, int height = 500);
    SettingsResult click(const gcanvas::mouse_button_event& event, int width, int height);
    void move(double x, double y) { pointer_x_ = x; pointer_y_ = y; }
    void scroll(double amount, int height);
    void draw(gcanvas::Context& context, int width, int height) const;
    const SettingsConfig& config() const { return config_; }
    void set_system_theme(bool dark) { config_.set_system_theme(dark); }

private:
    enum class Target { None, Navigation, Field, Option, Cancel, Save };
    struct Hit {
        Target target = Target::None;
        int index = 0;
        bool operator==(const Hit& other) const { return target == other.target && index == other.index; }
    };

    Hit hit(double x, double y, int width, int height) const;
    SettingsResult activate(Hit hit);
    void select_page(int page);
    void choose(size_t option);
    void focus_next(bool backwards, int height);

    SettingsConfig config_;
    int page_ = 0;
    int scroll_ = 0;
    Hit focus_{Target::Navigation, 0};
    Hit pressed_{};
    std::optional<int> dropdown_;
    int first_option_ = 0;
    int option_focus_ = 0;
    double pointer_x_ = -1, pointer_y_ = -1;
    bool keyboard_ = true;
    std::string error_;
};

}

#endif
