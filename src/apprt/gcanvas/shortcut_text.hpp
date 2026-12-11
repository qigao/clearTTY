#ifndef CLEARTTY_GCANVAS_SHORTCUT_TEXT_HPP
#define CLEARTTY_GCANVAS_SHORTCUT_TEXT_HPP

#include <gcanvas/event.hpp>
#include <array>

namespace cleartty {

// The window thread owns these associations for one gCanvas event pump.
// Native scope IDs are authoritative. For backends without IDs, remember
// printable predictions in key order, including keys that were not handled.
class ShortcutText {
public:
    void key(const gcanvas::key_event& event, bool handled);
    bool suppress(const gcanvas::text_input_event& event);
    void complete(uint64_t id);
    void reset_predictions();
    void reset();

private:
    struct Prediction { char32_t scalar; bool handled; };
    std::array<Prediction, 64> predictions_{};
    size_t first_ = 0, end_ = 0;
    bool overflow_ = false;
    uint64_t handled_id_ = 0;
};

}

#endif
