#include "settings_config.hpp"

extern "C" {
#include "../../platform/config_file_internal.h"
#include <file/fs.h>
}

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string_view>

namespace cleartty {
namespace {

constexpr size_t field_count = static_cast<size_t>(Setting::Count);
constexpr size_t font_file_key = field_count;
constexpr size_t font_axes_key = font_file_key + 4;
constexpr size_t theme_light_key = font_axes_key + 1;
constexpr size_t theme_dark_key = theme_light_key + 1;
constexpr std::array sections{"app", "app", "window", "font", "font", "font", "font",
                              "font", "font", "font", "font", "font", "app", "app"};
constexpr std::array keys{"theme", "default_profile", "tab_bar_position", "size_pt", "ligatures", "family",
                          "fallback_families", "file", "bold_file", "italic_file", "bold_italic_file", "axes",
                          "theme_light", "theme_dark"};
static_assert(keys.size() == sections.size() && keys.size() == theme_dark_key + 1);
constexpr std::string_view footer_begin = "; ClearTTY graphical settings";
constexpr std::string_view footer_end = "; End ClearTTY graphical settings";

struct Override { std::string section, key, encoded; };
struct Values : std::vector<Override> {
    auto find(std::string_view section, std::string_view key) {
        return std::find_if(begin(), end(), [&](const Override& o) { return o.section == section && o.key == key; });
    }
    std::string& at(std::string_view section, std::string_view key) {
        auto i = find(section, key);
        if (i != end()) return i->encoded;
        push_back({std::string(section), std::string(key), {}});
        return back().encoded;
    }
    std::string& picker(size_t i) { return at(sections[i], keys[i]); }
    void remove(std::string_view section, std::string_view key, bool only_empty = false) {
        const auto it = find(section, key);
        if (it != end() && (!only_empty || it->encoded == "\"\"")) erase(it);
    }
};

void check(cleartty_status status) {
    if (status != CLEARTTY_OK) throw std::runtime_error(cleartty_status_string(status));
}

std::string string(vstr text) { return text.len ? std::string(text.data, text.len) : std::string{}; }

std::string quote_ini_value(std::string_view value) {
    if (value.find_first_of("\r\n\0", 0, 3) != std::string_view::npos)
        throw std::runtime_error("Enter a single value without line breaks.");
    std::string encoded = "\"";
    for (const char& ch : value) {
        if (ch == '\\' || ch == '"') encoded.append("\\");
        encoded += ch;
    }
    return encoded + '"';
}

std::string_view line_ending(std::string_view root) {
    const auto newline = root.find('\n');
    return newline != std::string_view::npos && newline && root[newline - 1] == '\r' ? "\r\n" : "\n";
}

std::string compose(std::string_view root, const Values& values) {
    std::string text(root);
    if (values.empty()) return text;
    const auto eol = line_ending(root);
    if (!root.empty() && root.back() != '\n') text.append(eol);
    text.append(footer_begin);
    text.append(eol);
    std::string_view section;
    for (const auto& value : values) {
        if (section != value.section) {
            section = value.section;
            text.append("["); text.append(section); text.append("]"); text.append(eol);
        }
        text.append(value.key); text.append(" = "); text.append(value.encoded); text.append(eol);
    }
    text.append(footer_end);
    text.append(eol);
    if (text.size() > CLEARTTY_CONFIG_MAX_SOURCE_BYTES) throw std::runtime_error("Settings exceed the INI size limit");
    return text;
}

// The loader already validated the INI. Recognize only the exact format
// emitted by compose so comments or other manual additions are never lost.
Values previous_values(std::string_view& root) {
    Values values;
    const auto start = root.rfind(footer_begin);
    if (start == std::string_view::npos || (start && root[start - 1] != '\n')) return values;
    const auto eol = line_ending(root);
    auto lines = root.substr(start + footer_begin.size());
    if (lines.substr(0, eol.size()) != eol) return {};
    lines.remove_prefix(eol.size());
    std::string_view section;
    while (!lines.empty()) {
        const auto end = lines.find(eol);
        if (end == lines.npos) return {};
        const auto line = lines.substr(0, end);
        lines.remove_prefix(end + eol.size());
        if (line == footer_end) break;
        if (line.size() > 2 && line.front() == '[' && line.back() == ']') {
            section = line.substr(1, line.size() - 2);
            continue;
        }
        const auto split = line.find(" = ");
        if (section.empty() || split == line.npos || line.front() == ';' || line.front() == '#') return {};
        auto encoded = line.substr(split + 3);
        if (encoded != "none") {
            if (encoded.size() < 2 || encoded.front() != '"' || encoded.back() != '"') return {};
            for (size_t i = 1; i + 1 < encoded.size(); ++i) {
                if (encoded[i] == '"') return {}; // e.g. a manually added inline comment
                if (encoded[i] == '\\') {
                    if (++i >= encoded.size() - 1 || (encoded[i] != '\\' && encoded[i] != '"')) return {};
                }
            }
        }
        values.at(section, line.substr(0, split)) = encoded;
    }
    if (compose(root.substr(0, start), values) != root) return {};
    root = root.substr(0, start);
    return values;
}

struct LoadContext { stl_allocator allocator; const cleartty_config_file* root; vstr text; };

cleartty_status read_candidate(void* context, vstr parent, vstr name, size_t limit, cleartty_config_file* out) {
    auto& read = *static_cast<LoadContext*>(context);
    if (!read.root || parent.len != 0)
        return native_config_read(&read.allocator, parent, name, limit, out);
    if (read.text.len > limit) return CLEARTTY_CAPACITY_EXCEEDED;
    auto candidate = *read.root;
    candidate.text = read.text;
    return cleartty_config_file_copy(read.allocator, &candidate, out);
}

cleartty_config_source* load(const char* path, cleartty_config& config, const cleartty_config_file* root = nullptr, vstr text = {}) {
    LoadContext read{cleartty_heap_allocator(), root, text};
    cleartty_config_source* source = nullptr;
    cleartty_config_diagnostic location{};
    const std::unique_ptr<cleartty_config_diagnostic, decltype(&cleartty_config_diagnostic_destroy)>
        diagnostic(&location, cleartty_config_diagnostic_destroy);
    const auto status = cleartty_config_load(read.allocator, read.allocator, vstr_from_cstr(path), 1,
        read_candidate, &read, &config, &source, diagnostic.get());
    if (status != CLEARTTY_OK) {
        std::string error = std::filesystem::u8path(location.path.len ? string(location.path) : path).filename().u8string();
        if (location.line) error += ":" + std::to_string(location.line);
        if (location.token.len && location.token.len <= 48) error += " " + string(location.token);
        const char* reason = cleartty_status_string(status);
        switch (location.kind) {
        case CLEARTTY_CONFIG_ERROR_SYNTAX: reason = "invalid INI syntax"; break;
        case CLEARTTY_CONFIG_ERROR_UNKNOWN_SECTION: reason = "unknown section"; break;
        case CLEARTTY_CONFIG_ERROR_UNKNOWN_KEY: reason = "unknown setting"; break;
        case CLEARTTY_CONFIG_ERROR_INVALID_VALUE: reason = "invalid value"; break;
        case CLEARTTY_CONFIG_ERROR_RANGE: reason = "value out of range"; break;
        case CLEARTTY_CONFIG_ERROR_REQUIRED: reason = "required setting missing"; break;
        case CLEARTTY_CONFIG_ERROR_INCLUDE_CYCLE: reason = "include cycle"; break;
        case CLEARTTY_CONFIG_ERROR_INCLUDE_LIMIT: reason = "include limit reached"; break;
        default: break;
        }
        throw std::runtime_error(error + " (" + reason + ")");
    }
    return source;
}

std::string points_label(float points) {
    char digits[64];
    const auto result = std::to_chars(digits, digits + sizeof(digits), points, std::chars_format::fixed);
    return {digits, result.ptr};
}

std::string format_value(bool value) { return value ? "true" : "false"; }
std::string format_value(int value) { return std::to_string(value); }
std::string format_value(uint64_t value) { return value ? std::to_string(value) : ""; }
std::string format_value(float value) { return points_label(value); }
std::string format_value(vstr value) { return string(value); }
std::string format_value(uint32_t rgba) {
    char color[8];
    std::snprintf(color, sizeof(color), "#%06x", static_cast<unsigned>(rgba >> 8));
    return color;
}
std::string format_value(const cleartty_font_axes& axes) {
    std::string text;
    for (uint32_t i = 0; i < axes.count; ++i) {
        if (i) text += ',';
        const auto& axis = axes.values[i];
        for (int shift : {24, 16, 8, 0}) text += static_cast<char>((axis.tag >> shift) & 255);
        text += ":" + points_label(axis.value);
    }
    return text.empty() ? "none" : text;
}

std::vector<SettingOption> themes(const cleartty_config_file& root, const cleartty_config& config,
                                  const std::string& installed_themes) {
    namespace fs = std::filesystem;
    const auto base = fs::u8path(root.path.data).parent_path();
    const std::array directories{base / "themes", base / "share/cleartty/themes",
        base.parent_path() / "share/cleartty/themes", fs::u8path(installed_themes)};
    const auto current = fs::u8path(string(config.app.theme)).stem().u8string();
    std::string current_label = "Built-in colors";
    if (config.app.theme_light.len) current_label = "Follow system";
    else if (!current.empty()) current_label = "Current: " + current;
    std::vector<SettingOption> options{{std::move(current_label), {}}};
    const std::array presets{
        SettingOption{"Dark", "dark.ini"}, SettingOption{"Dracula", "dracula.ini"},
        SettingOption{"Gruvbox Dark", "gruvbox-dark.ini"}, SettingOption{"Nord", "nord.ini"},
        SettingOption{"One Dark", "onedark.ini"}, SettingOption{"Solarized Dark", "solarized-dark.ini"},
        SettingOption{"Solarized Light", "solarized-light.ini"}};
    std::string light, dark;
    for (const auto& preset : presets) {
        for (const auto& directory : directories) {
            if (directory.empty()) continue;
            auto path = directory / preset.value;
            fs_stat_t info{};
            if (fs_stat(path.u8string().c_str(), &info) != 0 || !info.is_file) continue;
            const auto relative = path.lexically_relative(base);
            const auto value = (relative.empty() ? path : relative).generic_u8string();
            options.push_back({preset.label, value});
            if (preset.value == "solarized-light.ini") light = value;
            if (preset.value == "dark.ini") dark = value;
            break;
        }
    }
    if (!config.app.theme_light.len && !light.empty() && !dark.empty())
        options.insert(options.begin() + 1, SettingOption{"Follow system", std::move(light), std::move(dark)});
    if (!current.empty() || config.app.theme_light.len) options.push_back({"Built-in colors", {}});
    return options;
}

SettingOption file_option(std::string value) {
    auto name = std::filesystem::u8path(value).filename().u8string();
    return {u8"File · " + name, std::move(value), {}, SettingOption::Kind::FontFile};
}

}

SettingsConfig::SettingsConfig(const char* path, const std::string& installed_themes)
    : installed_themes_(installed_themes) {
    cleartty_config config;
    source_.reset(load(path, config));
    check(cleartty_config_source_file_at(source_.get(), 0, &root_));
    (void)canvas_system_theme(&system_dark_);
    populate(config, source_.get(), {root_->text.data, root_->text.len});
    baseline_ = entries_;
}

void SettingsConfig::populate(const cleartty_config& config, const cleartty_config_source* source, std::string_view text) {
    canvas_startup_theme(&config, source, &theme_);
#define READ_SETTING(kind, section, type, member, initial, low, high, update) \
    entries_.push_back({#section, #member, format_value(config.section.member), IniSetting::Kind::kind, low, high});
    CLEARTTY_CONFIG_FIELDS(READ_SETTING)
#undef READ_SETTING
    set_system_theme(system_dark_);
    system_theme_ = config.app.theme_light.len != 0;
    choices_[static_cast<size_t>(Setting::Theme)].options = themes(*root_, config, installed_themes_);
    auto& profile = choices_[static_cast<size_t>(Setting::Profile)];
    if (config.app.command.len || !config.app.default_profile.len)
        profile.options.push_back({"Default command", {}});
    for (size_t i = 0; i < cleartty_config_profile_count(source); ++i) {
        const cleartty_profile_config* entry = nullptr;
        check(cleartty_config_profile_at(source, i, &entry));
        if (vstr_ieq(entry->id, config.app.default_profile)) profile.selected = profile.original = profile.options.size();
        profile.options.push_back({string(entry->title), string(entry->id)});
#define READ_PROFILE(kind, section, type, member, initial, low, high, update) \
        entries_.push_back({"profile." + string(entry->id), #member, string(entry->member), IniSetting::Kind::TEXT, low, high});
        Replay(CLEARTTY_PROFILE_CONFIG_SCHEMA, READ_PROFILE)
#undef READ_PROFILE
    }
    for (size_t i = 0; i < cleartty_config_hint_count(source); ++i) {
        const cleartty_hint_rule* rule = nullptr;
        check(cleartty_config_hint_at(source, i, &rule));
#define READ_HINT(member, maximum) \
        entries_.push_back({"hint." + string(rule->config.id), #member, string(rule->config.member), IniSetting::Kind::TEXT, 0, maximum});
        Replay(CLEARTTY_HINT_CONFIG_SCHEMA, READ_HINT)
#undef READ_HINT
    }
    auto overrides = previous_values(text);
    for (auto& entry : entries_) entry.overridden = overrides.find(entry.section, entry.key) != overrides.end();
    auto& bar = choices_[static_cast<size_t>(Setting::TabBar)];
    bar.options = {{"Top", "top"}, {"Bottom", "bottom"}};
    bar.selected = bar.original = vstr_ieq(config.window.tab_bar_position, vstr_from_cstr("bottom")) ? 1 : 0;
    auto& size = choices_[static_cast<size_t>(Setting::FontSize)];
    for (int points : {9, 10, 11, 12, 13, 14, 16, 18, 20, 24, 28, 32}) {
        auto value = points_label(static_cast<float>(points));
        if (config.font.size_pt == static_cast<float>(points)) size.selected = size.original = size.options.size();
        size.options.push_back({value + " pt", value});
    }
    if (size.options[size.original].value != points_label(config.font.size_pt)) {
        const auto value = points_label(config.font.size_pt);
        size.selected = size.original = size.options.size();
        size.options.push_back({value + " pt", value});
    }
    auto& ligatures = choices_[static_cast<size_t>(Setting::Ligatures)];
    ligatures.options = {{"On", "true"}, {"Off", "false"}};
    ligatures.selected = ligatures.original = config.font.ligatures ? 0 : 1;
    auto& primary = choices_[static_cast<size_t>(Setting::FontFamily)].options;
    if (config.font.file.len != 0) {
        primary.push_back(file_option(string(config.font.file)));
    } else {
        auto family = string(config.font.family);
        primary.push_back({u8"System · " + family, family});
    }
    auto& fallback = choices_[static_cast<size_t>(Setting::FontFallback)].options;
    cleartty_font_families names{};
    check(cleartty_font_families_parse(config.font.fallback_families, &names));
    if (config.font.fallback_file.len) {
        auto file = file_option(string(config.font.fallback_file));
        if (names.count) file.label += " + " + string(config.font.fallback_families);
        fallback.push_back(std::move(file));
    }
    if (names.count != 0) {
        auto value = string(config.font.fallback_families);
        fallback.push_back({u8"System · " + value, value});
    }
    fallback.push_back({"None", "none"});
}

void SettingsConfig::set_system_theme(bool dark) {
    system_dark_ = dark;
    // A system pair leaves the base config's colors at their defaults.
    // Show the same fully composed colors as the live appearance preview.
    const auto& colors = preview();
    for (auto& entry : entries_) {
        if (entry.kind != IniSetting::Kind::COLOR) continue;
#define SHOW_COLOR(kind, section, type, member, initial, low, high, update) \
        if (entry.key == #member) entry.value = format_value(colors.member);
        Replay(CLEARTTY_COLORS_CONFIG_SCHEMA, SHOW_COLOR)
#undef SHOW_COLOR
#define SHOW_PALETTE(kind, section, type, member, initial, low, high, update) \
        if (entry.key == #member) entry.value = format_value(colors.palette.member);
        Replay(CLEARTTY_PALETTE_CONFIG_SCHEMA, SHOW_PALETTE)
#undef SHOW_PALETTE
    }
}

const SettingChoice& SettingsConfig::choice(Setting field) const { return choices_[static_cast<size_t>(field)]; }

bool SettingsConfig::changed(Setting field) const {
    const auto& value = choice(field);
    return staged_[static_cast<size_t>(field)] || value.selected != value.original;
}

void SettingsConfig::select_font_file(Setting field, const std::string& path) {
    if (field != Setting::FontFamily && field != Setting::FontFallback) throw std::invalid_argument("Expected a font picker");
    if (path.empty()) return;
    auto& options = choices_[static_cast<size_t>(field)].options;
    auto it = std::find_if(options.begin(), options.end(), [&](const auto& option) {
        return option.kind == SettingOption::Kind::FontFile && option.value == path;
    });
    if (it == options.end()) {
        options.push_back(file_option(path));
        select(field, options.size() - 1);
    } else select(field, static_cast<size_t>(it - options.begin()));
}

bool SettingsConfig::picker_changes() const {
    for (const auto& choice : choices_) if (choice.selected != choice.original) return true;
    return false;
}

bool SettingsConfig::dirty() const { return draft_.has_value() || picker_changes(); }

bool SettingsConfig::restart_required() const {
    return restart_ || changed(Setting::Profile) || changed(Setting::FontSize) || changed(Setting::Ligatures) ||
        changed(Setting::FontFamily) || changed(Setting::FontFallback);
}

std::string SettingsConfig::document() const {
    std::string_view root = draft_ ? std::string_view(*draft_) : std::string_view(root_->text.data, root_->text.len);
    if (!picker_changes()) return std::string(root);
    Values values = previous_values(root);
    for (size_t i = 0; i < field_count; ++i) {
        const auto& choice = choices_[i];
        if (choice.selected == choice.original) continue;
        values.picker(i) = quote_ini_value(choice.options[choice.selected].value);
    }
    const auto& family = choice(Setting::FontFamily);
    if (family.selected != family.original) {
        const auto& selected = family.options[family.selected];
        const bool file = selected.kind == SettingOption::Kind::FontFile;
        if (file) values.at("font", "family") = "\"\"";
        values.picker(font_file_key) = file ? quote_ini_value(selected.value) : "\"\"";
        for (size_t i = font_file_key + 1; i < font_axes_key; ++i) values.picker(i) = "\"\"";
        values.picker(font_axes_key) = "none";
    }
    const auto& fallback = choice(Setting::FontFallback);
    if (fallback.selected != fallback.original) {
        const auto& selected = fallback.options[fallback.selected];
        const bool file = selected.kind == SettingOption::Kind::FontFile;
        if (file) values.at("font", "fallback_families") = "\"none\"";
        if (file || fallback.options[fallback.original].kind == SettingOption::Kind::FontFile)
            values.at("font", "fallback_file") = file ? quote_ini_value(selected.value) : "\"\"";
    }
    const auto theme_index = static_cast<size_t>(Setting::Theme);
    const auto& theme = choices_[theme_index];
    if (theme.selected != theme.original) {
        const auto& selected = theme.options[theme.selected];
        if (!selected.dark_theme.empty()) {
            values.picker(theme_index) = "\"\"";
            values.picker(theme_light_key) = quote_ini_value(selected.value);
            values.picker(theme_dark_key) = quote_ini_value(selected.dark_theme);
        } else if (system_theme_) {
            values.picker(theme_light_key) = "\"\"";
            values.picker(theme_dark_key) = "\"\"";
        }
    }
    return compose(root, values);
}

void SettingsConfig::sync() {
    if (picker_changes()) set_document(document());
}

void SettingsConfig::set_value(size_t index, std::optional<std::string> value) {
    sync();
    const auto& entry = entries_.at(index);
    if (value && *value == entry.value) return;
    const auto current = document();
    std::string_view root(current);
    auto values = previous_values(root);
    if (!value) {
        if (!entry.overridden) return;
        values.remove(entry.section, entry.key);
        // A picker may have masked an inherited, mutually exclusive source.
        // Undo its clearing assignment together with the selected source.
        if (entry.section == "font" && (entry.key == "file" || entry.key == "family"))
            values.remove("font", entry.key == "file" ? "family" : "file", true);
        if (entry.section == "font" && entry.key == "fallback_file") {
            auto it = values.find("font", "fallback_families");
            if (it != values.end() && it->encoded == "\"none\"") values.erase(it);
        }
        if (entry.section == "font" && entry.key == "fallback_families")
            values.remove("font", "fallback_file", true);
        if (entry.section == "app" && entry.key == "theme") {
            values.remove("app", "theme_light", true);
            values.remove("app", "theme_dark", true);
        }
        if (entry.section == "app" && (entry.key == "theme_light" || entry.key == "theme_dark")) {
            values.remove("app", "theme_light");
            values.remove("app", "theme_dark");
            values.remove("app", "theme", true);
        }
    } else {
        values.at(entry.section, entry.key) = quote_ini_value(*value);
        if (entry.section == "font" && !value->empty()) {
            if (entry.key == "file") values.at("font", "family") = "\"\"";
            if (entry.key == "family") values.at("font", "file") = "\"\"";
        }
        if (entry.section == "app" && entry.key == "theme" && system_theme_) {
            values.picker(theme_light_key) = "\"\"";
            values.picker(theme_dark_key) = "\"\"";
        }
    }
    set_document(compose(root, values));
}

void SettingsConfig::set_document(std::string text) {
    // Rebuild all derived state before publishing any changes. Keep the
    // original disk snapshot alive for the compare-and-replace at Save.
    cleartty_config config;
    const std::unique_ptr<cleartty_config_source, decltype(&cleartty_config_source_destroy)> parsed(
        load(path(), config, root_, vstr_from_buf(text.data(), text.size())), cleartty_config_source_destroy);
    if (!config.app.command.len && !config.app.default_profile.len)
        throw std::runtime_error("Set app.command or app.default_profile.");
    if (!config.font.file.len && !config.font.family.len)
        throw std::runtime_error("Set font.file or font.family.");
    if (config.limits.tabs_max >= UINT32_MAX) throw std::runtime_error("tabs_max exceeds the desktop tab limit.");
    SettingsConfig next;
    next.root_ = root_;
    next.installed_themes_ = installed_themes_;
    next.system_dark_ = system_dark_;
    next.populate(config, parsed.get(), text);
    if (text != std::string_view(root_->text.data, root_->text.len)) next.draft_ = std::move(text);
    next.restart_ = next.entries_.size() != baseline_.size();
    for (size_t i = 0; i < next.entries_.size(); ++i) {
        const auto& entry = next.entries_[i];
        if (i < baseline_.size() && entry.section == baseline_[i].section && entry.key == baseline_[i].key &&
            entry.value == baseline_[i].value) continue;
        for (size_t k = 0; k < field_count; ++k)
            if (entry.section == sections[k] && entry.key == keys[k]) next.staged_[k] = true;
        if (entry.section == "font" && entry.key == "file") next.staged_[static_cast<size_t>(Setting::FontFamily)] = true;
        if (entry.section == "font" && entry.key == "fallback_file") next.staged_[static_cast<size_t>(Setting::FontFallback)] = true;
        if (entry.section == "palette" || entry.section == "colors" ||
            (entry.section == "app" && entry.key.compare(0, 5, "theme") == 0))
            next.staged_[static_cast<size_t>(Setting::Theme)] = true;
        else if (entry.section != "window" || entry.key != "tab_bar_position")
            next.restart_ = true;
        if (entry.section == "font" || (entry.section == "renderer" && entry.key == "atlas_size"))
            next.validate_font_ = true;
    }
    next.baseline_ = std::move(baseline_);
    next.source_ = std::move(source_);
    *this = std::move(next);
}

void SettingsConfig::select(Setting field, size_t index) {
    auto& choice = choices_.at(static_cast<size_t>(field));
    if (index >= choice.options.size() || index == choice.selected || choice.options[index].kind == SettingOption::Kind::Browse) return;
    const size_t previous = choice.selected;
    choice.selected = index;
    if (field != Setting::Theme) return;
    try {
        cleartty_config config;
        auto text = document();
        const std::unique_ptr<cleartty_config_source, decltype(&cleartty_config_source_destroy)> parsed(
            load(path(), config, root_, vstr_from_buf(text.data(), text.size())), cleartty_config_source_destroy);
        canvas_startup_theme(&config, parsed.get(), &theme_);
    } catch (...) {
        choice.selected = previous;
        throw;
    }
}

static SettingsConfig::PreviewFont staged_font(const cleartty_config& config, const cleartty_config_source* source) {
    cleartty_font* font = nullptr;
    if (const char* error = canvas_startup_open_font(&config, source, &font)) throw std::runtime_error(error);
    return SettingsConfig::PreviewFont(font, canvas_font_close);
}

std::future<SettingsConfig::PreviewFont> SettingsConfig::preview_font() const {
    cleartty_config config;
    auto text = document();
    const auto bytes = vstr_from_buf(text.data(), text.size());
    std::unique_ptr<cleartty_config_source, decltype(&cleartty_config_source_destroy)> parsed(
        load(root_->path.data, config, root_, bytes), cleartty_config_source_destroy);
    // The parsed snapshot owns all the strings borrowed by config. No worker
    // touches the page, its mutable choices, or the window's graphics context.
    return std::async(std::launch::async, [config, source = std::move(parsed)] {
        return staged_font(config, source.get());
    });
}

void SettingsConfig::save() const {
    if (!dirty()) return;
    auto text = document();
    const auto bytes = vstr_from_buf(text.data(), text.size());
    cleartty_config config;
    const std::unique_ptr<cleartty_config_source, decltype(&cleartty_config_source_destroy)> parsed(
        load(root_->path.data, config, root_, bytes), cleartty_config_source_destroy);
    // A larger size can exhaust the configured atlas even with the same family.
    if (validate_font_ || changed(Setting::FontFamily) || changed(Setting::FontFallback) || changed(Setting::FontSize))
        (void)staged_font(config, parsed.get());
    bool published = false;
    const auto status = native_config_replace(cleartty_heap_allocator(), root_, bytes, &published);
    if (status == CLEARTTY_INVALID_STATE) throw std::runtime_error("The INI changed on disk. Reopen Settings to refresh it.");
    if (status == CLEARTTY_TIMEOUT) throw std::runtime_error("The INI is being saved by another ClearTTY window.");
    if (status != CLEARTTY_OK && published) throw std::runtime_error("The INI was replaced, but durability could not be confirmed.");
    check(status);
}

}
