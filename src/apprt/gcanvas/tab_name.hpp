#ifndef CLEARTTY_GCANVAS_TAB_NAME_HPP
#define CLEARTTY_GCANVAS_TAB_NAME_HPP

#include <core/tstr.h>
#include <gcanvas/event.hpp>
#include <memory>
#include <string_view>

namespace gcanvas { class Context; }

namespace cleartty {

class TerminalView;

struct FreeTabName { void operator()(tstr value) const { tstr_free(value); } };
using TabName = std::unique_ptr<char, FreeTabName>;

const char* tab_name_error(vstr text);

class TabNameEditor {
public:
    bool active() const { return bool(draft_); }
    uint64_t composition() const { return composition_; }
    vstr value() const { return tstr_to_v(draft_.get()); }
    const char* error() const { return error_; }
    void set_error(const char* error) { error_ = error; }

    bool open(std::string_view name);
    void close();
    void select_all();
    void move(bool right, bool edge = false);
    void erase(bool forwards);
    void insert(vstr text);
    void text_event(const gcanvas::text_input_event& event);
    gcanvas::text_input_target draw(gcanvas::Context& context, TerminalView& view, int width, int height) const;

private:
    void replace(size_t start, size_t end, vstr text);

    TabName draft_, preedit_;
    size_t caret_ = 0;
    uint64_t composition_ = 0;
    bool selected_ = false;
    const char* error_ = nullptr;
};

}
#endif
