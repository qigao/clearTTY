#include "tab_name.hpp"
#include "terminal_view.hpp"

#include <cleartty/workspace.h>
#include <gcanvas/context.hpp>
#include <unicode.h>
#include <algorithm>

namespace cleartty {
namespace {
constexpr const char* name_limit = "Tab name is too long";
constexpr const char* memory_error = "Could not allocate the tab name";

size_t boundary(vstr text, size_t position, bool right) {
    size_t offset = 0, prior = 0;
    vstr grapheme;
    while (unicode_grapheme_next(text, &offset, &grapheme) == SALTS_UNICODE_OK) {
        if (offset > position) return right ? offset : prior;
        if (!right && offset == position) return prior;
        prior = offset;
    }
    return right ? text.len : prior;
}

std::string_view canvas_text(vstr text) {
    return text.len ? std::string_view(text.data, text.len) : std::string_view{};
}
}

const char* tab_name_error(vstr text) {
    if (text.len > CLEARTTY_WORKSPACE_MAX_NAME_BYTES) return name_limit;
    size_t offset = 0, units = 0;
    while (offset < text.len) {
        unicode_scalar scalar;
        if (unicode_utf8_next(text, &offset, &scalar) != SALTS_UNICODE_OK || scalar.value < 0x20 ||
            (scalar.value >= 0x7f && scalar.value <= 0x9f)) return "Use printable text for the tab name";
        units += scalar.value >= 0x10000 ? 2 : 1;
        if (units > CLEARTTY_WORKSPACE_MAX_NAME_UNITS) return name_limit;
    }
    return nullptr;
}

bool TabNameEditor::open(std::string_view name) {
    close();
    const vstr text = vstr_from_buf(name.data(), name.size());
    if (tab_name_error(text)) return false;
    draft_.reset(tstr_from_v(text));
    if (!draft_) return false;
    select_all();
    return true;
}

void TabNameEditor::close() {
    draft_.reset();
    preedit_.reset();
    caret_ = 0;
    composition_ = 0;
    selected_ = false;
    error_ = nullptr;
}

void TabNameEditor::select_all() {
    selected_ = true;
    caret_ = value().len;
}

void TabNameEditor::move(bool right, bool edge) {
    caret_ = edge || selected_ ? (right ? value().len : 0) : boundary(value(), caret_, right);
    selected_ = false;
}

void TabNameEditor::replace(size_t start, size_t end, vstr text) {
    const vstr old = value();
    if (text.len > CLEARTTY_WORKSPACE_MAX_NAME_BYTES - (old.len - (end - start))) {
        error_ = name_limit;
        return;
    }
    const vstr left = vstr_sub(old, 0, start), right = vstr_sub(old, end, old.len - end);
    tstr candidate = tstr_from_v(left);
    if (!candidate || !tstr_append(&candidate, text) || !tstr_append(&candidate, right)) {
        tstr_free(candidate);
        error_ = memory_error;
        return;
    }
    TabName owned(candidate);
    error_ = tab_name_error(tstr_to_v(candidate));
    if (error_) return;
    draft_ = std::move(owned);
    caret_ = left.len + text.len;
    if (caret_ && caret_ < value().len) caret_ = boundary(value(), caret_ - 1, true);
    selected_ = false;
}

void TabNameEditor::erase(bool forwards) {
    const size_t start = selected_ ? 0 : (forwards ? caret_ : boundary(value(), caret_, false));
    const size_t end = selected_ ? value().len : (forwards ? boundary(value(), caret_, true) : caret_);
    replace(start, end, {});
}

void TabNameEditor::insert(vstr text) {
    if (text.len) replace(selected_ ? 0 : caret_, selected_ ? value().len : caret_, text);
}

void TabNameEditor::text_event(const gcanvas::text_input_event& event) {
    using gcanvas::text_input_kind;
    const vstr text = vstr_from_buf(event.text.data(), event.text.size());
    switch (event.kind) {
    case text_input_kind::CompositionStart:
        composition_ = event.composition_id;
        preedit_.reset();
        break;
    case text_input_kind::CompositionUpdate:
        if (event.composition_id == composition_)
            preedit_.reset(tab_name_error(text) ? nullptr : tstr_from_v(text));
        break;
    case text_input_kind::CompositionEnd:
        if (event.composition_id == composition_) {
            composition_ = 0;
            preedit_.reset();
        }
        break;
    case text_input_kind::Commit:
        if (event.composition_id == 0 || event.composition_id == composition_) {
            insert(text);
            preedit_.reset();
        }
        break;
    }
}

gcanvas::text_input_target TabNameEditor::draw(gcanvas::Context& context, TerminalView& view, int width, int height) const {
    if (width < 64 || height < 88) return {composition_, 0, 0};
    const float panel_width = static_cast<float>(std::min(420, width - 24));
    const float x = (static_cast<float>(width) - panel_width) / 2;
    const float y = (static_cast<float>(height) - 88) / 2;
    const float field_left = x + 11, field_right = x + panel_width - 11;
    const float text_y = y + 37;
    context.set_fill_color({17, 20, 25, 190});
    context.fill_rect(0, 0, static_cast<float>(width), static_cast<float>(height));
    context.set_fill_color({36, 42, 51});
    context.fill_rounded_rect(x, y, panel_width, 88, 6);
    context.use_default_font();
    context.set_font_size(14);
    context.set_fill_color({244, 247, 251});
    context.draw_text(field_left, y + 10, "Rename tab");
    context.set_fill_color({119, 182, 255});
    context.fill_rounded_rect(field_left, y + 30, field_right - field_left, 27, 3);
    context.set_fill_color({20, 24, 31});
    context.fill_rounded_rect(field_left + 1, y + 31, field_right - field_left - 2, 25, 2);

    const auto text = value();
    const auto left = canvas_text(vstr_sub(text, 0, caret_));
    const auto right = canvas_text(vstr_sub(text, caret_, text.len - caret_));
    const auto preedit = canvas_text(tstr_to_v(preedit_.get()));
    const float left_width = view.measure_caption(left);
    const float preedit_width = view.measure_caption(preedit);
    const float natural_left = field_left + 6;
    const float start = natural_left - std::max(0.f, natural_left + left_width + preedit_width - field_right + 6);
    const float caret = start + left_width;
    context.set_rect_mask(field_left + 2, y + 32, field_right - field_left - 4, 23);
    if (selected_ && preedit.empty()) {
        context.set_fill_color({50, 96, 150});
        context.fill_rect(start, y + 34, left_width, 20);
    }
    const gcanvas::color ink(244, 247, 251);
    if (!selected_ || preedit.empty()) view.draw_caption(start, text_y, left, ink);
    const float preedit_left = selected_ && !preedit.empty() ? natural_left : caret;
    view.draw_caption(preedit_left, text_y, preedit, ink);
    view.draw_caption(preedit_left + preedit_width, text_y, right, ink);
    if (!selected_ || !preedit.empty()) {
        context.set_fill_color({119, 182, 255});
        if (!preedit.empty()) context.fill_rect(preedit_left, text_y + 15, preedit_width, 1);
        context.fill_rect(preedit_left + preedit_width, y + 34, 1, 19);
    }
    context.remove_rect_mask();
    context.set_rect_mask(field_left, y + 61, field_right - field_left, 23);
    context.set_fill_color(error_ ? gcanvas::color(255, 175, 173) : gcanvas::color(181, 190, 202));
    context.draw_text(field_left, y + 66, error_ ? error_ : "Enter to save, Esc to cancel");
    context.remove_rect_mask();
    return {composition_, std::min(preedit_left + preedit_width, field_right - 3), y + 56};
}

}
