#include "settings_config.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__linux__)
#include <fontconfig/fontconfig.h>
#elif defined(__APPLE__)
#include <CoreText/CoreText.h>
#endif

namespace cleartty {
namespace {
namespace fs = std::filesystem;

std::string folded(std::string name) {
    for (char& ch : name) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return name;
}

struct Families {
    std::map<std::string, std::string> names;
    void add(std::string name) {
        if (name.empty() || name.front() == '@' || name.find(',') != name.npos) return;
        const auto key = folded(name);
        names.emplace(key, std::move(name));
    }
};

#if defined(_WIN32)
int CALLBACK collect_family(const LOGFONTW* font, const TEXTMETRICW*, DWORD type, LPARAM data) {
    if ((type & RASTER_FONTTYPE) || font->lfFaceName[0] == L'@') return 1;
    char name[4 * LF_FACESIZE];
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, font->lfFaceName, -1, name, sizeof(name), nullptr, nullptr)) {
        // Keep the same spellings used by ClearTTY's Windows discovery adapter.
        try {
            auto& families = *reinterpret_cast<Families*>(data);
            if (std::wstring_view(font->lfFaceName) == L"\u5b8b\u4f53") families.add("SimSun");
            else if (std::wstring_view(font->lfFaceName) == L"\u65b0\u5b8b\u4f53") families.add("NSimSun");
            else families.add(name);
        } catch (...) { return 0; } // Never unwind through a system callback.
    }
    return 1;
}
#endif

// Enumerate names only. The selected font goes through the normal asynchronous
// preview and save checks for weight, size and glyph atlas compatibility.
Families installed_families() {
    Families result;
#if defined(_WIN32)
    if (HDC dc = GetDC(nullptr)) {
        LOGFONTW filter{};
        filter.lfCharSet = DEFAULT_CHARSET;
        EnumFontFamiliesExW(dc, &filter, collect_family, reinterpret_cast<LPARAM>(&result), 0);
        ReleaseDC(nullptr, dc);
    }
#elif defined(__linux__)
    std::unique_ptr<FcPattern, decltype(&FcPatternDestroy)> pattern(FcPatternCreate(), FcPatternDestroy);
    std::unique_ptr<FcObjectSet, decltype(&FcObjectSetDestroy)> fields(FcObjectSetBuild(FC_FAMILY, nullptr), FcObjectSetDestroy);
    if (!pattern || !fields) return result;
    std::unique_ptr<FcFontSet, decltype(&FcFontSetDestroy)> fonts(
        FcFontList(nullptr, pattern.get(), fields.get()), FcFontSetDestroy);
    for (int i = 0; fonts && i < fonts->nfont; ++i) {
        FcChar8* family = nullptr;
        if (FcPatternGetString(fonts->fonts[i], FC_FAMILY, 0, &family) == FcResultMatch)
            result.add(reinterpret_cast<const char*>(family));
    }
#elif defined(__APPLE__)
    std::unique_ptr<const __CFArray, decltype(&CFRelease)> fonts(CTFontManagerCopyAvailableFontFamilyNames(), CFRelease);
    for (CFIndex i = 0; fonts && i < CFArrayGetCount(fonts.get()); ++i) {
        char name[512];
        auto family = static_cast<CFStringRef>(CFArrayGetValueAtIndex(fonts.get(), i));
        if (CFStringGetCString(family, name, sizeof(name), kCFStringEncodingUTF8)) result.add(name);
    }
#endif
    return result;
}

bool font_file(const fs::path& path) {
    static const std::set<std::string> extensions{".ttf", ".otf", ".ttc", ".otc", ".woff", ".woff2",
        ".fon", ".fnt", ".bdf", ".pcf"};
    return extensions.count(folded(path.extension().u8string())) != 0;
}

std::vector<SettingOption> shared_fonts(const fs::path& base, const std::string& themes) {
    std::vector<fs::path> roots{base / "fonts", base / "assets/fonts", base / "shared/fonts",
        base / "external/fonts", base / "shared/external", base / "share/fonts", base / "share/cleartty/fonts",
        base.parent_path() / "share/cleartty/fonts"};
    if (!themes.empty()) roots.push_back(fs::u8path(themes).parent_path() / "fonts");
    std::set<fs::path> visited;
    std::vector<SettingOption> files;
    for (const auto& directory : roots) {
        if (!visited.insert(directory.lexically_normal()).second) continue;
        std::error_code ec;
        // Include package subdirectories (e.g. SymbolsOnly) without following
        // directory symlinks or walking arbitrary external directories.
        fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec), end;
        for (size_t scanned = 0; !ec && it != end && scanned < 4096; it.increment(ec), ++scanned) {
            if (it.depth() >= 2) it.disable_recursion_pending();
            const auto& path = it->path();
            if (!font_file(path) || !it->is_regular_file(ec)) continue;
            auto relative = path.lexically_relative(base);
            auto value = (relative.empty() ? path : relative).generic_u8string();
            if (value.size() > 4096 || !vstr_utf8_valid(vstr_from_buf(value.data(), value.size()))) continue;
            files.push_back({u8"Shared · " + path.filename().u8string(), std::move(value), {}, SettingOption::Kind::FontFile});
        }
    }
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        // Put regular faces before companion styles for the default weight.
        const bool regular_a = a.label.find("Regular") != std::string::npos;
        const bool regular_b = b.label.find("Regular") != std::string::npos;
        if (regular_a != regular_b) return regular_a;
        return a.label == b.label ? a.value < b.value : a.label < b.label;
    });
    return files;
}
}

void SettingsConfig::discover_fonts() {
    if (fonts_discovered_) return;
    const auto files = shared_fonts(fs::u8path(path()).parent_path(), installed_themes_);
    const auto families = installed_families();
    const auto choices = [&](Setting field) {
        auto options = choice(field).options;
        std::set<std::string> known;
        for (const auto& option : options) known.insert(folded(option.value));
#ifdef _WIN32
        options.push_back({u8"Browse font files…", {}, {}, SettingOption::Kind::Browse});
#else
        options.push_back({u8"Enter font file path…", {}, {}, SettingOption::Kind::Browse});
#endif
        for (const auto& option : files)
            if (!known.count(folded(option.value))) options.push_back(option);
        for (const auto& [key, name] : families.names)
            if (!known.count(key)) options.push_back({u8"System · " + name, name});
        return options;
    };
    auto primary = choices(Setting::FontFamily);
    auto fallback = choices(Setting::FontFallback);
    choices_[static_cast<size_t>(Setting::FontFamily)].options.swap(primary);
    choices_[static_cast<size_t>(Setting::FontFallback)].options.swap(fallback);
    fonts_discovered_ = true;
}

}
