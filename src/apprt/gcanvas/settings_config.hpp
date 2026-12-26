#ifndef CLEARTTY_GCANVAS_SETTINGS_CONFIG_HPP
#define CLEARTTY_GCANVAS_SETTINGS_CONFIG_HPP

#include "startup.h"

extern "C" {
#include "terminal_font.h"
#include <cleartty/status.h>
#include <cleartty/allocation.h>
}
#include <cleartty/config.h>
#include <cleartty/hints.h>
extern "C" {
#include <cleartty/config_source.h>
}

#include <array>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cleartty {

enum class Setting { Theme, Profile, TabBar, FontSize, Ligatures, FontFamily, FontFallback, InheritDirectory,
                     ThemeLight, ThemeDark, Count };

struct SettingOption {
    enum class Kind { Value, FontFile, Browse, SystemTheme };
    std::string label, value;
    Kind kind = Kind::Value;
};

struct SettingChoice {
    std::vector<SettingOption> options;
    size_t original = 0;
    size_t selected = 0;
};

struct IniSetting {
    enum class Kind { BOOL, INT, QUOTA, FLOAT, TEXT, COLOR, AXES };
    std::string section, key, value;
    Kind kind;
    double minimum, maximum;
    bool overridden = false;
    std::string origin{}; // Declaring file for a relative path.
    std::string name() const { return section + "." + key; }
    bool desktop_supported() const;
    bool same_value(const IniSetting& other) const {
        return section == other.section && key == other.key && value == other.value && origin == other.origin;
    }
};

class SettingsConfig {
public:
    explicit SettingsConfig(const char* path, const std::string& installed_themes = {});

    const SettingChoice& choice(Setting field) const;
    const canvas_theme& theme() const { return theme_; }
    bool system_dark() const { return system_dark_; }
    const cleartty_terminal_colors& preview() const { return *canvas_theme_colors(&theme_, system_dark_); }
    void set_system_theme(bool dark);
    bool changed(Setting field) const;
    void discover_fonts();
    void select_font_file(Setting field, const std::string& path);
    void select(Setting field, size_t index);
    bool dirty() const;
    bool restart_required() const;
    const char* path() const { return root_->path.data; }
    std::string document() const;
    // Fold pending picker changes into the shared, validated in-memory document.
    void sync();
    const std::vector<IniSetting>& entries() const { return entries_; }
    void set_value(size_t index, std::optional<std::string> value);
    void set_document(std::string text);
    using PreviewFont = std::unique_ptr<cleartty_font, decltype(&canvas_font_close)>;
    std::future<PreviewFont> preview_font() const;
    void save() const;

private:
    SettingsConfig() = default;
    void populate(const cleartty_config& config, const cleartty_config_source* source, std::string_view document);
    bool picker_changes() const;
    const cleartty_config_file* root_ = nullptr;
    std::string installed_themes_;
    std::optional<std::string> draft_;
    std::vector<IniSetting> entries_, baseline_;
    std::array<bool, static_cast<size_t>(Setting::Count)> staged_{};
    bool restart_ = false;
    std::unique_ptr<cleartty_config_source, decltype(&cleartty_config_source_destroy)> source_{nullptr, cleartty_config_source_destroy};
    std::array<SettingChoice, static_cast<size_t>(Setting::Count)> choices_;
    canvas_theme theme_{};
    bool fonts_discovered_ = false;
    bool system_theme_ = false;
    bool system_dark_ = true;
};

}

#endif
