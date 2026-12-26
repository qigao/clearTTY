#ifndef CLEARTTY_GCANVAS_SETTINGS_TREE_HPP
#define CLEARTTY_GCANVAS_SETTINGS_TREE_HPP

#include "settings_config.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <set>
#include <stdexcept>

namespace cleartty {

enum class SettingsPanel { Theme, Fonts, Startup, Window, Details, File };

// Visible rows are a projection of the INI, never a second copy of the draft.
// Only paths survive a rebuild. Entry indices refer to the current snapshot.
class SettingsTree {
public:
    struct Row {
        std::string path;
        std::optional<size_t> entry;
        int parent, depth;
        bool expanded = false;
        int settings = 0, overrides = 0;
        int first_match = 0;
    };

    const Row& operator[](int index) const { return rows_.at(index); }
    int size() const { return static_cast<int>(rows_.size()); }
    int matches() const { return static_cast<int>(matches_.size()); }
    size_t entry_at(int branch, int offset) const { return matches_.at(rows_.at(branch).first_match + offset); }
    int section(int index) const { return rows_.at(index).entry ? rows_[index].parent : index; }
    SettingsPanel panel(int index) const {
        if (!size() || rows_[index].entry) return SettingsPanel::Details;
        const auto& path = rows_[index].path;
        // Keep filtered key results directly editable. A category search
        // opens the same controls as selecting the category in the tree.
        if (!query_.empty() && query_ != path && !(path == "theme" && query_ == "app_theme") &&
            !(path == "app" && query_ == "startup"))
            return SettingsPanel::Details;
        if (path == "theme") return SettingsPanel::Theme;
        if (path == "font") return SettingsPanel::Fonts;
        if (path == "app") return SettingsPanel::Startup;
        if (path == "window") return SettingsPanel::Window;
        return SettingsPanel::Details;
    }
    bool any_open() const {
        return std::any_of(rows_.begin(), rows_.end(), [](const Row& row) { return row.expanded; });
    }
    int first_result() const {
        if (!query_.empty() && panel(0) == SettingsPanel::Details) {
            for (int i = 0; i < size(); ++i) if (rows_[i].entry) return i;
        }
        return 0;
    }

    void toggle(int index) {
        const auto& row = rows_.at(index);
        if (row.entry) return;
        auto& exceptions = expansion().exceptions;
        if (!exceptions.erase(row.path)) exceptions.insert(row.path);
    }
    void expand_all(bool open) { expansion() = {open, {}}; }

    // Detail rows remain accessible when a branch is folded. Open only
    // their ancestors before moving keyboard focus to the chosen field.
    int select(const std::vector<IniSetting>& entries, size_t index) {
        const auto section = section_path(entries.at(index));
        auto& state = expansion();
        const auto open = [&](const std::string& path) {
            if (state.all) state.exceptions.erase(path);
            else state.exceptions.insert(path);
        };
        open(section.substr(0, section.find('.')));
        if (section.find('.') != std::string::npos) open(section);
        rebuild(entries, query_);
        for (int i = 0; i < size(); ++i) if (rows_[i].entry == index) return i;
        throw std::logic_error("Setting is outside the current filter");
    }

    void rebuild(const std::vector<IniSetting>& entries, const std::string& filter) {
        auto query = normalized(filter);
        if (query == "fonts" || query.compare(0, 6, "fonts_") == 0) query.erase(4, 1);
        // Accept both the group labels and the singular INI prefixes.
        for (std::string_view plural : {"profiles", "hints"}) {
            if (query.compare(0, plural.size(), plural) == 0 &&
                (query.size() == plural.size() || query[plural.size()] == '_')) {
                query.replace(plural.size() - 1, 1, query.size() == plural.size() ? "_" : "");
                break;
            }
        }
        if (query != query_) {
            query_ = query;
            search_ = {true, {}};
        }
        rows_.clear();
        matches_.clear();
        // Put the graphical categories first without changing the indices
        // used for edits, overrides or the order of profiles and hints.
        constexpr std::array<std::string_view, 4> priority{"theme", "font", "app", "window"};
        std::array<std::vector<size_t>, priority.size() + 1> groups;
        for (size_t i = 0; i < entries.size(); ++i) {
            const auto& entry = entries[i];
            const auto path = section_path(entry);
            const auto name = path.substr(0, path.find('.'));
            if (!query_.empty() && normalized(entry.name()).find(query_) == std::string::npos) {
                const auto alias = path == "app" ? "startup" : path;
                if (normalized(alias + "." + entry.key).find(query_) == std::string::npos) continue;
            }
            const auto position = std::find(priority.begin(), priority.end(), name);
            groups[position - priority.begin()].push_back(i);
        }
        int root = -1, section = -1;
        for (const auto& indices : groups) for (size_t i : indices) {
            const auto& entry = entries[i];
            const auto path = section_path(entry);
            const auto dot = path.find('.');
            const auto name = path.substr(0, dot);
            matches_.push_back(i);
            if (root < 0 || rows_[root].path != name) {
                root = branch(name, -1);
                section = -1;
            }
            if (!include(root, entry)) continue;
            int parent = root;
            if (dot != std::string::npos) {
                if (section < 0 || rows_[section].path != path)
                    section = branch(path, root);
                if (!include(section, entry)) continue;
                parent = section;
            }
            rows_.push_back({entry.name(), i, parent, rows_[parent].depth + 1, false, 0, 0, matches() - 1});
        }
    }

private:
    struct Expansion {
        bool all = false;
        std::set<std::string> exceptions;
    };
    Expansion normal_, search_{true, {}};
    std::string query_;
    std::vector<Row> rows_;
    std::vector<size_t> matches_;

    static std::string section_path(const IniSetting& entry) {
        if (entry.section == "app" && (entry.key == "theme" || entry.key == "theme_light" || entry.key == "theme_dark"))
            return "theme.files";
        if (entry.section == "colors" || entry.section == "palette") return "theme." + entry.section;
        return entry.section;
    }

    Expansion& expansion() { return query_.empty() ? normal_ : search_; }
    int branch(const std::string& path, int parent) {
        const auto& state = expansion();
        const bool open = state.all != (state.exceptions.count(path) != 0);
        rows_.push_back({path, std::nullopt, parent, parent < 0 ? 0 : rows_[parent].depth + 1, open, 0, 0, matches() - 1});
        return size() - 1;
    }
    bool include(int index, const IniSetting& entry) {
        auto& row = rows_[index];
        ++row.settings;
        if (entry.overridden) ++row.overrides;
        return row.expanded;
    }
    static std::string normalized(std::string text) {
        for (auto& c : text)
            c = c == ' ' || c == '.' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    }
};

}
#endif
