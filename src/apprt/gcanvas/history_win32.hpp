#pragma once

#ifdef _WIN32
#include <cleartty/terminal_colors.h>
extern "C" {
#include <cleartty/screen.h>
}
struct cleartty_render_state;
#include <future>
#include <memory>
#include <threads/threads.h>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace cleartty {

// Address-stable Salts mutex usable with C++ scope guards.
class HistoryMutex {
    mtx_t value_{};
public:
    HistoryMutex() {
        if (mtx_init(&value_, mtx_plain) != thrd_success)
            throw std::runtime_error("Cannot initialize history mutex");
    }
    HistoryMutex(const HistoryMutex&) = delete;
    HistoryMutex& operator=(const HistoryMutex&) = delete;
    ~HistoryMutex() { mtx_destroy(&value_); }
    void lock() { if (mtx_lock(&value_) != thrd_success) std::abort(); }
    void unlock() { if (mtx_unlock(&value_) != thrd_success) std::abort(); }
    void wait(cnd_t& condition) {
        if (cnd_wait(&condition, &value_) != thrd_success) std::abort();
    }
};

// One archive per PTY. Only plain, resolved primary-screen text crosses
// this boundary. Worker jobs own their data, never a terminal or window.
class History {
public:
    static std::unique_ptr<History> open();
    ~History();
    const cleartty_history_sink* sink() const { return &sink_; }
    bool active() const { return page_ || loading_.valid(); }
    void previous();
    void leave();
    void scroll(int64_t rows);
    const cleartty_render_state* frame(uint16_t cols, uint16_t rows, double now);
    std::string label() const;

private:
    struct Stream;
    struct Page;
    History();
    static void append(void* context, const char* data, size_t size) noexcept;
    void flush(bool closing);
    void request(int64_t session, int64_t boundary, bool newer, bool previous);

    cleartty_history_sink sink_{append, this};
    std::shared_ptr<Stream> stream_;
    HistoryMutex mutex_;
    std::string buffer_;
    std::shared_ptr<Page> page_;
    std::future<std::shared_ptr<Page>> loading_;
    uint16_t cols_ = 0, rows_ = 0;
    double due_ = 0;
    bool unavailable_ = false, keep_if_empty_ = false;
};

} // namespace cleartty
#endif
