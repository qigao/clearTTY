#include "settings_editor.hpp"
#include "settings_icons.hpp"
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
    tree_.expand_all(true);
    filter(config);
    for (int i = 0; i < tree_.size(); ++i) {
        if (!tree_[i].entry || tree_[i].path != name) continue;
        row_ = i;
        edit(config);
        return;
    }
}

void SettingsEditor::filter(const SettingsConfig& config) {
    tree_.rebuild(config.entries(), filter_);
    row_ = std::min(row_, std::max(0, tree_.size() - 1));
    reveal();
}

void SettingsEditor::sync(SettingsConfig& config) {
    config.sync();
    filter(config);
}

void SettingsEditor::expand_all(SettingsConfig& config, bool open) {
    commit(config);
    tree_.expand_all(open);
    begin(Mode::Tree, {});
    first_ = row_ = 0;
    filter(config);
}

void SettingsEditor::commit(SettingsConfig& config) {
    if (mode_ == Mode::File && dirty()) {
        config.set_document(text_);
        original_ = text_;
    } else if (mode_ == Mode::Value) {
        if (dirty()) config.set_value(tree_[row_].entry.value(), text_);
        begin(Mode::Tree, {});
        filter(config);
    }
}

void SettingsEditor::edit(SettingsConfig& config) {
    if (!tree_.size()) return;
    if (!tree_[row_].entry) {
        tree_.toggle(row_);
        begin(Mode::Tree, {});
        filter(config);
        // Keep at least one child visible when opening the last visible row.
        if (tree_[row_].expanded && visible_ > 1 && row_ + 1 == first_ + visible_) ++first_;
        return;
    }
    const auto index = *tree_[row_].entry;
    const auto& entry = config.entries()[index];
    if (!entry.desktop_supported())
        throw std::runtime_error("This desktop does not use " + entry.name() + ". Edit it on the INI file page.");
    if (entry.kind == IniSetting::Kind::BOOL) {
        config.set_value(index, entry.value == "true" ? "false" : "true");
        begin(Mode::Tree, {});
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
    if (mode_ != Mode::File) reveal_detail();
}

int SettingsEditor::detail_count() const {
    return tree_.size() ? tree_[tree_.section(row_)].settings : 0;
}

void SettingsEditor::reveal_detail() {
    if (!tree_.size()) {
        detail_first_ = 0;
        detail_section_.clear();
        return;
    }
    const auto& section = tree_[tree_.section(row_)];
    if (detail_section_ != section.path || !tree_[row_].entry) detail_first_ = 0;
    detail_section_ = section.path;
    const int field = tree_[row_].first_match - section.first_match;
    detail_first_ = std::clamp(detail_first_, std::max(0, field - detail_visible_ + 1),
                               std::min(field, std::max(0, section.settings - detail_visible_)));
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

void SettingsEditor::scroll(int direction, double pointer_x) {
    if (mode_ != Mode::File && pointer_x >= tree_width_)
        detail_first_ = std::clamp(detail_first_ + direction * 3, 0, std::max(0, detail_count() - detail_visible_));
    else first_ = std::clamp(first_ + direction * 3, 0, std::max(0, count() - visible_));
}

bool SettingsEditor::start_scroll(float x, float y, float width) {
    const bool detail = mode_ != Mode::File && x >= tree_width_;
    const float right = mode_ == Mode::File || detail ? width : tree_width_;
    const int visible = detail ? detail_visible_ : visible_;
    const float h = visible * (detail ? detail_height_ : row_height_) - 4;
    const int total = detail ? detail_count() : count();
    const int limit = total - visible;
    if (x < right - 9 || y < top_ || y >= top_ + h || limit <= 0) return false;
    auto& first = detail ? detail_first_ : first_;
    const float thumb = std::max(12.f, h * visible / total);
    const float top = top_ + (h - thumb) * first / limit;
    if (y < top || y >= top + thumb)
        first = std::clamp(first + (y < top ? -visible : visible), 0, limit);
    else scrollbar_ = ScrollbarDrag{y, limit / (h - thumb), first, detail};
    return true;
}

void SettingsEditor::drag_scroll(float y) {
    if (!scrollbar_) return;
    const auto& drag = *scrollbar_;
    auto& first = drag.detail ? detail_first_ : first_;
    const int limit = drag.detail ? detail_count() - detail_visible_ : count() - visible_;
    first = std::clamp(drag.first + static_cast<int>((y - drag.y) * drag.scale), 0, std::max(0, limit));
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
        if (mode_ == Mode::Value) begin(Mode::Tree, {});
        else if (mode_ == Mode::Tree) search();
        else if (mode_ == Mode::Search && !filter_.empty()) {
            filter_.clear();
            open(config, false);
        } else return false;
    } else if (mode_ != Mode::File && mode_ != Mode::Value &&
               (vertical || (mode_ == Mode::Tree && (key == KEY_HOME || key == KEY_END)))) {
        if (!tree_.size()) return true;
        const int last = tree_.size() - 1;
        if (mode_ == Mode::Search && key == KEY_DOWN) row_ = tree_.first_result();
        else row_ = std::clamp(key == KEY_HOME ? 0 : key == KEY_END ? last : row_ + step, 0, last);
        begin(Mode::Tree, {});
        reveal();
    } else if (mode_ != Mode::File && (enter || (mode_ == Mode::Tree && key == KEY_SPACE))) {
        if (event.action != ACTION_PRESS) return true;
        if (mode_ == Mode::Value) commit(config);
        else {
            if (mode_ == Mode::Search) row_ = tree_.first_result();
            edit(config);
        }
    } else if (mode_ == Mode::Tree) {
        if (!tree_.size()) return true;
        const auto& row = tree_[row_];
        if (ctrl && (key == KEY_RIGHT || key == KEY_LEFT)) {
            expand_all(config, key == KEY_RIGHT);
        } else if (key == KEY_RIGHT && !row.entry) {
            if (row.expanded) { ++row_; reveal(); }
            else edit(config);
        } else if (key == KEY_LEFT) {
            if (row.expanded) edit(config);
            else if (row.parent >= 0) { row_ = row.parent; reveal(); }
        } else if (key == KEY_DELETE && row.entry && config.entries()[*row.entry].desktop_supported()) {
            config.set_value(*row.entry, std::nullopt);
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
        if (mode_ == Mode::Search) {
            filter_ = text_;
            first_ = row_ = 0;
            filter(config);
        }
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
    return true;
}

namespace {
constexpr float gutter = 43.f;
constexpr float reset_width = 56;
constexpr float indent = 15;
constexpr float search_y = tab_height + 11;
constexpr float tools_height = 36;

struct DetailLayout {
    float left, width, value_x;
    bool narrow;
    DetailLayout(float tree_width, float total)
        : left(tree_width + (total < 600 ? 10 : 20)), width(total - left - (total < 600 ? 12 : 22)),
          value_x(width >= 420 ? width * .46f : 0), narrow(width < 420) {}
    Rect value(float y, bool reset) const {
        return {left + value_x, y + (narrow ? 22 : 6), width - value_x - (reset ? reset_width : 0), 30};
    }
};

std::string branch_label(const SettingsTree::Row& row) {
    if (row.path == "theme.files") return "Theme files";
    if (row.path == "theme.colors") return "Colors";
    if (row.path == "theme.palette") return "Palette";
    if (row.depth) return row.path.substr(row.path.find('.') + 1);
    if (row.path == "app") return "Startup";
    if (row.path == "font") return "Fonts";
    if (row.path == "profile") return "Profiles";
    if (row.path == "hint") return "Hints";
    auto label = row.path;
    std::replace(label.begin(), label.end(), '_', ' ');
    label.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(label.front())));
    return label;
}

void draw_node(gcanvas::Context& context, const SettingsTree::Row& node, Rect row, bool active, bool overridden) {
    const float x = row.x + 12 + indent * node.depth, y = row.y + row.h / 2;
    for (int depth = 0; depth < node.depth; ++depth)
        fill(context, {row.x + 12 + depth * indent, row.y - 1, 1, row.h + 2}, line);
    if (!node.entry) {
        gcanvas::Path arrow;
        if (node.expanded) arrow.move_to(x - 4, y - 2).line_to(x, y + 2).line_to(x + 4, y - 2);
        else arrow.move_to(x - 2, y - 4).line_to(x + 2, y).line_to(x - 2, y + 4);
        context.stroke_path(arrow, gcanvas::Paint::solid(active ? accent : quiet), 1.5f);
    }
    float start = x + (node.entry ? 4 : 13);
    if (!node.depth && !node.entry && row.w >= 150) {
        draw_icon(context, node.path, start, y - 8, active ? accent : quiet);
        start += 23;
    }
    const auto label = node.entry ? node.path.substr(node.path.rfind('.') + 1) : branch_label(node);
    const float end = row.x + row.w - (overridden ? 17 : 5);
    text(context, start, y - 9, fit(context, label, end - start), active ? accent : node.entry ? quiet : ink);
    if (overridden) fill(context, {end + 5, y - 2, 4, 4}, accent);
}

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
    if (mode_ == Mode::File) {
        if (y < top_) return;
        const int index = first_ + static_cast<int>((y - top_) / row_height_);
        if (index >= first_ + visible_) return;
        if (index < static_cast<int>(lines_.size())) place(index, x - gutter);
        else move(text_.size(), extend);
        return;
    }
    if (x < tree_width_) {
        if (y >= search_y && y < search_y + 34) {
            commit(config);
            if (mode_ != Mode::Search) search();
            place(0, x - 18);
        } else if (bottom_ >= 210 && y >= bottom_ - tools_height) {
            if (tree_.size()) expand_all(config, !tree_.any_open());
        } else if (y >= top_ && y < top_ + visible_ * row_height_ && x < tree_width_ - 9) {
            const int index = first_ + static_cast<int>((y - top_) / row_height_);
            if (index >= tree_.size()) return;
            commit(config);
            if (index >= tree_.size()) return;
            row_ = index;
            begin(Mode::Tree, {});
            // Clicking the category name selects its controls. The chevron
            // exposes the underlying INI fields without changing a value.
            if (!tree_[row_].entry && (panel() == SettingsPanel::Details || x < 31)) edit(config);
            else reveal();
        }
        return;
    }

    if (panel() != SettingsPanel::Details) return;
    const DetailLayout layout(tree_width_, width);
    if (!tree_.size() || x < layout.left || x >= layout.left + layout.width || y < top_) return;
    const int offset = static_cast<int>((y - top_) / detail_height_);
    const int field = detail_first_ + offset;
    if (offset >= detail_visible_ || field >= detail_count()) return;
    const size_t key = tree_.entry_at(tree_.section(row_), field);
    const auto& entry = config.entries()[key];
    const auto box = layout.value(top_ + offset * detail_height_, entry.overridden);
    const bool reset = entry.overridden && entry.desktop_supported() && x >= box.x + box.w &&
                       y >= box.y && y < box.y + box.h;
    if (mode_ == Mode::Value && tree_[row_].entry == key && !reset) {
        if (box.contains(x, y)) place(0, x - box.x - 8);
        return;
    }
    commit(config);
    row_ = tree_.select(config.entries(), key);
    begin(Mode::Tree, {});
    reveal();
    if (reset) {
        config.set_value(key, std::nullopt);
        filter(config);
    } else if (box.contains(x, y)) edit(config);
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

void SettingsEditor::layout(float width, float height) {
    const bool file = mode_ == Mode::File;
    top_ = tab_height + (file ? 36 : 56);
    bottom_ = height;
    row_height_ = file ? 22 : 30;
    tree_width_ = tree_width(width);
    const DetailLayout layout(tree_width_, width);
    detail_height_ = layout.narrow ? 58 : 44;
    const bool tools = !file && height >= 210;
    const int rows = std::max(1, static_cast<int>((height - top_ - (tools ? tools_height : 0) - 2) / row_height_));
    const int fields = std::max(1, static_cast<int>((height - top_ - 4) / detail_height_));
    if (rows != visible_ || fields != detail_visible_) {
        visible_ = rows;
        detail_visible_ = fields;
        reveal();
    }
}

void SettingsEditor::draw(gcanvas::Context& context, const SettingsConfig& config, float left, float width, float height,
                          bool focused, double mouse_x, double mouse_y) {
    layout(width, height);
    const bool file = mode_ == Mode::File;
    const auto scrollbar = [&](float right, int total, int first, int visible, float step, bool detail) {
        if (total <= visible) return;
        const float h = visible * step - 4;
        const float thumb = std::max(12.f, h * visible / total);
        fill(context, {right - 5, top_, 4, h}, surface);
        fill(context, {right - 5, top_ + (h - thumb) * first / (total - visible), 4, thumb},
             scrollbar_ && scrollbar_->detail == detail ? accent : quiet);
    };
    if (file) {
        const int total = count();
        const auto status = "Line " + std::to_string(row_ + 1) + " / " + std::to_string(total);
        context.set_font_size(14);
        const float end = left + width - context.measure_text(status).get_x();
        text(context, left, 57, fit(context, config.path(), end - left - 16), quiet, 13);
        if (end > left) text(context, end, 57, status, quiet);
        fill(context, {left, top_ - 2, width, height - top_}, sidebar_ink);
        if (focused) outline(context, {left, top_ - 2, width, height - top_}, line);
        for (int i = first_; i < std::min(total, first_ + visible_); ++i) {
            const float y = top_ + (i - first_) * row_height_;
            if (i == row_) fill(context, {left + 1, y, width - 10, row_height_}, surface);
            text(context, left + 6, y + 3, std::to_string(i + 1), i == row_ ? accent : quiet, 12);
            draw_input(context, i, left + gutter, y + 2, width - gutter - 9, focused);
        }
        scrollbar(left + width, total, first_, visible_, row_height_, false);
        return;
    }

    fill(context, {0, tab_height, tree_width_, height - tab_height}, sidebar_ink);
    fill(context, {tree_width_ - 1, tab_height, 1, height - tab_height}, line);
    const Rect search_box{10, search_y, tree_width_ - 20, 34};
    const bool searching = focused && mode_ == Mode::Search;
    fill(context, search_box, surface);
    outline(context, search_box, searching ? accent : line);
    if (filter_.empty()) text(context, 22, search_y + 8, fit(context, "Search   Ctrl+F", tree_width_ - 40), quiet);
    if (mode_ == Mode::Search) draw_input(context, 0, 18, search_y + 8, tree_width_ - 36, focused);
    else text(context, 18, search_y + 8, fit(context, filter_, tree_width_ - 36));

    for (int i = first_; i < std::min(tree_.size(), first_ + visible_); ++i) {
        const auto& node = tree_[i];
        const Rect row{6, top_ + (i - first_) * row_height_, tree_width_ - 15, row_height_ - 2};
        if (i == row_ || row.contains(mouse_x, mouse_y)) fill(context, row, i == row_ ? hover : surface);
        if (i == row_) fill(context, {row.x, row.y, 3, row.h}, accent);
        draw_node(context, node, row, i == row_, node.entry ? config.entries()[*node.entry].overridden : node.overrides != 0);
    }
    scrollbar(tree_width_, tree_.size(), first_, visible_, row_height_, false);
    const DetailLayout layout(tree_width_, width);
    if (!tree_.size()) {
        text(context, layout.left, 66, fit(context, "No matching settings", layout.width), quiet);
        return;
    }
    if (height >= 210) {
        const Rect button{0, height - tools_height, tree_width_ - 1, tools_height};
        if (button.contains(mouse_x, mouse_y)) fill(context, button, surface);
        fill(context, {0, button.y, button.w, 1}, line);
        text(context, 18, button.y + 9, fit(context, tree_.any_open() ? "Collapse all" : "Expand all", button.w - 26), accent);
    }

    if (panel() != SettingsPanel::Details) return;
    const int branch = tree_.section(row_);
    const auto& section = tree_[branch];
    auto title = branch_label(section);
    if (section.parent >= 0) title = branch_label(tree_[section.parent]) + " / " + title;
    const bool editing = mode_ == Mode::Value;
    const auto status = editing ? guidance(config.entries()[tree_[row_].entry.value()]) :
        std::to_string(section.settings) + (section.settings == 1 ? " setting" : " settings");
    context.set_font_size(14);
    const float reserve = layout.narrow ? 0 : std::min(layout.width * .58f, context.measure_text(status).get_x() + 16);
    text(context, layout.left, layout.narrow ? 53 : 61, fit(context, title, (layout.width - reserve) * .7f), ink, 20);
    const auto caption = fit(context, status, layout.narrow ? layout.width : reserve - 12);
    const float x = layout.narrow ? layout.left : layout.left + layout.width - context.measure_text(caption).get_x();
    text(context, x, layout.narrow ? 79 : 66, caption, quiet);
    for (int i = detail_first_; i < std::min(section.settings, detail_first_ + detail_visible_); ++i) {
        const size_t index = tree_.entry_at(branch, i);
        const auto& entry = config.entries()[index];
        const float y = top_ + (i - detail_first_) * detail_height_;
        const bool active = tree_[row_].entry == index;
        const bool supported = entry.desktop_supported();
        const auto box = layout.value(y, entry.overridden);
        const bool aggregate = section.path == "profile" || section.path == "hint";
        const auto label = aggregate ? entry.name().substr(section.path.size() + 1) : entry.key;
        if (active) fill(context, {layout.left - 6, y, layout.width + 12, detail_height_ - 2}, surface);
        text(context, layout.left, y + (layout.narrow ? 2 : 12),
             fit(context, label, layout.narrow ? layout.width : layout.value_x - 10), active ? accent : supported ? ink : quiet);
        if (!supported) {
            text(context, box.x + 8, box.y + 6, fit(context, "INI only", box.w - 12), quiet);
            continue;
        }
        fill(context, box, box.contains(mouse_x, mouse_y) ? hover : active ? background : surface);
        if (entry.overridden) text(context, box.x + box.w + 10, box.y + 7, "Reset", accent, 13);
        if (active && editing) {
            outline(context, box, accent);
            draw_input(context, 0, box.x + 8, box.y + 6, box.w - 16, focused);
            continue;
        }
        float inset = 8;
        if (entry.kind == IniSetting::Kind::COLOR && entry.value.size() == 7) {
            uint32_t rgb = 0;
            std::from_chars(entry.value.data() + 1, entry.value.data() + entry.value.size(), rgb, 16);
            fill(context, {box.x + inset, box.y + 8, 14, 14}, rgba((rgb << 8) | 255));
            inset += 21;
        }
        const bool toggle = entry.kind == IniSetting::Kind::BOOL;
        const bool on = toggle && entry.value == "true";
        const auto value = toggle ? (on ? "On" : "Off") : entry.value.empty() ? "Unset" : entry.value;
        text(context, box.x + inset, box.y + 6, fit(context, value, box.w - inset - 7),
             entry.value.empty() ? quiet : on ? accent : ink);
    }
    scrollbar(width, section.settings, detail_first_, detail_visible_, detail_height_, true);
}

}
