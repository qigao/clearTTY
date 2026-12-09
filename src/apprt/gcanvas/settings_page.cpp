#include "settings_page.hpp"

#include <gcanvas/context.hpp>
#include <algorithm>
#include <array>

namespace cleartty {
namespace {

constexpr const char* pages[]{"Appearance", "Fonts", "Startup"};
constexpr const char* field_names[]{"Color scheme", "Default profile", "Tab bar position", "Font size", "Font ligatures",
                                    "Monospace font", "Fallback font"};
constexpr Setting fields[][4]{{Setting::Theme, Setting::TabBar},
                              {Setting::FontFamily, Setting::FontFallback, Setting::FontSize, Setting::Ligatures},
                              {Setting::Profile}};
constexpr int counts[]{2, 4, 1};
constexpr int footer_height = 54;
constexpr int option_height = 32;
constexpr int option_limit = 6;
constexpr int content_height = 354;

struct Rect {
    float x, y, w, h;
    bool contains(double px, double py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

struct Layout {
    float width, height, sidebar, body, right;
    explicit Layout(int w, int h) : width(static_cast<float>(w)), height(static_cast<float>(h)),
        sidebar(std::min(164.f, width * .3f)), body(sidebar + 23), right(width - 23) {}
    Rect nav(int i) const { return {8, 68.f + i * 44.f, sidebar - 16, 38}; }
    Rect field(int i, int scroll) const { return {body, 77.f + i * 66.f - scroll, right - body, 54}; }
    Rect value(int i, int scroll) const {
        const auto row = field(i, scroll);
        if (row.w < 300) return {row.x + 8, row.y + 23, row.w - 16, 28};
        const float w = std::min(212.f, row.w * .52f);
        return {right - 10 - w, row.y + 9, w, 36};
    }
    Rect save() const { return {width - 108, height - 42, 92, 34}; }
    Rect cancel() const { return {width - 206, height - 42, 88, 34}; }
    Rect dropdown(int i, int scroll, int visible) const {
        const auto anchor = value(i, scroll);
        const float h = static_cast<float>(visible * option_height);
        return {anchor.x, std::clamp(anchor.y + anchor.h + 3, 0.f, std::max(0.f, height - h - 2)), anchor.w, h};
    }
};

const gcanvas::color background{22, 27, 36}, sidebar_ink{16, 21, 30}, surface{31, 39, 52},
    hover{44, 56, 73}, line{63, 76, 95}, ink{238, 242, 248}, quiet{167, 183, 202},
    accent{128, 216, 196}, dark_ink{18, 40, 40}, danger{255, 171, 153};

void fill(gcanvas::Context& context, Rect rect, const gcanvas::color& color) {
    if (rect.w <= 0 || rect.h <= 0) return;
    context.set_fill_color(color);
    context.fill_rect(rect.x, rect.y, rect.w, rect.h);
}

void outline(gcanvas::Context& context, Rect rect, const gcanvas::color& color, float width = 1) {
    if (rect.w <= 0 || rect.h <= 0) return;
    context.set_stroke_color(color);
    context.set_line_width(width);
    context.stroke_rect(rect.x, rect.y, rect.w, rect.h);
}

void text(gcanvas::Context& context, float x, float y, const std::string& value,
          const gcanvas::color& color = ink, int size = 14) {
    context.set_font_size(size);
    context.set_fill_color(color);
    context.draw_text(x, y, value);
}

gcanvas::color rgba(uint32_t value) {
    return {static_cast<int>((value >> 24) & 255), static_cast<int>((value >> 16) & 255),
            static_cast<int>((value >> 8) & 255), static_cast<int>(value & 255)};
}

void preview(gcanvas::Context& context, const Layout& layout, int scroll, const cleartty_terminal_colors& colors) {
    const float y = 239.f - scroll;
    const float width = layout.right - layout.body;
    text(context, layout.body, y - 24, "Theme preview", quiet, 13);
    const Rect card{layout.body, y, width, 102};
    fill(context, card, rgba(colors.background));
    outline(context, card, line);
    text(context, card.x + 12, y + 11, "~  $ ls", rgba(colors.foreground));
    fill(context, {card.x + 12, y + 33, 68, 20}, rgba(colors.selection_background));
    text(context, card.x + 15, y + 35, "src/", rgba(colors.selection_foreground), 13);
    text(context, card.x + 86, y + 35, "README.md", rgba(cleartty_terminal_initial_color(&colors, 4)), 13);
    fill(context, {card.x + 174, y + 35, 8, 15}, rgba(colors.cursor));
    for (unsigned i = 0; i < 16; ++i) {
        const float step = std::max(0.f, (width - 24) / 16);
        fill(context, {card.x + 12 + i * step, y + 65, std::max(0.f, step - 2), 22},
             rgba(cleartty_terminal_initial_color(&colors, i)));
    }
}

}

void SettingsPage::select_page(int page) {
    page_ = page;
    scroll_ = 0;
    focus_ = {Target::Navigation, page_};
    dropdown_.reset();
    if (page_ == 1) {
        try {
            config_.discover_fonts();
            error_.clear();
        } catch (const std::exception& message) {
            error_ = message.what();
        }
    }
}

void SettingsPage::choose(size_t option) {
    const int field = *dropdown_;
    dropdown_.reset();
    focus_ = {Target::Field, field};
    try {
        config_.select(fields[page_][field], option);
        error_.clear();
    } catch (const std::exception& message) {
        error_ = message.what();
    }
}

SettingsResult SettingsPage::activate(Hit hit) {
    switch (hit.target) {
    case Target::Navigation: select_page(hit.index); break;
    case Target::Field: {
        const auto& choice = config_.choice(fields[page_][hit.index]);
        if (choice.options.size() < 2) break;
        dropdown_ = hit.index;
        option_focus_ = static_cast<int>(choice.selected);
        first_option_ = std::max(0, option_focus_ - option_limit + 1);
        break;
    }
    case Target::Option: choose(static_cast<size_t>(hit.index)); break;
    case Target::Cancel: return SettingsResult::Cancel;
    case Target::Save:
        try {
            if (!config_.dirty()) break;
            config_.save();
            return SettingsResult::Saved;
        } catch (const std::exception& message) {
            error_ = message.what();
        }
        break;
    case Target::None: break;
    }
    return SettingsResult::Continue;
}

void SettingsPage::focus_next(bool backwards, int height) {
    std::array<Hit, 7> order{};
    int length = 0;
    order[length++] = {Target::Navigation, page_};
    for (int i = 0; i < counts[page_]; ++i) {
        if (config_.choice(fields[page_][i]).options.size() > 1) order[length++] = {Target::Field, i};
    }
    order[length++] = {Target::Cancel, 0};
    order[length++] = {Target::Save, 0};
    const auto offset = static_cast<int>(std::find(order.begin(), order.begin() + length, focus_) - order.begin());
    focus_ = order[(offset + (backwards ? length - 1 : 1)) % length];
    if (focus_.target == Target::Field) {
        const int row = 77 + focus_.index * 66;
        const int first_visible = std::clamp(row + 54 + footer_height - height, 0, row);
        scroll_ = std::clamp(scroll_, first_visible, row);
    }
}

SettingsResult SettingsPage::key(const gcanvas::key_event& event, int height) {
    using namespace gcanvas;
    keyboard_ = true;
    if (event.action != ACTION_PRESS && event.action != ACTION_REPEAT) return SettingsResult::Continue;
    if (dropdown_) {
        if (event.key == KEY_ESCAPE || event.key == KEY_TAB) dropdown_.reset();
        else if (event.key == KEY_ENTER || event.key == KEY_KP_ENTER || event.key == KEY_SPACE)
            choose(static_cast<size_t>(option_focus_));
        else if (event.key == KEY_UP || event.key == KEY_DOWN) {
            const int length = static_cast<int>(config_.choice(fields[page_][*dropdown_]).options.size());
            option_focus_ = std::clamp(option_focus_ + (event.key == KEY_DOWN ? 1 : -1), 0, length - 1);
            first_option_ = std::clamp(first_option_, std::max(0, option_focus_ - option_limit + 1), option_focus_);
        }
        return SettingsResult::Continue;
    }
    switch (event.key) {
    case KEY_ESCAPE: return SettingsResult::Cancel;
    case KEY_TAB: focus_next((event.mods & KEY_MOD_SHIFT) != 0, height); break;
    case KEY_UP: case KEY_DOWN:
        if (focus_.target == Target::Navigation) select_page((page_ + (event.key == KEY_DOWN ? 1 : 2)) % 3);
        break;
    case KEY_ENTER: case KEY_KP_ENTER: case KEY_SPACE:
        if (event.action == ACTION_PRESS) return activate(focus_);
        break;
    default: break;
    }
    return SettingsResult::Continue;
}

SettingsPage::Hit SettingsPage::hit(double x, double y, int width, int height) const {
    const Layout layout(width, height);
    if (dropdown_) {
        const int length = static_cast<int>(config_.choice(fields[page_][*dropdown_]).options.size());
        const auto box = layout.dropdown(*dropdown_, scroll_, std::min(length, option_limit));
        if (box.contains(x, y)) return {Target::Option, first_option_ + static_cast<int>((y - box.y) / option_height)};
        return {};
    }
    if (layout.save().contains(x, y)) return {Target::Save, 0};
    if (layout.cancel().contains(x, y)) return {Target::Cancel, 0};
    if (y >= height - footer_height) return {};
    for (int i = 0; i < 3; ++i) if (layout.nav(i).contains(x, y)) return {Target::Navigation, i};
    for (int i = 0; i < counts[page_]; ++i) {
        if (layout.field(i, scroll_).contains(x, y)) return {Target::Field, i};
    }
    return {};
}

SettingsResult SettingsPage::click(const gcanvas::mouse_button_event& event, int width, int height) {
    using namespace gcanvas;
    move(event.x, event.y);
    keyboard_ = false;
    if (event.button != MOUSE_BUTTON_LEFT) return SettingsResult::Continue;
    const auto target = hit(event.x, event.y, width, height);
    if (event.action == ACTION_PRESS) {
        pressed_ = target;
        if (target.target == Target::None) dropdown_.reset();
    } else if (event.action == ACTION_RELEASE) {
        const auto prior = pressed_;
        pressed_ = {};
        if (target == prior && target.target != Target::None) {
            if (target.target != Target::Option) focus_ = target;
            return activate(target);
        }
    }
    return SettingsResult::Continue;
}

void SettingsPage::scroll(double amount, int height) {
    if (amount == 0) return;
    const int direction = amount > 0 ? -1 : 1;
    if (dropdown_) {
        const int length = static_cast<int>(config_.choice(fields[page_][*dropdown_]).options.size());
        first_option_ = std::clamp(first_option_ + direction, 0, std::max(0, length - option_limit));
        option_focus_ = std::clamp(option_focus_, first_option_, std::min(length - 1, first_option_ + option_limit - 1));
    } else {
        const int content = page_ == 0 ? content_height : page_ == 1 ? 387 : 232;
        scroll_ = std::clamp(scroll_ + direction * 32, 0, std::max(0, content + footer_height - height));
    }
}

void SettingsPage::draw(gcanvas::Context& context, int width, int height) const {
    const Layout layout(width, height);
    context.use_default_font();
    const auto pointed = hit(pointer_x_, pointer_y_, width, height);
    const auto ring = [&](Rect box, Hit target) { if (keyboard_ && focus_ == target) outline(context, box, accent, 2); };

    fill(context, {0, 0, layout.width, layout.height}, background);
    fill(context, {0, 0, layout.sidebar, layout.height}, sidebar_ink);
    fill(context, {layout.sidebar, 0, 1, layout.height}, line);
    context.set_rect_mask(0, 0, layout.sidebar, std::max(0.f, layout.height - footer_height));
    text(context, 16, 21, "Settings", ink, 21);
    for (int i = 0; i < 3; ++i) {
        const Rect box = layout.nav(i);
        const Hit target{Target::Navigation, i};
        if (page_ == i || pointed == target) fill(context, box, page_ == i ? surface : hover);
        if (page_ == i) fill(context, {box.x, box.y + 8, 3, 22}, accent);
        text(context, box.x + 12, box.y + 10, pages[i], page_ == i ? ink : quiet);
        ring(box, target);
    }
    context.remove_rect_mask();

    const float body_height = std::max(0.f, layout.height - footer_height);
    if (layout.right > layout.body && body_height > 0) {
        context.set_rect_mask(layout.body - 2, 0, layout.right - layout.body + 4, body_height);
        text(context, layout.body, 24.f - scroll_, pages[page_], ink, 26);
        for (int i = 0; i < counts[page_]; ++i) {
            const auto field = fields[page_][i];
            const auto& choice = config_.choice(field);
            const auto row = layout.field(i, scroll_);
            const auto box = layout.value(i, scroll_);
            const Hit target{Target::Field, i};
            fill(context, row, surface);
            text(context, row.x + 10, row.y + (row.w < 300 ? 3 : 19), field_names[static_cast<size_t>(field)]);
            fill(context, box, pointed == target ? hover : background);
            outline(context, box, line);
            ring(box, target);
            const float text_y = box.y + (box.h - 18) / 2;
            text(context, box.x + 8, text_y, choice.options[choice.selected].label);
            if (choice.options.size() > 1) text(context, box.x + box.w - 18, text_y, "v", quiet);
        }
        if (page_ == 0) preview(context, layout, scroll_, config_.preview());
        if (page_ == 1) {
            text(context, layout.body, 344.f - scroll_, "Choosing a family resets custom style files and variation axes.", quiet, 13);
            text(context, layout.body, 365.f - scroll_, "Use a CJK fallback for characters missing from the primary font.", quiet, 13);
        }
        context.remove_rect_mask();
    }

    const float footer = layout.height - footer_height;
    fill(context, {0, footer, layout.width, footer_height}, sidebar_ink);
    fill(context, {0, footer, layout.width, 1}, line);
    if (layout.width > 226) {
        context.set_rect_mask(16, footer, layout.width - 226, footer_height);
        text(context, 16, footer + 18, error_.empty() ? "Changes apply after restart" : error_, error_.empty() ? quiet : danger, 13);
        context.remove_rect_mask();
    }
    const auto cancel = layout.cancel(), save = layout.save();
    fill(context, cancel, pointed.target == Target::Cancel ? hover : surface);
    fill(context, save, config_.dirty() ? accent : surface);
    text(context, cancel.x + 16, cancel.y + 8, "Cancel");
    text(context, save.x + 25, save.y + 8, "Save", config_.dirty() ? dark_ink : quiet);
    ring(cancel, {Target::Cancel, 0}); ring(save, {Target::Save, 0});

    if (!dropdown_) return;
    const auto& choice = config_.choice(fields[page_][*dropdown_]);
    const int visible = std::min(static_cast<int>(choice.options.size()), option_limit);
    const auto list = layout.dropdown(*dropdown_, scroll_, visible);
    if (list.w <= 0) return;
    context.set_rect_mask(list.x, list.y, list.w, list.h);
    fill(context, list, background);
    for (int i = 0; i < visible; ++i) {
        const int index = first_option_ + i;
        const Rect row{list.x, list.y + i * option_height, list.w, option_height};
        if (pointed == Hit{Target::Option, index} || (keyboard_ && option_focus_ == index)) fill(context, row, hover);
        if (static_cast<size_t>(index) == choice.selected) fill(context, {row.x, row.y, 3, row.h}, accent);
        text(context, row.x + 9, row.y + 7, choice.options[index].label);
    }
    outline(context, list, accent);
    context.remove_rect_mask();
}

}
