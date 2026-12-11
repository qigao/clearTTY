#include "shortcut_text.hpp"

#include <unicode.h>
#include <string_view>

namespace cleartty {
namespace {

char32_t single_scalar(std::string_view text) {
    if (text.empty() || text.size() > 4) return 0;
    unicode_scalar scalar{};
    size_t cursor = 0;
    if (unicode_utf8_next(vstr_from_buf(text.data(), text.size()), &cursor, &scalar) != SALTS_UNICODE_OK ||
        cursor != text.size()) return 0;
    return static_cast<char32_t>(scalar.value);
}

char32_t expected_scalar(const gcanvas::key_event& event) {
    using namespace gcanvas;
    if (event.mods & (KEY_MOD_CONTROL | KEY_MOD_ALT | KEY_MOD_SUPER)) return 0;

    const bool shift = (event.mods & KEY_MOD_SHIFT) != 0;
    const bool caps = (event.mods & KEY_MOD_CAPS_LOCK) != 0;
    const auto base = event.base_layout_key();
    auto scalar = event.key_name.empty() ? base : single_scalar(event.key_name);
    const auto shifted = shift ? single_scalar(event.shifted_key_name) : 0;
    if (shifted) scalar = shifted;

    if (scalar >= U'A' && scalar <= U'Z') scalar += U'a' - U'A';
    if (scalar >= U'a' && scalar <= U'z') return shift != caps ? scalar - (U'a' - U'A') : scalar;
    if (!shift || shifted || scalar == U' ') return scalar;
    if (scalar != base || scalar == 0) return 0;

    // The SDK leaves the Shift translation empty on some providers. Use
    // the US mapping only if the available base key name agrees with it.
    constexpr std::u32string_view unshifted = U"1234567890`-=[]\\;',./";
    constexpr std::u32string_view shifted_us = U"!@#$%^&*()~_+{}|:\"<>?";
    const auto index = unshifted.find(scalar);
    return index == std::u32string_view::npos ? 0 : shifted_us[index];
}

}

void ShortcutText::key(const gcanvas::key_event& event, bool handled) {
    if (event.action != gcanvas::ACTION_PRESS && event.action != gcanvas::ACTION_REPEAT) return;
    if (event.key_input_id) {
        handled_id_ = handled ? event.key_input_id : 0;
        return;
    }
    if (overflow_) return;
    const char32_t scalar = expected_scalar(event);
    if (!scalar) return;
    if (first_ == end_) first_ = end_ = 0;
    if (end_ == predictions_.size()) {
        // With no trustworthy association left, preserve untagged commits
        // for the rest of this pump. This queue never owns terminal input.
        overflow_ = true;
        return;
    }
    predictions_[end_++] = {scalar, handled};
}

bool ShortcutText::suppress(const gcanvas::text_input_event& event) {
    using gcanvas::text_input_kind;
    if (event.kind == text_input_kind::CompositionStart) reset();
    if (event.kind != text_input_kind::Commit || event.composition_id) return false;
    if (event.key_input_id) return event.key_input_id == handled_id_;
    if (overflow_ || first_ == end_) return false;
    const char32_t scalar = single_scalar(event.text);
    if (!scalar) return false;
    for (size_t i = first_; i < end_; ++i) {
        if (predictions_[i].scalar != scalar) continue;
        first_ = i + 1;
        return predictions_[i].handled;
    }
    return false;
}

void ShortcutText::complete(uint64_t id) {
    if (handled_id_ == id) handled_id_ = 0;
}

void ShortcutText::reset_predictions() {
    first_ = end_ = 0;
    overflow_ = false;
}

void ShortcutText::reset() {
    reset_predictions();
    handled_id_ = 0;
}

}
