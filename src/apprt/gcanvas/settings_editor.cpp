#include "settings_editor.hpp"
#include "settings_ui.hpp"

#include <charconv>
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace cleartty {
using namespace settings_ui;
namespace {

size_t next_cluster(const std::string& text, size_t pos) {
    if (pos == text.size()) return pos;
    vstr cluster;
    if (unicode_grapheme_next(vstr_from_buf(text.data(), text.size()), &pos, &cluster) != SALTS_UNICODE_OK)
        throw std::runtime_error("Invalid UTF-8 text");
    return pos;
}

size_t previous_cluster(const std::string& text, size_t pos) {
    if (!pos) return 0;
    const auto start = text.rfind('\n', pos - 1) + 1;
    if (start == pos) return pos - (pos >= 2 && text[pos - 2] == '\r' ? 2 : 1);
    auto current = start;
    for (;;) {
        const auto next = next_cluster(text, current);
        if (next >= pos) return current;
        current = next;
    }
}

std::string normalized(std::string text) {
    for (auto& c : text)
        c = c == ' ' || c == '.' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

}

void SettingsEditor::begin(Mode mode, std::string value) {
    end_scroll();
    mode_ = mode;
    original_ = text_ = std::move(value);
    cursor_ = mode == Mode::File ? 0 : text_.size();
    anchor_ = mode == Mode::Value ? 0 : cursor_;
    horizontal_ = 0;
    target = {};
    preedit.clear();
    undo_.clear();
    update_lines();
}

void SettingsEditor::open(const SettingsConfig& config, bool file) {
    first_ = row_ = 0;
    if (file) {
        begin(Mode::File, config.document());
        eol_ = text_.find("\r\n") == std::string::npos ? "\n" : "\r\n";
    } else {
        begin(Mode::Search, filter_);
        filter(config);
    }
}

void SettingsEditor::search() {
    begin(Mode::Search, filter_);
    anchor_ = 0;
}

void SettingsEditor::edit_named(SettingsConfig& config, std::string_view name) {
    filter_ = name;
    open(config, false);
    edit(config);
}

void SettingsEditor::filter(const SettingsConfig& config) {
    matches_.clear();
    const auto query = normalized(filter_);
    for (size_t i = 0; i < config.entries().size(); ++i)
        if (normalized(config.entries()[i].name()).find(query) != std::string::npos) matches_.push_back(i);
    row_ = std::min(row_, std::max(0, static_cast<int>(matches_.size()) - 1));
    reveal();
}

void SettingsEditor::commit(SettingsConfig& config) {
    if (mode_ == Mode::File && dirty()) {
        config.set_document(text_);
        original_ = text_;
    } else if (mode_ == Mode::Value) {
        if (dirty()) config.set_value(matches_.at(row_), text_);
        begin(Mode::List, {});
        filter(config);
    }
}

void SettingsEditor::edit(SettingsConfig& config) {
    if (matches_.empty()) return;
    const auto index = matches_[row_];
    const auto& entry = config.entries()[index];
    if (entry.kind == IniSetting::Kind::BOOL) {
        config.set_value(index, entry.value == "true" ? "false" : "true");
        begin(Mode::List, {});
        filter(config);
    } else begin(Mode::Value, entry.value);
    reveal();
}

std::string SettingsEditor::selection() const {
    const auto first = std::min(cursor_, anchor_);
    return text_.substr(first, std::max(cursor_, anchor_) - first);
}

void SettingsEditor::update_lines() {
    lines_ = {0};
    if (mode_ == Mode::File)
        for (size_t i = 0; i < text_.size(); ++i) if (text_[i] == '\n') lines_.push_back(i + 1);
}

size_t SettingsEditor::line_end(int row) const {
    if (row + 1 == static_cast<int>(lines_.size())) return text_.size();
    size_t end = lines_[row + 1] - 1;
    return end && text_[end - 1] == '\r' ? end - 1 : end;
}

void SettingsEditor::reveal() {
    first_ = std::clamp(first_, std::max(0, row_ - visible_ + 1), std::min(row_, std::max(0, count() - visible_)));
}

void SettingsEditor::move(size_t position, bool extend) {
    cursor_ = position;
    if (!extend) anchor_ = position;
    if (mode_ == Mode::File) {
        const int line = static_cast<int>(std::upper_bound(lines_.begin(), lines_.end(), cursor_) - lines_.begin()) - 1;
        if (line != row_) horizontal_ = 0;
        row_ = line;
    }
    reveal();
}

void SettingsEditor::insert(const SettingsConfig& config, std::string_view text) {
    if (!typing()) return;
    if (!text.empty() && !vstr_utf8_valid(vstr_from_buf(text.data(), text.size())))
        throw std::runtime_error("Invalid UTF-8 text.");
    if (text.find('\0') != text.npos || (mode_ != Mode::File && text.find_first_of("\r\n") != text.npos))
        throw std::runtime_error("Enter one line at a time or use the INI file editor.");
    const auto start = std::min(cursor_, anchor_), length = std::max(cursor_, anchor_) - start;
    const size_t limit = mode_ == Mode::File ? CLEARTTY_CONFIG_MAX_SOURCE_BYTES : CLEARTTY_CONFIG_MAX_LINE_BYTES;
    if (text_.size() - length + text.size() > limit) throw std::runtime_error("Text exceeds the INI size limit.");
    undo_.push_back({start, text.size(), text_.substr(start, length)});
    if (undo_.size() > 64) undo_.pop_front();
    text_.replace(start, length, text);
    horizontal_ = 0;
    update_lines();
    move(start + text.size());
    if (mode_ == Mode::Search) {
        filter_ = text_;
        first_ = row_ = 0;
        filter(config);
    }
}

void SettingsEditor::scroll(int direction) {
    first_ = std::clamp(first_ + direction * 3, 0, std::max(0, count() - visible_));
}

bool SettingsEditor::start_scroll(float x, float y, float width) {
    const float h = visible_ * row_height_ - 4;
    const int limit = count() - visible_;
    if (x < width - 9 || y < top_ || y >= top_ + h || limit <= 0) return false;
    const float thumb = std::max(12.f, h * visible_ / count());
    const float top = top_ + (h - thumb) * first_ / limit;
    if (y < top || y >= top + thumb)
        first_ = std::clamp(first_ + (y < top ? -visible_ : visible_), 0, limit);
    else scrollbar_ = ScrollbarDrag{y, limit / (h - thumb), first_};
    return true;
}

void SettingsEditor::drag_scroll(float y) {
    if (!scrollbar_) return;
    const auto& drag = *scrollbar_;
    first_ = std::clamp(drag.first + static_cast<int>((y - drag.y) * drag.scale), 0, std::max(0, count() - visible_));
}

bool SettingsEditor::key(SettingsConfig& config, const gcanvas::key_event& event) {
    using namespace gcanvas;
    const auto key = event.key;
    const bool shift = (event.mods & KEY_MOD_SHIFT) != 0;
    const bool ctrl = (event.mods & (KEY_MOD_CONTROL | KEY_MOD_SUPER)) != 0 && !(event.mods & KEY_MOD_ALT);
    const bool enter = key == KEY_ENTER || key == KEY_KP_ENTER;
    const bool vertical = key == KEY_UP || key == KEY_DOWN || key == KEY_PAGE_UP || key == KEY_PAGE_DOWN;
    const int step = (key == KEY_UP || key == KEY_PAGE_UP ? -1 : 1) *
                     (key == KEY_PAGE_UP || key == KEY_PAGE_DOWN ? visible_ : 1);
    if (key == KEY_ESCAPE) {
        if (mode_ == Mode::Value) begin(Mode::List, {});
        else if (mode_ == Mode::List) search();
        else if (mode_ == Mode::Search && !filter_.empty()) {
            filter_.clear();
            open(config, false);
        } else return false;
    } else if (mode_ != Mode::File && mode_ != Mode::Value &&
               (vertical || (mode_ == Mode::List && (key == KEY_HOME || key == KEY_END)))) {
        if (matches_.empty()) return true;
        const int last = static_cast<int>(matches_.size()) - 1;
        if (mode_ == Mode::Search && key == KEY_DOWN) row_ = 0;
        else row_ = std::clamp(key == KEY_HOME ? 0 : key == KEY_END ? last : row_ + step, 0, last);
        begin(Mode::List, {});
        reveal();
    } else if (mode_ != Mode::File && (enter || (mode_ == Mode::List && key == KEY_SPACE))) {
        if (event.action != ACTION_PRESS) return true;
        if (mode_ == Mode::Value) commit(config);
        else edit(config);
    } else if (mode_ == Mode::List) {
        if (key == KEY_DELETE && !matches_.empty()) {
            config.set_value(matches_[row_], std::nullopt);
            filter(config);
        }
    } else if (ctrl && key == KEY_A) {
        anchor_ = 0;
        move(text_.size(), true);
    } else if (ctrl && key == KEY_Z && !undo_.empty()) {
        auto& undo = undo_.back();
        text_.replace(undo.start, undo.length, undo.replaced);
        horizontal_ = 0;
        update_lines();
        move(undo.start + undo.replaced.size());
        undo_.pop_back();
        if (mode_ == Mode::Search) filter_ = text_;
    } else if (key == KEY_HOME || key == KEY_END) {
        const int line = mode_ == Mode::File ? row_ : 0;
        move(key == KEY_HOME ? (ctrl ? 0 : lines_[line]) : (ctrl ? text_.size() : line_end(line)), shift);
    } else if (key == KEY_LEFT || key == KEY_RIGHT || key == KEY_DELETE || key == KEY_BACKSPACE) {
        const bool back = key == KEY_LEFT || key == KEY_BACKSPACE;
        const bool erase = key == KEY_DELETE || key == KEY_BACKSPACE;
        if (cursor_ == anchor_ || (shift && !erase))
            move(back ? previous_cluster(text_, cursor_) : next_cluster(text_, cursor_), erase || shift);
        else if (!erase) move(back ? std::min(anchor_, cursor_) : std::max(anchor_, cursor_));
        if (erase && cursor_ != anchor_) insert(config, {});
    } else if (mode_ == Mode::File && enter) {
        insert(config, eol_);
    } else if (mode_ == Mode::File && vertical) {
        const auto line = std::clamp(row_ + step, 0, static_cast<int>(lines_.size()) - 1);
        auto pos = lines_[line];
        for (auto at = lines_[row_]; at < cursor_ && pos < line_end(line); at = next_cluster(text_, at))
            pos = next_cluster(text_, pos);
        move(pos, shift);
    }
    if (mode_ == Mode::Search) filter(config);
    return true;
}

namespace {
constexpr float gutter = 43.f;
constexpr float reset_width = 58.f;
float value_left(float width) { return width >= 420 ? width * .51f : 8.f; }

std::string guidance(const IniSetting& entry) {
    using Kind = IniSetting::Kind;
    if (entry.kind == Kind::COLOR) return "Color in #RRGGBB format";
    if (entry.kind == Kind::AXES) return "Font axes, e.g. wght:650,wdth:85 or none";
    if (entry.kind == Kind::TEXT) return "Enter to apply, Esc to discard";
    if (entry.kind == Kind::QUOTA && !entry.maximum) return "Enter a positive whole number";
    const auto number = [](double value) {
        char buffer[32];
        auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
        return std::string(buffer, result.ptr);
    };
    return (entry.kind == Kind::FLOAT ? "Number from " : "Whole number from ") +
        number(entry.minimum) + " to " + number(entry.maximum);
}
}

void SettingsEditor::click(SettingsConfig& config, float x, float y, float width, gcanvas::Context* context, bool extend) {
    // Use the same font and horizontal offset as draw_input.
    const auto place = [&](int line_number, float offset) {
        const auto start = lines_[line_number];
        const auto end = line_end(line_number);
        auto pos = start + (mode_ != Mode::File || line_number == row_ ? horizontal_ : 0);
        if (!context) { move(end, extend); return; }
        context->use_default_font();
        context->set_font_size(14);
        const auto input = vstr_from_buf(text_.data(), end);
        size_t next = pos;
        vstr cluster;
        while (unicode_grapheme_next(input, &next, &cluster) == SALTS_UNICODE_OK) {
            const float w = context->measure_text(text_.substr(pos, next - pos)).get_x();
            if (offset < w / 2) break;
            offset -= w;
            pos = next;
        }
        move(pos, extend);
    };
    if (y < top_) {
        if (mode_ != Mode::File && y >= top_ - 44) {
            commit(config);
            if (mode_ != Mode::Search) search();
            place(0, x - 10);
        }
        return;
    }
    const int index = first_ + static_cast<int>((y - top_) / row_height_);
    if (index >= first_ + visible_) return;
    if (mode_ == Mode::File) {
        if (index < static_cast<int>(lines_.size())) place(index, x - gutter);
        else move(text_.size(), extend);
        return;
    }
    if (index >= static_cast<int>(matches_.size())) return;
    if (mode_ == Mode::Value && row_ == index &&
        (x < width - reset_width || !config.entries()[matches_[row_]].overridden)) {
        place(0, x - value_left(width) - 8);
        return;
    }
    commit(config);
    if (index >= static_cast<int>(matches_.size())) return;
    row_ = index;
    const auto key = matches_[row_];
    if (x >= width - reset_width && config.entries()[key].overridden) {
        config.set_value(key, std::nullopt);
        begin(Mode::List, {});
        filter(config);
    } else edit(config);
}

void SettingsEditor::draw_input(gcanvas::Context& context, int row, float x, float y, float width, bool focused) {
    if (width < 3) return;
    const bool current = mode_ != Mode::File || row_ == row;
    const auto start = lines_[row], end = line_end(row);
    context.set_font_size(14);
    // Bound the text passed to the renderer even for a 16 KiB INI line.
    size_t left = start;
    if (current) {
        left += horizontal_;
        if (left > cursor_ || cursor_ - left > 512) left = cursor_ > start + 512 ? cursor_ - 512 : start;
        while (left < cursor_ && (text_[left] & 0xc0) == 0x80) ++left;
        while (left < cursor_ && context.measure_text(text_.substr(left, cursor_ - left)).get_x() > width - 4) {
            left += std::max<size_t>(1, (cursor_ - left) / 8);
            while (left < cursor_ && (text_[left] & 0xc0) == 0x80) ++left;
        }
        horizontal_ = left - start;
    }
    size_t right = std::min(end, left + 1024);
    while (right < end && (text_[right] & 0xc0) == 0x80) --right;
    const auto position = [&](size_t offset) {
        return x + context.measure_text(text_.substr(left, std::clamp(offset, left, right) - left)).get_x();
    };
    context.set_rect_mask(x, y - 2, width, 21);
    const auto from = std::min(cursor_, anchor_), to = std::max(cursor_, anchor_);
    if (focused && from < to && to > left && from <= right) {
        const float a = position(from);
        fill(context, {a, y - 1, position(to) - a + (to > end ? 4 : 0), 19}, gcanvas::color{53, 99, 120});
    }
    const auto color = mode_ != Mode::File || start == end ? ink :
        text_[start] == '[' ? accent : text_[start] == ';' || text_[start] == '#' ? quiet : ink;
    text(context, x, y, text_.substr(left, right - left), color);
    if (current && focused) {
        float caret = position(cursor_);
        if (!preedit.empty()) {
            fill(context, {caret, y - 1, width, 19}, surface);
            text(context, caret, y, preedit, accent);
            caret += context.measure_text(preedit).get_x();
        }
        target = {target.composition_id, caret, y + 18};
        fill(context, {caret, y - 1, 1.5f, 18}, accent);
    }
    context.remove_rect_mask();
}

void SettingsEditor::draw(gcanvas::Context& context, const SettingsConfig& config, float left, float width, float height,
                          bool focused, double mouse_y) {
    const bool file = mode_ == Mode::File;
    const bool narrow = width < 420;
    const bool compact = height < 205;
    const float right = left + width;
    row_height_ = file ? 22 : narrow ? 58 : 42;
    top_ = (compact ? 4.f : 60.f) + (file ? 24 : 46);
    const int count = this->count();
    const int rows = std::max(1, static_cast<int>((height - top_ - 5) / row_height_));
    if (rows != visible_) {
        visible_ = rows;
        reveal();
    }
    if (!compact) {
        text(context, left, 15, file ? "INI file" : "All settings", ink, 25);
        if (file || !narrow) {
            const std::string status = file ? "Line " + std::to_string(row_ + 1) + " / " + std::to_string(count) :
                mode_ == Mode::Value ? guidance(config.entries()[matches_[row_]]) : std::to_string(count) + " settings";
            auto caption = fit(context, status, width - (file ? 95 : 155));
            text(context, right - context.measure_text(caption).get_x(), 23, caption, quiet);
        }
    }
    if (file) {
        text(context, left, top_ - 23, fit(context, config.path(), width), quiet, 13);
        fill(context, {left, top_ - 2, width, height - top_}, sidebar_ink);
        if (focused) outline(context, {left, top_ - 2, width, height - top_}, line);
    } else {
        const Rect search_box{left, top_ - 45, width, 36};
        fill(context, search_box, surface);
        outline(context, search_box, focused && mode_ == Mode::Search ? accent : line);
        if (filter_.empty() && preedit.empty())
            text(context, left + 12, search_box.y + 9, fit(context, "Find a setting    Ctrl+F", width - 18), quiet);
        if (mode_ == Mode::Search) draw_input(context, 0, left + 10, search_box.y + 9, width - 20, focused);
        else if (!filter_.empty()) text(context, left + 10, search_box.y + 9, fit(context, filter_, width - 20));
        if (!count) text(context, left, top_ + 12, "No matching settings", quiet);
    }
    for (int i = first_; i < std::min(first_ + visible_, count); ++i) {
        const float y = top_ + (i - first_) * row_height_;
        const bool selected = focused && i == row_ && mode_ != Mode::Search;
        const bool pointed = mouse_y >= y && mouse_y < y + row_height_;
        if (file) {
            if (selected) fill(context, {left + 1, y, width - 2, row_height_}, surface);
            text(context, left + 6, y + 3, std::to_string(i + 1), selected ? accent : quiet, 12);
            draw_input(context, i, left + gutter, y + 2, width - gutter - 9, focused);
            continue;
        }
        const auto& entry = config.entries()[matches_[i]];
        const Rect row{left, y, width - 9, row_height_ - 4};
        fill(context, row, pointed || selected ? hover : surface);
        if (selected && mode_ == Mode::List) outline(context, row, accent);
        const float offset = value_left(width);
        const float caption_width = (narrow ? row.w : offset) - 16;
        text(context, left + 9, y + (narrow ? 3 : 10), fit(context, entry.name(), caption_width), ink);
        const Rect box{left + offset, y + (narrow ? 23 : 5),
                       row.w - offset - (entry.overridden ? reset_width : 8), 28};
        fill(context, box, background);
        if (entry.overridden) text(context, right - reset_width, box.y + 6, "Reset", accent, 13);
        if (i == row_ && mode_ == Mode::Value) {
            outline(context, box, accent);
            draw_input(context, 0, box.x + 8, box.y + 5, box.w - 16, focused);
            continue;
        }
        float inset = 8;
        if (entry.kind == IniSetting::Kind::COLOR) {
            uint32_t rgb = 0;
            std::from_chars(entry.value.data() + 1, entry.value.data() + entry.value.size(), rgb, 16);
            fill(context, {box.x + inset, box.y + 7, 14, 14}, rgba((rgb << 8) | 255));
            inset += 21;
        }
        const bool toggle = entry.kind == IniSetting::Kind::BOOL;
        const auto label = toggle ? (entry.value == "true" ? "On" : "Off") : entry.value.empty() ? "Unset" : entry.value;
        text(context, box.x + inset, box.y + 5, fit(context, label, box.w - inset - 7),
             entry.value.empty() ? quiet : toggle && entry.value == "true" ? accent : ink);
    }
    if (count > visible_) {
        const float h = visible_ * row_height_ - 4;
        const float thumb = std::max(12.f, h * visible_ / count);
        fill(context, {right - 5, top_, 4, h}, surface);
        fill(context, {right - 5, top_ + (h - thumb) * first_ / (count - visible_), 4, thumb}, scrollbar_ ? accent : quiet);
    }
}

}
