#include "settings_page.hpp"
#include "settings_icons.hpp"
#include "settings_ui.hpp"
#include "terminal_view.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>

namespace cleartty {
using namespace settings_ui;
namespace {

constexpr const char* pages[]{"All settings", "INI file"};
constexpr int page_count = static_cast<int>(std::size(pages));
constexpr int all_settings = 0, ini_file = 1;
constexpr const char* field_names[]{"Color scheme", "Default profile", "Tab bar position", "Font size", "Font ligatures",
                                    "Primary font", "Fallback font", "New tabs and splits", "Light theme", "Dark theme"};

constexpr int field_top = 104;
constexpr int min_footer = 54;
constexpr int option_height = 32;
constexpr int option_limit = 6;
constexpr int line_height = 18;

int visible_options(int height, int count) {
    return std::min(count, std::clamp((height - 4) / option_height, 1, option_limit));
}

struct Layout {
    float width, height, body, right, bottom, editor_left, editor_width;
    bool fonts;
    Layout(int w, int h, int footer, SettingsPanel panel) : width(static_cast<float>(w)), height(static_cast<float>(h)),
        body(tree_width(width) + (w < 600 ? 10 : 20)), right(width - (w < 600 ? 12 : 22)),
        bottom(std::max(0.f, height - footer)), editor_left(panel == SettingsPanel::File ? (w < 500 ? 12.f : 23.f) : 0),
        editor_width(width - 2 * editor_left), fonts(panel == SettingsPanel::Fonts) {}
    Rect nav(int i) const {
        const float step = std::min(136.f, width / 3);
        return {width - (page_count - i) * step, 0, step, tab_height};
    }
    Rect field(int i, int scroll) const { return {body, field_top + i * 66.f - scroll, right - body, 54}; }
    Rect value(int i, int scroll) const {
        const auto row = field(i, scroll);
        if (row.w < 300) return {row.x + 8, row.y + 23, row.w - 16, 28};
        const float w = fonts ? std::min(410.f, row.w - 142) : std::min(320.f, row.w * .52f);
        return {right - 10 - w, row.y + 9, w, 36};
    }
    Rect save() const { return {width - 108, height - 42, 92, 34}; }
    Rect cancel() const { return {width - 206, height - 42, 88, 34}; }
    Rect dropdown(int i, int scroll, int visible) const {
        const auto anchor = value(i, scroll);
        const float h = static_cast<float>(visible * option_height);
        const float w = std::min(std::max(0.f, width - 12), std::max(anchor.w, 302.f));
        float y = anchor.y + anchor.h + 3;
        if (y + h > bottom && anchor.y >= h + 5) y = anchor.y - h - 3;
        const float limit = fonts && i < 2 && bottom >= h + 4 ? bottom : height;
        return {std::max(6.f, anchor.x + anchor.w - w), std::clamp(y, 2.f, std::max(2.f, limit - h - 2)), w, h};
    }
};

Rect scrollbar(Rect list, int length, int first, int visible) {
    const float h = std::max(12.f, list.h * visible / length);
    return {list.x + list.w - 9, list.y + (list.h - h) * first / (length - visible), 6, h};
}

// Only break at grapheme boundaries, including when a long path has no spaces.
std::vector<std::string> wrap(gcanvas::Context& context, const std::string& value, float width, int limit) {
    std::vector<std::string> lines;
    if (value.empty()) return lines;
    context.set_font_size(13);
    if (value.size() < 512 && context.measure_text(value).get_x() <= width) return {value};
    const auto input = vstr_from_buf(value.data(), value.size());
    size_t start = 0;
    while (start < value.size() && static_cast<int>(lines.size()) < limit) {
        size_t next = start, end = start, space = start;
        vstr cluster;
        while (unicode_grapheme_next(input, &next, &cluster) == SALTS_UNICODE_OK) {
            if (value[end] == ' ') space = end;
            if (end > start && context.measure_text(value.substr(start, next - start)).get_x() > width) {
                if (space > start) end = space;
                break;
            }
            end = next;
        }
        if (end == start) break;
        lines.push_back(value.substr(start, end - start));
        start = value.find_first_not_of(' ', end);
    }
    return lines;
}

void chevron(gcanvas::Context& context, Rect box, bool open) {
    const float x = box.x + box.w - 16, y = box.y + box.h / 2, dy = open ? -2.f : 2.f;
    gcanvas::Path path;
    path.move_to(x - 4, y - dy).line_to(x, y + dy).line_to(x + 4, y - dy);
    context.stroke_path(path, gcanvas::Paint::solid(open ? accent : quiet), 1.5f);
}

void preview(gcanvas::Context& context, const Layout& layout, int scroll, const canvas_theme& theme,
             bool dark, TerminalView* view) {
    const auto& colors = *canvas_theme_colors(&theme, dark);
    const float y = (theme.follows_system ? 329.f : 197.f) - scroll;
    const float width = layout.right - layout.body;
    text(context, layout.body, y - 24, theme.follows_system ?
        (dark ? "Dark theme preview" : "Light theme preview") : "Theme preview", quiet, 13);
    const Rect card{layout.body, y, width, 102};
    fill(context, card, rgba(colors.background));
    outline(context, card, line);
    const auto sample = [&](float x, float top, const char* label, uint32_t color) {
        if (view) view->draw_caption(card.x + x, y + top, label, rgba(color));
        else text(context, card.x + x, y + top, label, rgba(color));
    };
    const float cell = view ? view->measure_caption("M") : 8;
    sample(12, 11, "~  $ ls", colors.foreground);
    fill(context, {card.x + 12, y + 33, 4 * cell + 6, 20}, rgba(colors.selection_background));
    sample(15, 36, "src/", colors.selection_foreground);
    sample(15 + 6 * cell, 36, "README.md", cleartty_terminal_initial_color(&colors, 4));
    fill(context, {card.x + 15 + 16 * cell, y + 35, cell, 15}, rgba(colors.cursor));
    for (unsigned i = 0; i < 16; ++i) {
        const float step = std::max(0.f, (width - 24) / 16);
        fill(context, {card.x + 12 + i * step, y + 65, std::max(0.f, step - 2), 22},
             rgba(cleartty_terminal_initial_color(&colors, i)));
    }
}

}

SettingsPage::Picker SettingsPage::picker() const {
    switch (editor_.panel()) {
    case SettingsPanel::Theme:
        return {"Theme", config_.theme().follows_system ? 3 : 1, {Setting::Theme, Setting::ThemeLight, Setting::ThemeDark}};
    case SettingsPanel::Fonts:
        return {"Fonts", 4, {Setting::FontFamily, Setting::FontFallback, Setting::FontSize, Setting::Ligatures}};
    case SettingsPanel::Startup: return {"Startup", 2, {Setting::Profile, Setting::InheritDirectory}};
    case SettingsPanel::Window: return {"Window", 1, {Setting::TabBar}};
    default: return {"", 0, {}};
    }
}

const SettingChoice& SettingsPage::dropdown_choice() const {
    return config_.choice(picker().fields[*dropdown_]);
}

void SettingsPage::select_page(int page) {
    dropdown_.reset();
    drag_.reset();
    focus_ = {Target::Panel};
    if (page == page_) return;
    try {
        const auto previous = editor_.panel();
        editor_.commit(config_);
        config_.sync();
        editor_.open(config_, page == ini_file);
        page_ = page;
        error_.clear();
        update_panel(previous);
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}

void SettingsPage::update_panel(SettingsPanel previous) {
    const auto panel = editor_.panel();
    if (panel == previous) return;
    scroll_ = 0;
    content_height_ = field_top + picker().count * 66;
    refresh_font_ = true;
    sample_ready_ = false;
    preview_error_.clear();
    if (panel == SettingsPanel::Fonts) config_.discover_fonts();
    if (panel == SettingsPanel::Details) editor_.sync(config_);
}

std::optional<Setting> SettingsPage::take_font_request() {
    auto request = font_request_;
    font_request_.reset();
    return request;
}

void SettingsPage::select_font_file(Setting field, const std::string& path) {
    if (path.empty()) return;
    config_.select_font_file(field, path);
    refresh_font_ = true;
    sample_ready_ = false;
    error_.clear();
    preview_error_.clear();
}

void SettingsPage::choose(size_t option) {
    const int field = *dropdown_;
    dropdown_.reset();
    focus_ = {Target::Field, field};
    try {
        const auto setting = picker().fields[field];
        if (config_.choice(setting).options.at(option).kind == SettingOption::Kind::Browse) {
#ifdef _WIN32
            font_request_ = setting;
#else
            config_.sync();
            focus_ = {Target::Panel};
            editor_.edit_named(config_, setting == Setting::FontFamily ? "font.file" : "font.fallback_file");
            update_panel(SettingsPanel::Fonts);
#endif
            return;
        }
        config_.select(setting, option);
        if (editor_.panel() == SettingsPanel::Fonts) {
            refresh_font_ = true;
            sample_ready_ = false;
            preview_error_.clear();
        }
        error_.clear();
    } catch (const std::exception& message) {
        error_ = message.what();
    }
}

SettingsResult SettingsPage::activate(Hit hit) {
    switch (hit.target) {
    case Target::Navigation: select_page(hit.index); break;
    case Target::Field: {
        const auto& choice = config_.choice(picker().fields[hit.index]);
        if (choice.options.size() < 2) break;
        dropdown_ = hit.index;
        font_search_.clear();
        option_focus_ = static_cast<int>(choice.selected);
        first_option_ = std::max(0, option_focus_ - option_limit + 1);
        break;
    }
    case Target::Option: choose(static_cast<size_t>(hit.index)); break;
    case Target::Panel: break;
    case Target::Scrollbar: break;
    case Target::Cancel: return SettingsResult::Cancel;
    case Target::Save:
        try {
            editor_.commit(config_);
            if (!config_.dirty()) break;
            config_.save();
            return SettingsResult::Saved;
        } catch (const std::exception& message) {
            error_ = message.what();
            focus_ = {Target::Panel};
        }
        break;
    case Target::None: break;
    }
    return SettingsResult::Continue;
}

void SettingsPage::focus_next(bool backwards, int height) {
    std::array<Hit, 8> order{};
    int length = 0;
    order[length++] = {Target::Navigation, page_};
    order[length++] = {Target::Panel};
    for (int i = 0; i < picker().count; ++i) {
        if (config_.choice(picker().fields[i]).options.size() > 1) order[length++] = {Target::Field, i};
    }
    order[length++] = {Target::Cancel, 0};
    order[length++] = {Target::Save, 0};
    const auto offset = static_cast<int>(std::find(order.begin(), order.begin() + length, focus_) - order.begin());
    focus_ = order[(offset + (backwards ? length - 1 : 1)) % length];
    reveal_field(height);
}

void SettingsPage::reveal_field(int height) {
    if (focus_.target == Target::Field) {
        const int row = field_top + focus_.index * 66;
        const int first_visible = std::clamp(row + 54 + footer_height_ - height, 0, row);
        scroll_ = std::clamp(scroll_, std::min(row - tab_height, first_visible), row - tab_height);
    }
}

void SettingsPage::reveal_option(int height) {
    if (!dropdown_) return;
    const int length = static_cast<int>(dropdown_choice().options.size());
    const int visible = visible_options(height, length);
    first_option_ = std::clamp(first_option_, std::max(0, option_focus_ - visible + 1),
                               std::min(option_focus_, length - visible));
}

void SettingsPage::scroll_options(int first, int height) {
    const int length = static_cast<int>(dropdown_choice().options.size());
    const int visible = visible_options(height, length);
    first_option_ = std::clamp(first, 0, length - visible);
    option_focus_ = std::clamp(option_focus_, first_option_, first_option_ + visible - 1);
}

void SettingsPage::insert(std::string_view text) {
    if (!typing()) return;
    try {
        const auto previous = editor_.panel();
        editor_.insert(config_, text);
        error_.clear();
        update_panel(previous);
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}

void SettingsPage::text_event(const gcanvas::text_input_event& event) {
    using gcanvas::text_input_kind;
    if (font_dropdown() && event.kind == text_input_kind::Commit && !event.text.empty()) {
        const auto now = std::chrono::steady_clock::now();
        if (now - last_search_ > std::chrono::milliseconds(1200)) font_search_.clear();
        last_search_ = now;
        if (font_search_.size() + event.text.size() > 256) return;
        font_search_ += event.text;
        const auto& options = dropdown_choice().options;
        for (size_t i = 0; i < options.size(); ++i) {
            auto name = std::string_view(options[i].value);
            if (options[i].kind == SettingOption::Kind::FontFile)
                name.remove_prefix(name.find_last_of("/\\") + 1);
            if (std::search(name.begin(), name.end(), font_search_.begin(), font_search_.end(),
                    [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) != name.end()) {
                option_focus_ = static_cast<int>(i);
                keyboard_ = true;
                break;
            }
        }
        return;
    }
    if (!typing()) return;
    if (event.kind == text_input_kind::CompositionStart) editor_.target.composition_id = event.composition_id;
    if (event.composition_id && event.composition_id != editor_.target.composition_id) return;
    editor_.preedit.clear();
    if (event.kind == text_input_kind::CompositionUpdate) editor_.preedit = event.text;
    if (event.kind == text_input_kind::CompositionEnd) editor_.target = {};
    if (event.kind == text_input_kind::Commit && !event.text.empty() &&
        (event.text.size() > 1 || static_cast<unsigned char>(event.text[0]) >= 32)) insert(event.text);
}

SettingsResult SettingsPage::key(const gcanvas::key_event& event, int height) {
    using namespace gcanvas;
    if (event.action != ACTION_PRESS && event.action != ACTION_REPEAT) return SettingsResult::Continue;
    keyboard_ = true;
    drag_.reset();
    editor_.end_scroll();
    text_drag_.reset();
    pressed_ = {};
    if (typing() && editor_.target.composition_id) return SettingsResult::Continue;
    const bool ctrl = (event.mods & (KEY_MOD_CONTROL | KEY_MOD_SUPER)) != 0 && !(event.mods & KEY_MOD_ALT);
    if (ctrl && event.key == KEY_TAB) {
        select_page((page_ + ((event.mods & KEY_MOD_SHIFT) ? page_count - 1 : 1)) % page_count);
        return SettingsResult::Continue;
    }
    if (ctrl && event.key == KEY_S) {
        dropdown_.reset();
        return activate({Target::Save});
    }
    if (ctrl && event.key == KEY_F) {
        select_page(all_settings);
        if (page_ == all_settings) {
            try {
                editor_.commit(config_);
                editor_.sync(config_);
                editor_.search();
                if (editor_.panel() == SettingsPanel::Fonts) config_.discover_fonts();
                error_.clear();
            } catch (const std::exception& e) {
                error_ = e.what();
            }
        }
        return SettingsResult::Continue;
    }
    if (focus_.target == Target::Panel && event.key != KEY_TAB) {
        try {
            const auto previous = editor_.panel();
            const bool enter = event.key == KEY_ENTER || event.key == KEY_KP_ENTER;
            if (picker().count && (enter || (!typing() && event.key == KEY_SPACE))) {
                if (event.action == ACTION_PRESS) {
                    editor_.focus_tree();
                    focus_ = {Target::Field, 0};
                    reveal_field(height);
                    return activate(focus_);
                }
                return SettingsResult::Continue;
            }
            if (!editor_.key(config_, event)) focus_ = {Target::Navigation, page_};
            error_.clear();
            update_panel(previous);
        } catch (const std::exception& e) {
            error_ = e.what();
        }
        return SettingsResult::Continue;
    }
    if (dropdown_) {
        const int length = static_cast<int>(dropdown_choice().options.size());
        const int visible = visible_options(height, length);
        switch (event.key) {
        case KEY_ESCAPE: dropdown_.reset(); break;
        case KEY_TAB:
            dropdown_.reset();
            focus_next((event.mods & KEY_MOD_SHIFT) != 0, height);
            break;
        case KEY_ENTER: case KEY_KP_ENTER: case KEY_SPACE:
            if (event.key == KEY_SPACE && font_dropdown() && !font_search_.empty() &&
                std::chrono::steady_clock::now() - last_search_ <= std::chrono::milliseconds(1200)) {
                if (font_search_.size() < 256) font_search_ += ' ';
                break;
            }
            if (event.action == ACTION_PRESS) choose(static_cast<size_t>(option_focus_));
            break;
        case KEY_UP: --option_focus_; break;
        case KEY_DOWN: ++option_focus_; break;
        case KEY_HOME: option_focus_ = 0; break;
        case KEY_END: option_focus_ = length - 1; break;
        case KEY_PAGE_UP: option_focus_ -= visible; break;
        case KEY_PAGE_DOWN: option_focus_ += visible; break;
        default: break;
        }
        option_focus_ = std::clamp(option_focus_, 0, length - 1);
        reveal_option(height);
        return SettingsResult::Continue;
    }
    switch (event.key) {
    case KEY_ESCAPE:
        if (event.action == ACTION_PRESS) return SettingsResult::Cancel;
        break;
    case KEY_TAB: focus_next((event.mods & KEY_MOD_SHIFT) != 0, height); break;
    case KEY_LEFT: case KEY_RIGHT: case KEY_UP: case KEY_DOWN:
        if (focus_.target == Target::Navigation)
            select_page((page_ + (event.key == KEY_DOWN || event.key == KEY_RIGHT ? 1 : page_count - 1)) % page_count);
        break;
    case KEY_PAGE_UP: case KEY_PAGE_DOWN:
        scroll_ = std::clamp(scroll_ + (event.key == KEY_PAGE_UP ? -1 : 1) * std::max(32, height - footer_height_ - 32),
                             0, std::max(0, content_height_ + footer_height_ - height));
        break;
    case KEY_ENTER: case KEY_KP_ENTER: case KEY_SPACE:
        if (event.action == ACTION_PRESS) {
            if (focus_.target == Target::Navigation) {
                focus_ = {Target::Panel};
                break;
            }
            const auto result = activate(focus_);
            reveal_option(height);
            return result;
        }
        break;
    default: break;
    }
    return SettingsResult::Continue;
}

SettingsPage::Hit SettingsPage::hit(double x, double y, int width, int height) const {
    const Layout layout(width, height, footer_height_, editor_.panel());
    if (dropdown_) {
        const int length = static_cast<int>(dropdown_choice().options.size());
        const int visible = visible_options(height, length);
        const auto box = layout.dropdown(*dropdown_, scroll_, visible);
        if (length > visible && box.contains(x, y) && x >= box.x + box.w - 14) return {Target::Scrollbar};
        if (box.contains(x, y)) return {Target::Option, first_option_ + static_cast<int>((y - box.y) / option_height)};
        return {};
    }
    if (layout.save().contains(x, y)) return {Target::Save, 0};
    if (layout.cancel().contains(x, y)) return {Target::Cancel, 0};
    if (y >= layout.bottom) return {};
    for (int i = 0; i < page_count; ++i) if (layout.nav(i).contains(x, y)) return {Target::Navigation, i};
    if (y < tab_height) return {};
    if (!picker().count || x < tree_width(layout.width)) {
        if (x >= layout.editor_left && x < layout.editor_left + layout.editor_width) return {Target::Panel};
    }
    for (int i = 0; i < picker().count; ++i) {
        if (layout.field(i, scroll_).contains(x, y) && config_.choice(picker().fields[i]).options.size() > 1)
            return {Target::Field, i};
    }
    return {};
}

void SettingsPage::move(double x, double y, gcanvas::Context* context) {
    if (x != pointer_x_ || y != pointer_y_) keyboard_ = false;
    pointer_x_ = x;
    pointer_y_ = y;
    editor_.drag_scroll(static_cast<float>(y));
    if (text_drag_ && context)
        editor_.click(config_, static_cast<float>(x) - text_drag_->left, static_cast<float>(y), text_drag_->width, context, true);
    if (drag_ && dropdown_)
        scroll_options(drag_->first + static_cast<int>(std::round((y - drag_->y) * drag_->rows_per_pixel)), drag_->height);
}

SettingsResult SettingsPage::click(const gcanvas::mouse_button_event& event, int width, int height, gcanvas::Context* context) {
    using namespace gcanvas;
    move(event.x, event.y, context);
    keyboard_ = false;
    if (event.button != MOUSE_BUTTON_LEFT) return SettingsResult::Continue;
    reveal_option(height);
    const auto target = hit(event.x, event.y, width, height);
    if (event.action == ACTION_PRESS) {
        pressed_ = target;
        drag_.reset();
        if (target.target != Target::Panel) {
            editor_.target = {};
            editor_.preedit.clear();
        }
        if (target.target == Target::Panel) {
            const Layout layout(width, height, footer_height_, editor_.panel());
            const float x = static_cast<float>(event.x) - layout.editor_left, y = static_cast<float>(event.y);
            const float w = layout.editor_width;
            editor_.layout(w, layout.bottom);
            if (editor_.start_scroll(x, y, w)) pressed_ = {};
            else if (page_ == ini_file) {
                pressed_ = {};
                focus_ = target;
                editor_.click(config_, x, y, w, context);
                text_drag_ = TextDrag{layout.editor_left, w};
            }
        }
        if (target.target == Target::Scrollbar) {
            const int length = static_cast<int>(dropdown_choice().options.size());
            const int visible = visible_options(height, length);
            const auto list = Layout(width, height, footer_height_, editor_.panel()).dropdown(*dropdown_, scroll_, visible);
            const auto thumb = scrollbar(list, length, first_option_, visible);
            if (event.y < thumb.y || event.y >= thumb.y + thumb.h)
                scroll_options(first_option_ + (event.y < thumb.y ? -visible : visible), height);
            else drag_ = ScrollDrag{event.y, (length - visible) / (list.h - thumb.h), first_option_, height};
        }
        if (target.target == Target::None) dropdown_.reset();
    } else if (event.action == ACTION_RELEASE) {
        const auto prior = pressed_;
        pressed_ = {};
        drag_.reset();
        editor_.end_scroll();
        text_drag_.reset();
        if (prior.target == Target::Scrollbar) return SettingsResult::Continue;
        if (target == prior && target.target != Target::None) {
            if (target.target != Target::Option) focus_ = target;
            if (target.target == Target::Panel) {
                const Layout layout(width, height, footer_height_, editor_.panel());
                try {
                    const auto previous = editor_.panel();
                    editor_.click(config_, static_cast<float>(event.x) - layout.editor_left, static_cast<float>(event.y),
                                  layout.editor_width, context);
                    error_.clear();
                    update_panel(previous);
                } catch (const std::exception& e) {
                    error_ = e.what();
                }
            }
            const auto result = activate(target);
            reveal_option(height);
            return result;
        }
    }
    return SettingsResult::Continue;
}

void SettingsPage::scroll(double amount, int height) {
    if (amount == 0) return;
    keyboard_ = false;
    const int direction = amount > 0 ? -1 : 1;
    if (dropdown_) {
        scroll_options(first_option_ + direction, height);
    } else if (!picker().count || editor_.over_tree(pointer_x_)) {
        editor_.scroll(direction, pointer_x_);
    } else {
        scroll_ = std::clamp(scroll_ + direction * 32, 0, std::max(0, content_height_ + footer_height_ - height));
    }
}

bool SettingsPreview::loading() const {
    return job.valid() && job.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

void SettingsPage::update_sample(SettingsPreview& preview) {
    if (preview.loading()) return;
    try {
        if (refresh_font_) {
            // Discard a completed job from an older selection or a closed page.
            preview.job = {};
            if (editor_.panel() != SettingsPanel::Fonts) return;
            refresh_font_ = false;
            preview.job = config_.preview_font();
        } else if (preview.job.valid()) {
            const auto font = preview.job.get();
            preview.view.prepare_font_sample(font.get(), u8"Aa 0O 1Il  -> != <=  中文");
            sample_ready_ = true;
        }
    } catch (const std::exception& message) {
        preview_error_ = message.what();
    }
}

void SettingsPage::draw(gcanvas::Context& context, int width, int height, SettingsPreview* sample) {
    context.use_default_font();
    if (sample) update_sample(*sample);
    const auto& problem = error_.empty() && editor_.panel() == SettingsPanel::Fonts ? preview_error_ : error_;
    const bool dirty = config_.dirty() || editor_.dirty();
    const std::string message = !problem.empty() ? problem : config_.restart_required() ?
        "Restart after saving to apply all changes." : dirty ? "Unsaved changes    Ctrl+S to save" :
        page_ == ini_file ? "Edit the main INI here. Included files stay unchanged." :
        picker().count ? "Expand a category to edit individual settings." :
        "Select on the left. Edit or reset values on the right.";
    const bool stacked = width < 410;
    const float status_width = static_cast<float>(std::max(1, width - (stacked ? 32 : 226)));
    auto status = wrap(context, message, status_width, 4);
    const int reserved = font_dropdown() && problem.empty() ? 2 : 0;
    const int status_height = std::max(reserved, static_cast<int>(status.size())) * line_height;
    footer_height_ = std::max(min_footer, status_height + (stacked ? min_footer : 16));
    const Layout layout(width, height, footer_height_, editor_.panel());
    const float body_width = layout.right - layout.body;
    std::vector<std::string> notes;
    if (editor_.panel() == SettingsPanel::Theme)
        content_height_ = config_.theme().follows_system ? 446 : 314;
    if (editor_.panel() == SettingsPanel::Fonts) {
        notes = wrap(context, "Open a list and type a font name to jump to it.", body_width, 6);
        auto fallback = wrap(context, "Changing the primary font resets style files and variation axes.", body_width, 4);
        notes.insert(notes.end(), fallback.begin(), fallback.end());
        content_height_ = 435 + static_cast<int>(notes.size()) * line_height;
    }
    if (last_body_height_ != height - footer_height_) {
        last_body_height_ = height - footer_height_;
        if (keyboard_ || dropdown_) reveal_field(height);
    }
    scroll_ = std::clamp(scroll_, 0, std::max(0, content_height_ + footer_height_ - height));
    reveal_option(height);
    const auto pointed = keyboard_ ? Hit{} : hit(pointer_x_, pointer_y_, width, height);
    if (font_dropdown() && problem.empty()) {
        const auto& options = dropdown_choice().options;
        const auto& active = options[pointed.target == Target::Option ? pointed.index : option_focus_];
        if (active.kind == SettingOption::Kind::FontFile) {
            status = wrap(context, active.value, status_width, 3);
            if (status.size() > 2) status = {fit(context, active.value, status_width)};
        } else status = {"Type to find a font"};
    }
    const auto ring = [&](Rect box, Hit target) { if (keyboard_ && focus_ == target) outline(context, box, accent, 2); };
    std::string detail;
    Rect anchor{};
    const auto label = [&](Rect box, const std::string& value, float reserve, bool active) {
        const auto visible = fit(context, value, box.w - reserve - 9);
        text(context, box.x + 9, box.y + (box.h - 18) / 2, visible);
        if (active && visible != value) {
            detail = value;
            anchor = box;
        }
    };

    fill(context, {0, 0, layout.width, layout.height}, background);
    fill(context, {0, 0, layout.width, tab_height}, sidebar_ink);
    fill(context, {0, tab_height - 1, layout.width, 1}, line);
    const float heading_width = layout.nav(0).x;
    if (heading_width >= 126) draw_icon(context, "settings", 18, 16, quiet);
    if (heading_width >= 90) text(context, heading_width >= 126 ? 43 : 10, 11, "Settings", ink, 20);
    for (int i = 0; i < page_count; ++i) {
        const Rect box = layout.nav(i);
        const Hit target{Target::Navigation, i};
        if (page_ == i || pointed == target) fill(context, box, page_ == i ? surface : hover);
        if (page_ == i) fill(context, {box.x, tab_height - 3, box.w, 3}, accent);
        constexpr const char* short_names[]{"All", "INI"};
        const float reserve = box.w >= 112 ? 23 : 0;
        const auto label_text = fit(context, box.w < 92 ? short_names[i] : pages[i], box.w - 6 - reserve);
        const float x = box.x + (box.w - context.measure_text(label_text).get_x() - reserve) / 2;
        const auto tint = page_ == i ? accent : quiet;
        if (reserve) draw_icon(context, i == all_settings ? "tree" : "ini", x, (box.h - 16) / 2, tint);
        text(context, x + reserve, (box.h - 18) / 2, label_text, tint);
        ring({box.x + 2, 2, box.w - 4, box.h - 4}, target);
    }

    if (layout.editor_width > 0 && layout.bottom > tab_height)
        editor_.draw(context, config_, layout.editor_left, layout.editor_width, layout.bottom, focus_.target == Target::Panel,
                     pointer_x_, pointed.target == Target::Panel ? pointer_y_ : -1);
    const auto controls = picker();
    if (controls.count && body_width > 0 && layout.bottom > tab_height) {
        context.set_rect_mask(layout.body - 2, tab_height, body_width + 4, layout.bottom - tab_height);
        text(context, layout.body, 61.f - scroll_, controls.title, ink, 20);
        for (int i = 0; i < controls.count; ++i) {
            const auto field = controls.fields[i];
            const auto& choice = config_.choice(field);
            const auto row = layout.field(i, scroll_);
            const auto box = layout.value(i, scroll_);
            const Hit target{Target::Field, i};
            fill(context, row, surface);
            text(context, row.x + 10, row.y + (row.w < 300 ? 3 : 19), field_names[static_cast<size_t>(field)]);
            fill(context, box, pointed == target ? hover : background);
            outline(context, box, line);
            ring(box, target);
            const bool enabled = choice.options.size() > 1;
            label(box, choice.options[choice.selected].label, enabled ? 30 : 9,
                  !dropdown_ && (pointed == target || (keyboard_ && focus_ == target)));
            if (enabled && box.w > 30) chevron(context, box, dropdown_ == i);
        }
        if (editor_.panel() == SettingsPanel::Theme) {
            const bool dark = focus_.target == Target::Field && focus_.index > 0 ? focus_.index == 2 : config_.system_dark();
            preview(context, layout, scroll_, config_.theme(), dark, sample ? &sample->view : nullptr);
        }
        if (editor_.panel() == SettingsPanel::Fonts) {
            const Rect card{layout.body, 368.f - scroll_, body_width, 46};
            const auto& colors = config_.preview();
            fill(context, card, rgba(colors.background));
            outline(context, card, line);
            if (sample && sample_ready_)
                sample->view.draw_font_sample({static_cast<int>(card.x) + 10, 371 - scroll_, static_cast<int>(card.w) - 20, 40},
                                       rgba(colors.foreground));
            else text(context, card.x + 10, card.y + 14,
                      sample && preview_error_.empty() ? "Loading preview…" : "Preview unavailable", rgba(colors.foreground));
            float y = 423.f - scroll_;
            for (const auto& note : notes) {
                text(context, layout.body, y, note, quiet, 13);
                y += line_height;
            }
        }
        context.remove_rect_mask();
    }

    const float footer = layout.bottom;
    fill(context, {0, footer, layout.width, layout.height - footer}, sidebar_ink);
    fill(context, {0, footer, layout.width, 1}, line);
    float status_y = footer + (stacked ? 8 : (footer_height_ - static_cast<int>(status.size()) * line_height) / 2);
    for (const auto& item : status) {
        text(context, 16, status_y, item, problem.empty() ? quiet : danger, 13);
        status_y += line_height;
    }
    const auto cancel = layout.cancel(), save = layout.save();
    fill(context, cancel, pointed.target == Target::Cancel ? hover : surface);
    fill(context, save, dirty ? accent : surface);
    text(context, cancel.x + 16, cancel.y + 8, "Cancel");
    text(context, save.x + 25, save.y + 8, "Save", dirty ? dark_ink : quiet);
    ring(cancel, {Target::Cancel, 0}); ring(save, {Target::Save, 0});

    if (dropdown_) {
        const auto& choice = dropdown_choice();
        const int length = static_cast<int>(choice.options.size());
        const int visible = visible_options(height, length);
        const auto list = layout.dropdown(*dropdown_, scroll_, visible);
        if (list.w <= 0) return;
        context.set_rect_mask(list.x, list.y, list.w, list.h);
        fill(context, list, background);
        for (int i = 0; i < visible; ++i) {
            const int index = first_option_ + i;
            const Rect row{list.x, list.y + i * option_height, list.w, option_height};
            const bool active = keyboard_ ? option_focus_ == index : pointed == Hit{Target::Option, index};
            if (active) fill(context, row, hover);
            if (active && keyboard_) outline(context, {row.x + 2, row.y + 2, row.w - (visible < length ? 14 : 4), row.h - 4}, accent);
            if (static_cast<size_t>(index) == choice.selected) fill(context, {row.x, row.y, 3, row.h}, accent);
            label(row, choice.options[index].label, visible < length ? 18 : 9,
                  active && choice.options[index].kind != SettingOption::Kind::FontFile);
        }
        if (visible < length) {
            fill(context, {list.x + list.w - 9, list.y, 6, list.h}, surface);
            fill(context, scrollbar(list, length, first_option_, visible),
                 drag_ || pointed.target == Target::Scrollbar ? accent : quiet);
        }
        outline(context, list, accent);
        context.remove_rect_mask();
    }
    if (!detail.empty() && width > 48) {
        context.set_font_size(13);
        const float w = std::min({460.f, layout.width - 16, context.measure_text(detail).get_x() + 22});
        const auto lines = wrap(context, detail, w - 20, 6);
        const float h = lines.size() * line_height + 12.f;
        const float x = std::max(8.f, anchor.x + anchor.w - w);
        float y = anchor.y + anchor.h + 4;
        if (y + h > layout.bottom && anchor.y >= h + 4) y = anchor.y - h - 4;
        y = std::clamp(y, 0.f, std::max(0.f, layout.height - h));
        fill(context, {x, y, w, h}, hover);
        outline(context, {x, y, w, h}, line);
        for (const auto& item : lines) {
            text(context, x + 10, y + 6, item, ink, 13);
            y += line_height;
        }
    }
}

}
