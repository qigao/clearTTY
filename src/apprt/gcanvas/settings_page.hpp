#ifndef CLEARTTY_GCANVAS_SETTINGS_PAGE_HPP
#define CLEARTTY_GCANVAS_SETTINGS_PAGE_HPP

#include "settings_editor.hpp"
#include <chrono>
#include <gcanvas/event.hpp>
#include <optional>

namespace gcanvas { class Context; }

namespace cleartty {

class TerminalView;

enum class SettingsResult { Continue, Cancel, Saved };

// One job per window. Closing the page doesn't wait for font rasterization.
struct SettingsPreview {
    TerminalView& view;
    std::future<SettingsConfig::PreviewFont> job{};
    bool loading() const;
};

class SettingsPage {
public:
    explicit SettingsPage(const char* path, const std::string& installed_themes = {}) : config_(path, installed_themes) {
        editor_.open(config_, false);
        editor_.focus_tree();
    }

    SettingsResult key(const gcanvas::key_event& event, int height = 500);
    SettingsResult click(const gcanvas::mouse_button_event& event, int width, int height, gcanvas::Context* context = nullptr);
    bool typing() const { return focus_.target == Target::Panel && editor_.typing(); }
    bool font_dropdown() const { return editor_.panel() == SettingsPanel::Fonts && dropdown_ && *dropdown_ < 2; }
    std::optional<Setting> take_font_request();
    void select_font_file(Setting field, const std::string& path);
    void text_event(const gcanvas::text_input_event& event);
    void insert(std::string_view text);
    std::string selection() const { return editor_.selection(); }
    void set_error(std::string message) { error_ = std::move(message); }
    gcanvas::text_input_target input_target() const { return editor_.target; }
    void move(double x, double y, gcanvas::Context* context = nullptr);
    void scroll(double amount, int height);
    void draw(gcanvas::Context& context, int width, int height, SettingsPreview* preview = nullptr);
    const SettingsConfig& config() const { return config_; }
    void set_system_theme(bool dark) { config_.set_system_theme(dark); }

private:
    enum class Target { None, Navigation, Field, Panel, Option, Scrollbar, Cancel, Save };
    struct Hit {
        Target target = Target::None;
        int index = 0;
        bool operator==(const Hit& other) const { return target == other.target && index == other.index; }
    };
    struct Picker {
        const char* title;
        int count;
        Setting fields[4];
    };

    Picker picker() const;
    const SettingChoice& dropdown_choice() const;
    Hit hit(double x, double y, int width, int height) const;
    void scroll_options(int first, int height);
    void reveal_option(int height);
    void update_sample(SettingsPreview& preview);
    SettingsResult activate(Hit hit);
    void select_page(int page);
    void update_panel(SettingsPanel previous);
    void choose(size_t option);
    void focus_next(bool backwards, int height);
    void reveal_field(int height);

    SettingsConfig config_;
    SettingsEditor editor_;
    int page_ = 0;
    int scroll_ = 0;
    int footer_height_ = 54;
    int last_body_height_ = 0;
    int content_height_ = 354;
    Hit focus_{Target::Panel};
    Hit pressed_{};
    std::optional<int> dropdown_;
    std::optional<Setting> font_request_;
    std::string font_search_;
    std::chrono::steady_clock::time_point last_search_{};
    int first_option_ = 0;
    int option_focus_ = 0;
    struct ScrollDrag { double y, rows_per_pixel; int first, height; };
    std::optional<ScrollDrag> drag_;
    struct TextDrag { float left, width; };
    std::optional<TextDrag> text_drag_;
    double pointer_x_ = -1, pointer_y_ = -1;
    bool keyboard_ = true;
    bool refresh_font_ = true;
    bool sample_ready_ = false;
    std::string preview_error_;
    std::string error_;
};

}

#endif
