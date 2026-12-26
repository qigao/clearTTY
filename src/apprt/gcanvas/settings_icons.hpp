#ifndef CLEARTTY_GCANVAS_SETTINGS_ICONS_HPP
#define CLEARTTY_GCANVAS_SETTINGS_ICONS_HPP

#include <gcanvas/context.hpp>
#include <string_view>

namespace cleartty::settings_ui {

// Cache the 16 px outlines independently of the user's terminal font and theme.
inline void draw_icon(gcanvas::Context& context, std::string_view name, float x, float y,
                      const gcanvas::color& tint) {
    struct Icon {
        std::string_view name;
        gcanvas::Path path;
    };
    using gcanvas::Path;
    static const Icon icons[]{
        {"settings", Path::from_svg("M6.5 1h3l.5 2 1 .6 2-.6 1.5 2.5-1.5 1.6v1.8l1.5 1.6L13 13l-2-.6-1 .6-.5 2h-3"
                                    "L6 13l-1-.6-2 .6-1.5-2.5L3 8.9V7.1L1.5 5.5 3 3l2 .6 1-.6Z")
                         .ellipse(8, 8, 2.3f, 2.3f)},
        {"tree", Path::from_svg("M2 2h4v4H2ZM4 6v7h5M4 8h5M9 6h5v3H9ZM9 11h5v3H9Z")},
        {"ini", Path::from_svg("M3 1.5h6l4 4v9H3ZM9 2v4h4M5 9h6M5 12h4")},
        {"theme", Path::from_svg("M8 1.5C4 1.5 1.5 4 1.5 8"
                                 "C1.5 12 5 14.5 8 14.5Q10 14.5 9 12Q8 10 11 10Q14.5 10 14.5 7"
                                 "C14.5 4 11 1.5 8 1.5Z")
                      .ellipse(4.5f, 8, .5f, .5f).ellipse(7, 5, .5f, .5f).ellipse(11, 6, .5f, .5f)},
        {"font", Path::from_svg("M2 14 7.5 2h1L14 14M4 10h8")},
        {"app", Path::from_svg("M4 2 14 8 4 14Z")},
        {"window", Path::from_svg("M1.5 3h13v10h-13ZM2 6h12M5 3v3")},
        {"renderer", Path::from_svg("M3.5 3.5h9v9h-9ZM6.5 6.5h3v3h-3ZM6 1v2M10 1v2M6 13v2M10 13v2"
                                    "M1 6h2M1 10h2M13 6h2M13 10h2")},
        {"surface", Path::from_svg("M1.5 3h13v10h-13ZM4 6l2.5 2L4 10M8 10h4")},
        {"quick_terminal", Path::from_svg("M9.5 1 3 9h4.5L6.5 15 13 7H8.5Z")},
        {"limits", Path::from_svg("M3 13a6.5 6.5 0 1 1 10 0M8 10l3-5").ellipse(8, 10, 1, 1)},
        {"cursor", Path::from_svg("M4 2q4 0 4 2v8q0 2-4 2M12 2q-4 0-4 2M8 12q0 2 4 2M5 8h6")},
        {"clipboard", Path::from_svg("M5 3H3v11h10V3h-2M5.5 1.5h5v3h-5ZM5 8h6M5 11h4")},
        {"notifications", Path::from_svg("M2 12Q4 10 4 6a4 4 0 0 1 8 0Q12 10 14 12ZM6 14q2 2 4 0")},
        {"profile", Path::from_svg("M2 14q0-5 6-5q6 0 6 5").ellipse(8, 4.5f, 2.8f, 2.8f)},
        {"hint", Path::from_svg("M6 11Q6 10 4.5 8a4.5 4.5 0 1 1 7 0Q10 10 10 11ZM6 14h4")},
    };
    for (const auto& icon : icons) {
        if (icon.name != name) continue;
        context.stroke_path(icon.path, gcanvas::Paint::solid(tint), 1.4f, gcanvas::Transform::translation(x, y));
        return;
    }
}

}
#endif
