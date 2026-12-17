#include "history_win32.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

extern "C" {
#include <cleartty/render_state.h>
#include <cleartty/allocation.h>
#include <cleartty/transcript.h>
}
#include <algorithm>
#include <chrono>
#include <coro/coro.h>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <file/fs.h>
#include <functional>
#include <stdexcept>
#include <mutex>
#include <utility>
#include <vector>

namespace cleartty {
namespace {

// Use the OS SQLite implementation. An unavailable database must never
// prevent shell startup. Only the storage thread enters this API.
struct sqlite3;
struct sqlite3_stmt;
constexpr int row = 100, done = 101;
class SQLite {
    HMODULE library_ = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    template<class F> F load(const char* name) {
        const auto entry = library_ ? GetProcAddress(library_, name) : nullptr;
        if (!entry) throw std::runtime_error("Windows SQLite is unavailable");
        return reinterpret_cast<F>(entry);
    }
public:
    using Callback = int (*)(void*, int, char**, char**);
    int (*open)(const void*, sqlite3**) = load<decltype(open)>("sqlite3_open16");
    int (*close)(sqlite3*) = load<decltype(close)>("sqlite3_close");
    int (*busy)(sqlite3*, int) = load<decltype(busy)>("sqlite3_busy_timeout");
    int (*exec)(sqlite3*, const char*, Callback, void*, char**) = load<decltype(exec)>("sqlite3_exec");
    int (*prepare)(sqlite3*, const char*, int, sqlite3_stmt**, const char**) = load<decltype(prepare)>("sqlite3_prepare_v2");
    int (*bind)(sqlite3_stmt*, int, int64_t) = load<decltype(bind)>("sqlite3_bind_int64");
    int (*text)(sqlite3_stmt*, int, const char*, int, void (*)(void*)) = load<decltype(text)>("sqlite3_bind_text");
    int (*step)(sqlite3_stmt*) = load<decltype(step)>("sqlite3_step");
    int (*reset)(sqlite3_stmt*) = load<decltype(reset)>("sqlite3_reset");
    int (*finalize)(sqlite3_stmt*) = load<decltype(finalize)>("sqlite3_finalize");
    int64_t (*integer)(sqlite3_stmt*, int) = load<decltype(integer)>("sqlite3_column_int64");
    const unsigned char* (*string)(sqlite3_stmt*, int) = load<decltype(string)>("sqlite3_column_text");
    int64_t (*last)(sqlite3*) = load<decltype(last)>("sqlite3_last_insert_rowid");
    ~SQLite() { FreeLibrary(library_); }
};

void check(int result) {
    if (result) throw std::runtime_error("ClearTTY history database operation failed");
}

struct Database {
    SQLite sql;
    sqlite3* db = nullptr;
    void execute(const char* query) { check(sql.exec(db, query, nullptr, nullptr, nullptr)); }
    explicit Database(const std::filesystem::path& path) {
        std::filesystem::path directory = path.root_path();
        const auto parent = path.parent_path().relative_path();
        for (const auto& component : parent) {
            directory /= component;
            const auto utf8 = directory.u8string();
            fs_stat_t info{};
            if (fs_stat(utf8.c_str(), &info) == 0 && info.is_directory) continue;
            if (fs_mkdir(utf8.c_str(), 0700) != 0 &&
                (fs_stat(utf8.c_str(), &info) != 0 || !info.is_directory))
                throw std::runtime_error("Cannot create history directory");
        }
        try {
            check(sql.open(path.c_str(), &db));
            check(sql.busy(db, 1500));
            execute("PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;"
                    "CREATE TABLE IF NOT EXISTS sessions(id INTEGER PRIMARY KEY, started TEXT DEFAULT CURRENT_TIMESTAMP, ended TEXT);"
                    "CREATE INDEX IF NOT EXISTS closed_sessions ON sessions(ended,id) WHERE ended IS NOT NULL;"
                    "CREATE TABLE IF NOT EXISTS lines(session INTEGER, seq INTEGER, text TEXT NOT NULL,"
                    " PRIMARY KEY(session,seq)) WITHOUT ROWID;");
        } catch (...) {
            if (db) sql.close(db);
            throw;
        }
    }
    ~Database() { sql.close(db); }
};

struct Statement {
    SQLite& sql;
    sqlite3_stmt* stmt = nullptr;
    Statement(Database& db, const char* query) : sql(db.sql) {
        check(sql.prepare(db.db, query, -1, &stmt, nullptr));
    }
    ~Statement() { sql.finalize(stmt); }
    void bind(int i, int64_t n) { check(sql.bind(stmt, i, n)); }
    int64_t integer(int i) const { return sql.integer(stmt, i); }
    std::string text(int i) const {
        const auto* value = sql.string(stmt, i);
        if (!value) throw std::runtime_error("Missing history text");
        return reinterpret_cast<const char*>(value);
    }
    bool next() {
        const int result = sql.step(stmt);
        if (result != row && result != done) check(result);
        return result == row;
    }
};

std::filesystem::path database_path() {
    if (const auto* value = _wgetenv(L"CLEARTTY_HISTORY_DB"); value && *value)
        return std::wstring_view(value) == L"off" ? std::filesystem::path{} : std::filesystem::path(value);
    const auto* local = _wgetenv(L"LOCALAPPDATA");
    return local && *local ? std::filesystem::path(local) / "ClearTTY" / "history.sqlite3" : std::filesystem::path{};
}

// SQLite and the paging coroutine stay on the same worker. No SQLite
// statement or queue lock is held while a page yields to a pending write.
class Store {
    using Job = std::function<void(Database&)>;
    struct Work { Job job; size_t bytes; bool page; };
    std::filesystem::path path_;
    HistoryMutex mutex_;
    cnd_t wake_{};
    std::deque<Work> queue_;
    size_t bytes_ = 0;
    bool stopping_ = false;
    thrd_t thread_{};

    static int start(void* context) noexcept {
        static_cast<Store*>(context)->run();
        return 0;
    }
    void signal() {
        if (cnd_signal(&wake_) != thrd_success) std::abort();
    }
    Work take() {
        auto work = std::move(queue_.front());
        bytes_ -= work.bytes;
        queue_.pop_front();
        return work;
    }
    static void execute(Job& job, Database& db) noexcept {
        try { job(db); }
        catch (const std::exception& error) { std::fprintf(stderr, "ClearTTY history: %s\n", error.what()); }
        catch (...) { std::fprintf(stderr, "ClearTTY history job failed\n"); }
    }
    struct PageJob { Job& job; Database& db; };
    static void read_page(coro_t*, void* context) noexcept {
        auto& page = *static_cast<PageJob*>(context);
        execute(page.job, page.db);
    }
    void run() noexcept {
        try {
            Database db(path_);
            std::unique_ptr<coro_t, decltype(&coro_destroy)> reader(nullptr, coro_destroy);
            for (;;) {
                std::unique_lock lock(mutex_);
                while (!stopping_ && queue_.empty()) mutex_.wait(wake_);
                if (queue_.empty()) break;
                auto work = take();
                lock.unlock();
                if (!work.page) {
                    execute(work.job, db);
                    continue;
                }
                PageJob page{work.job, db};
                if (reader && coro_reset(reader.get(), read_page, &page) != 0) reader.reset();
                if (!reader) {
                    const coro_opts_t options{1024 * 1024, 0, nullptr};
                    reader.reset(coro_create(read_page, &page, &options));
                }
                if (!reader) {
                    // A stack allocation failure still permits serial reads.
                    execute(work.job, db);
                    continue;
                }
                for (;;) {
                    if (coro_resume(reader.get()) != 0)
                        throw std::runtime_error("Cannot resume history reader");
                    if (!coro_alive(reader.get())) break;
                    // Service at most one committed batch per yield. Never
                    // skip an earlier read or starve reflow under heavy output.
                    std::unique_lock pending(mutex_);
                    if (!queue_.empty() && !queue_.front().page) {
                        auto write = take();
                        pending.unlock();
                        execute(write.job, db);
                    }
                }
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "ClearTTY history: %s\n", error.what());
            std::lock_guard lock(mutex_);
            stopping_ = true;
            queue_.clear();
        }
    }
public:
    explicit Store(std::filesystem::path path) : path_(std::move(path)) {
        if (cnd_init(&wake_) != thrd_success) throw std::runtime_error("Cannot initialize history wakeup");
        if (thrd_create(&thread_, start, this) != thrd_success) {
            cnd_destroy(&wake_);
            throw std::runtime_error("Cannot start history storage");
        }
    }
    ~Store() {
        { std::lock_guard lock(mutex_); stopping_ = true; }
        signal();
        int result;
        if (thrd_join(thread_, &result) != thrd_success) std::abort();
        cnd_destroy(&wake_);
    }
    bool post(Job job, size_t bytes = 0, bool page = false) {
        std::lock_guard lock(mutex_);
        if (stopping_ || bytes > 16 * 1024 * 1024 - bytes_) return false;
        queue_.push_back({std::move(job), bytes, page});
        bytes_ += bytes;
        signal();
        return true;
    }
};

Store& store() {
    static Store instance(database_path());
    return instance;
}

} // namespace

struct History::Stream {
    int64_t id = 0, seq = 0;
    void begin(Database& db) {
        db.execute("INSERT INTO sessions DEFAULT VALUES");
        id = db.sql.last(db.db);
    }
    std::string line;
    void write(Database& db, const std::string& data, bool closing) {
        if (!id && data.empty()) return;
        if (!id) begin(db);
        db.execute("BEGIN IMMEDIATE");
        try {
            Statement insert(db, "INSERT INTO lines VALUES(?,?,?)");
            insert.bind(1, id);
            auto emit = [&] {
                insert.bind(2, ++seq);
                check(db.sql.text(insert.stmt, 3, line.c_str(), static_cast<int>(line.size()), nullptr));
                insert.next();
                check(db.sql.reset(insert.stmt));
                // Release SQLite's static binding before changing its storage.
                check(db.sql.text(insert.stmt, 3, "", 0, nullptr));
                line.clear();
            };
            for (unsigned char byte : data) {
                if (byte == '\n') emit();
                else {
                    // Bound an unbroken stream, splitting only at UTF-8 boundaries.
                    if (line.size() >= 4096 && (byte & 0xc0u) != 0x80u) emit();
                    line.push_back(static_cast<char>(byte));
                }
            }
            if (closing) {
                if (!line.empty()) emit();
                Statement finish(db, seq ? "UPDATE sessions SET ended=strftime('%Y-%m-%d %H:%M:%f','now') WHERE id=?" :
                                            "DELETE FROM sessions WHERE id=?");
                finish.bind(1, id);
                finish.next();
            }
            db.execute("COMMIT");
        } catch (...) {
            db.execute("ROLLBACK");
            throw;
        }
    }
};

History::History() : stream_(std::make_shared<Stream>()) {
    store().post([stream = stream_](Database& db) { stream->begin(db); });
}

std::unique_ptr<History> History::open() {
    try {
        if (!database_path().empty()) return std::unique_ptr<History>(new History);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ClearTTY history: %s\n", error.what());
    }
    return {};
}

void History::append(void* context, const char* data, size_t size) noexcept {
    auto& self = *static_cast<History*>(context);
    try {
        std::lock_guard lock(self.mutex_);
        self.buffer_.append(data, size);
        if (self.buffer_.size() >= 32768) self.flush(false);
    } catch (...) {
        // Storage failure must never propagate through the C parser.
    }
}

void History::flush(bool closing) {
    if (buffer_.empty() && !closing) return;
    const auto bytes = buffer_.size();
    if (!store().post([stream = stream_, data = std::exchange(buffer_, {}), closing](Database& db) {
        stream->write(db, data, closing);
    }, bytes)) {
        if (closing)
            store().post([stream = stream_](Database& db) { stream->write(db, "\n[ClearTTY history truncated]\n", true); });
        else buffer_ = "\n[ClearTTY history truncated]\n";
    }
}

History::~History() {
    // The pane has already retired its PTY and resize worker.
    try { flush(true); } catch (...) {}
}

struct History::Page {
    int64_t session = 0, first = 0, last = 0;
    std::string started;
    cleartty_terminal terminal{};
    cleartty_render_state state{};
    ~Page() {
        cleartty_render_state_destroy(&state);
        cleartty_terminal_destroy(&terminal);
    }

    void sync(int64_t distance) {
        cleartty_screen_scroll_view(&terminal.screen, distance);
        size_t copied = 0;
        if (cleartty_render_state_sync(&state, &terminal.screen, &copied) != CLEARTTY_OK)
            throw std::runtime_error("History snapshot failed");
        state.cursor_visible = false;
    }

    static std::shared_ptr<Page> fetch(Database& db, int64_t session, int64_t boundary,
                                       bool newer, bool previous, uint16_t cols, uint16_t rows,
                                       std::vector<std::string>& lines, size_t& total) {
        Statement find(db, previous ?
            "SELECT id,started FROM sessions WHERE ended IS NOT NULL AND "
            "(ended,id)<(COALESCE((SELECT ended FROM sessions WHERE id=?1),'9999'),?1) "
            "ORDER BY ended DESC,id DESC LIMIT 1" :
            "SELECT id,started FROM sessions WHERE id=?");
        find.bind(1, session);
        if (!find.next()) return {};
        auto page = std::make_shared<Page>();
        page->session = find.integer(0);
        page->started = find.text(1);
        Statement scan(db, newer ?
            "SELECT seq,text FROM lines WHERE session=? AND seq>? ORDER BY seq LIMIT ?" :
            "SELECT seq,text FROM lines WHERE session=? AND seq<? ORDER BY seq DESC LIMIT ?");
        scan.bind(1, page->session);
        scan.bind(2, boundary);
        scan.bind(3, rows);
        while (scan.next()) {
            auto text = scan.text(1);
            // Bound transcript scratch space even for very narrow windows.
            if (!lines.empty() && total + text.size() > 4096u * cols) break;
            total += text.size() + 1;
            const auto seq = scan.integer(0);
            if (lines.empty()) page->first = page->last = seq;
            else if (newer) page->last = seq;
            else page->first = seq;
            lines.push_back(std::move(text));
        }
        return lines.empty() ? nullptr : page;
    }

    static std::shared_ptr<Page> read(Database& db, int64_t session, int64_t boundary,
                                      bool newer, bool previous, uint16_t cols, uint16_t rows) {
        std::vector<std::string> lines;
        size_t total = 0;
        auto page = fetch(db, session, boundary, newer, previous, cols, rows, lines, total);
        if (!page) return {};
        // The bounded page is now independent of the database. Both statements
        // are finalized, so the worker can commit another session's output.
        if (coro_running() && coro_yield() != 0) throw std::runtime_error("Cannot yield history reader");
        if (!newer) std::reverse(lines.begin(), lines.end());
        std::string text;
        text.reserve(total);
        for (const auto& line : lines) {
            text += line;
            text += '\n';
        }
        auto allocator = cleartty_heap_allocator();
        if (cleartty_terminal_init_transcript(allocator, &page->terminal, rows, cols, 0,
                vstr_from_buf(text.data(), text.size()), cleartty_terminal_colors_defaults()) != CLEARTTY_OK ||
            cleartty_render_state_init(allocator, &page->state, rows, cols) != CLEARTTY_OK)
            throw std::runtime_error("History reflow failed");
        page->sync(newer ? INT64_MAX : rows);
        return page;
    }
};

void History::request(int64_t session, int64_t boundary, bool newer, bool previous) {
    if (!cols_ || !rows_ || loading_.valid() || unavailable_) return;
    if (!session) {
        std::lock_guard lock(mutex_);
        flush(false);
    }
    using Task = std::packaged_task<std::shared_ptr<Page>(Database&)>;
    const auto last = page_ ? page_->last : 0;
    auto task = std::make_shared<Task>(
        [stream = stream_, session, boundary, newer, previous, last, cols = cols_, rows = rows_](Database& db) {
            auto page = Page::read(db, session ? session : stream->id, boundary, newer, previous, cols, rows);
            // An overlapping read with no newer lines returns to in-memory scrollback.
            if (newer && page && page->last <= last) page.reset();
            return page;
        });
    keep_if_empty_ = previous;
    loading_ = task->get_future();
    if (!store().post([task](Database& db) { (*task)(db); }, 0, true)) {
        unavailable_ = true;
        leave();
    }
}

void History::previous() {
    request(page_ ? page_->session : INT64_MAX, INT64_MAX, false, true);
}

void History::leave() {
    loading_ = {};
    page_.reset();
    due_ = 0;
}

void History::scroll(int64_t distance) {
    if (!distance || loading_.valid()) return;
    if (!page_) {
        if (distance > 0) request(0, INT64_MAX, false, false);
        return;
    }
    auto& screen = page_->terminal.screen;
    const auto bottom = std::min(screen.history_count, page_->state.rows);
    // Overlap normal text pages so one arrow or wheel step moves by the
    // requested number of rows. Wrapped lines first scroll inside their page.
    const int64_t count = page_->last - page_->first + 1;
    const bool plain = count == screen.history_count && count == rows_;
    if (distance > 0 && screen.view_offset == screen.history_count) {
        if (page_->first == 1) return;
        const auto step = plain ? std::min({distance, count, page_->first - 1}) : count;
        request(page_->session, page_->last + 1 - step, false, false);
    } else if (distance < 0 && screen.view_offset <= bottom) {
        const auto step = plain ? -std::max(distance, -count) : count;
        request(page_->session, page_->first - 1 + step, true, false);
    } else {
        page_->sync(std::max(distance, int64_t(bottom) - screen.view_offset));
    }
}

const cleartty_render_state* History::frame(uint16_t cols, uint16_t rows, double now) {
    if (cols != cols_ || rows != rows_) {
        cols_ = cols;
        rows_ = rows;
        due_ = now + 0.100;
    }
    if (loading_.valid() && loading_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            auto next = loading_.get();
            if (next || !keep_if_empty_) page_ = std::move(next);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "ClearTTY history: %s\n", error.what());
            unavailable_ = true;
            leave();
        }
    }
    if (!page_) return nullptr;
    if ((page_->state.cols != cols || page_->state.rows != rows) && now >= due_)
        request(page_->session, page_->last + 1, false, false);
    return &page_->state;
}

std::string History::label() const {
    if (!page_) return loading_.valid() ? "Loading history..." : "";
    return "History #" + std::to_string(page_->session) + "  " + page_->started +
        " UTC    PgUp/PgDn    Ctrl+Shift+H older session    Esc live";
}

} // namespace cleartty
#endif
