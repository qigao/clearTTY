#ifndef CLEARTTY_GCANVAS_SETTINGS_UI_HPP
#define CLEARTTY_GCANVAS_SETTINGS_UI_HPP

#include <gcanvas/context.hpp>
#include <unicode.h>
#include <algorithm>
#include <string>
#include <vector>

namespace cleartty::settings_ui {

inline constexpr int tab_height = 48;

inline float tree_width(float width) {
    return std::min(width * .46f, std::clamp(width * .29f, 145.f, 280.f));
}

struct Rect {
    float x, y, w, h;
    bool contains(double px, double py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

inline const gcanvas::color background{22, 27, 36}, sidebar_ink{16, 21, 30}, surface{31, 39, 52},
    hover{44, 56, 73}, line{63, 76, 95}, ink{238, 242, 248}, quiet{167, 183, 202},
    accent{128, 216, 196}, dark_ink{18, 40, 40}, danger{255, 171, 153};

inline void fill(gcanvas::Context& context, Rect rect, const gcanvas::color& color) {
    if (rect.w <= 0 || rect.h <= 0) return;
    context.set_fill_color(color);
    context.fill_rect(rect.x, rect.y, rect.w, rect.h);
}

inline void outline(gcanvas::Context& context, Rect rect, const gcanvas::color& color, float width = 1) {
    if (rect.w <= 0 || rect.h <= 0) return;
    context.set_stroke_color(color);
    context.set_line_width(width);
    context.stroke_rect(rect.x, rect.y, rect.w, rect.h);
}

inline void text(gcanvas::Context& context, float x, float y, const std::string& value,
                 const gcanvas::color& color = ink, int size = 14) {
    context.set_font_size(size);
    context.set_fill_color(color);
    context.draw_text(x, y, value);
}

// Keep distinguishing suffixes visible even when two profiles share a long prefix.
inline std::string fit(gcanvas::Context& context, const std::string& value, float width) {
    context.set_font_size(14);
    if (context.measure_text(value).get_x() <= width) return value;
    std::vector<size_t> offsets{0};
    const auto input = vstr_from_buf(value.data(), value.size());
    size_t next = 0;
    vstr cluster;
    while (unicode_grapheme_next(input, &next, &cluster) == SALTS_UNICODE_OK) offsets.push_back(next);
    std::string result;
    for (size_t count = 0; count + 1 < offsets.size(); ++count) {
        auto shorter = value.substr(0, offsets[(count + 1) / 2]) + u8"…" +
            value.substr(offsets[offsets.size() - 1 - count / 2]);
        if (context.measure_text(shorter).get_x() > width) break;
        result = std::move(shorter);
    }
    return result;
}

inline gcanvas::color rgba(uint32_t value) {
    return {static_cast<int>((value >> 24) & 255), static_cast<int>((value >> 16) & 255),
            static_cast<int>((value >> 8) & 255), static_cast<int>(value & 255)};
}

}

#endif
