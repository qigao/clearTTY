#ifndef CLEARTTY_GCANVAS_SETTINGS_CONFIG_HPP
#define CLEARTTY_GCANVAS_SETTINGS_CONFIG_HPP

#include "startup.h"

extern "C" {
#include <cleartty/status.h>
#include <cleartty/allocation.h>
}
#include <cleartty/config.h>
#include <cleartty/hints.h>
extern "C" {
#include <cleartty/config_source.h>
}

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace cleartty {

enum class Setting { Theme, Profile, TabBar, FontSize, Ligatures, FontFamily, FontFallback, Count };

struct SettingOption {
    std::string label, value;
    std::string dark_theme{};
};

struct SettingChoice {
    std::vector<SettingOption> options;
    size_t original = 0;
    size_t selected = 0;
};

class SettingsConfig {
public:
    explicit SettingsConfig(const char* path, const std::string& installed_themes = {});

    const SettingChoice& choice(Setting field) const;
    const canvas_theme& theme() const { return theme_; }
    const cleartty_terminal_colors& preview() const { return *canvas_theme_colors(&theme_, system_dark_); }
    void set_system_theme(bool dark) { system_dark_ = dark; }
    bool changed(Setting field) const;
    void discover_fonts();
    void select(Setting field, size_t index);
    bool dirty() const;
    void save() const;

private:
    using Text = std::unique_ptr<char, decltype(&tstr_free)>;
    Text candidate() const;
    const cleartty_config_file* root_ = nullptr;
    std::unique_ptr<cleartty_config_source, decltype(&cleartty_config_source_destroy)> source_{nullptr, cleartty_config_source_destroy};
    std::array<SettingChoice, static_cast<size_t>(Setting::Count)> choices_;
    canvas_theme theme_{};
    uint32_t font_weight_ = 400;
    bool fonts_discovered_ = false;
    bool system_theme_ = false;
    bool system_dark_ = true;
};

}

#endif
