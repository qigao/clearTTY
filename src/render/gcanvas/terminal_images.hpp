#ifndef CLEARTTY_GCANVAS_TERMINAL_IMAGES_HPP
#define CLEARTTY_GCANVAS_TERMINAL_IMAGES_HPP

#include "terminal_media.h"
#include <array>
#include <memory>
#include <vector>

namespace gcanvas { class Context; class Image; }

namespace cleartty {

enum class ImageLayer { BelowBackground, BehindText, AboveText };

class TerminalImages {
public:
    void prepare(gcanvas::Context& context, const cleartty_render_state& snapshot);
    void clear();
    bool has(ImageLayer layer) const;
    bool draw(gcanvas::Context& context, ImageLayer layer, float cell_width, float cell_height,
        float left, float top) const;

private:
    struct Slot {
        const cleartty_image_pixels* identity;
        uint32_t x, y;
    };

    void upload(gcanvas::Context& context, const cleartty_render_state& snapshot,
        const std::vector<const canvas_image_draw*>& sources);

    static constexpr std::array<uint32_t, 3> edges_{256, 1024, 4096};
    std::array<gcanvas::Image*, edges_.size()> textures_{};
    gcanvas::Image* active_texture_ = nullptr;
    std::unique_ptr<canvas_image_refs, decltype(&canvas_image_release)>
        refs_{nullptr, canvas_image_release};
    std::vector<Slot> slots_;
    std::vector<canvas_image_draw> draws_;
};

}

#endif
