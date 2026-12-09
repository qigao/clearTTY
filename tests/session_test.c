#include <cleartty/session.h>
#include <cleartty/terminal.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <core/tstr.h>
#include <string.h>
#include <stdlib.h>

typedef struct session_metadata_probe { size_t calls, fail_at, bytes; } session_metadata_probe;
static stl_status session_metadata_allocate(void *self, size_t bytes, void **out) {
    session_metadata_probe *probe = self; *out = NULL;
    if (++probe->calls == probe->fail_at) return STL_OUT_OF_MEMORY;
    *out = malloc(bytes); if (*out == NULL) return STL_OUT_OF_MEMORY;
    probe->bytes += bytes; return STL_OK;
}
static void session_metadata_deallocate(void *self, void *data, size_t bytes) {
    session_metadata_probe *probe = self;
    check_less_equal(bytes, probe->bytes); probe->bytes -= bytes; free(data);
}
typedef struct session_fixture session_fixture;
/* Fake native IO is private to this executable; Control never dereferences it. */
struct cleartty_termio { session_fixture *provider; tstr command; bool alive; };
struct session_fixture {
    stl_allocator capture_allocator;
    bool foreign_capture, malformed_capture;
    stl_allocator observed_allocator;
    allocation_probe *watched_memory;
    size_t close_bytes;
    cleartty_session *watched_owner;
    const char *expected_launch_directory;
    bool checked_launch_close;
    cleartty_count_budget *budget;
    cleartty_count_budget *worker_budget;
    uint64_t worker_count, close_worker_used;
    cleartty_status worker_status;
    unsigned worker_queries;
    cleartty_session_token observed_identity;
    unsigned hidden_creates, hidden_closes;
    cleartty_session **retire_on_create;
    uint64_t close_used;
    cleartty_termio resources[4];
    unsigned creates, resources_created, closes, polls;
    bool alive, partial, null_success;
    cleartty_status create_status, poll_status;
    uint32_t code;
    unsigned mode_reads, scrolls, inputs, pastes, titles, histories, dimensions, captures;
    unsigned sequence, scroll_order, input_order, accepted_inputs;
    int64_t last_scroll;
    cleartty_status mode_status, scroll_status, input_status, paste_status, title_status, history_status, dimensions_status, capture_status;
    cleartty_vt_input_modes modes;
    cleartty_history_info history;
    uint32_t rows, cols;
    const char *title, *archive;
    uint64_t generation;
    size_t capture_maximum;
    tstr last_input, last_paste;
    bool input_commits_error, partial_capture, null_capture;
    unsigned clipboard_services;
    cleartty_shell_directory directory;
    cleartty_status directory_status;
    unsigned directory_reads;
    cleartty_progress progress;
    cleartty_status progress_status;
    unsigned progress_reads;
    cleartty_notification notification;
    cleartty_status notification_status;
    unsigned notification_reads;
    cleartty_status clipboard_status;
    cleartty_clipboard_port clipboard_port;
    const cleartty_session_selection_backend_vtable *selection_vtable;
    unsigned selection_queries, begins, drags, ends, clears, gets, finds, copies;
    unsigned shell_actions;
    bool shell_output, shell_backwards, shell_changed;
    cleartty_status shell_status;
    unsigned browses;
    cleartty_status browse_status;
    cleartty_browse_request last_browse;
    cleartty_browse_state browse_state;
    cleartty_status selection_status, begin_status, drag_status, end_status, clear_status, get_status, find_status, copy_status;
    uint32_t begin_row, begin_col;
    cleartty_selection_unit begin_unit;
    cleartty_session_drag_request last_drag;
    cleartty_selection selected;
    cleartty_search_match match;
    bool dragging, cleared, last_regex, last_backwards, last_restart;
    const char *copy_text;
    tstr last_find_query;
    const cleartty_session_links_backend_vtable *links_vtable;
    const cleartty_session_ime_backend_vtable *ime_vtable;
    unsigned links_queries, ime_queries, link_copies, snapshots, current_checks, preedits, ime_cursors;
    cleartty_status links_status, ime_status, link_copy_status, snapshot_status, current_status, preedit_status, cursor_status;
    const char *uri;
    uint64_t link_generation;
    uint32_t link_row, link_col, ime_row, ime_col;
    bool current, partial_snapshot, null_snapshot, empty_snapshot, preedit_commits_error;
    cleartty_regex_snapshot *regex_output;
    uint64_t regex_namespace;
    cleartty_regex_target_state regex_state;
    cleartty_status regex_capture_status, regex_current_status;
    unsigned regex_captures, regex_checks;
    const uint32_t *regex_pattern;
    size_t regex_length;
    tstr last_preedit;
    uint8_t attributes[CLEARTTY_PREEDIT_MAX_UNITS];
    size_t preedit_units, preedit_caret;
};
static cleartty_status session_native_workers(void *self, uint64_t *out) {
    session_fixture *f = self; ++f->worker_queries; *out = f->worker_count; return f->worker_status;
}
static cleartty_status session_native_create(void *self, stl_allocator allocator, const cleartty_session_options *options, cleartty_termio **out) {
    session_fixture *f = self; check_true(f->alive); ++f->creates;
    f->observed_allocator = allocator;
    if (f->observed_identity.registry != NULL) {
        cleartty_session *borrow = NULL;
        check_equal(cleartty_session_registry_lookup(f->observed_identity.registry, f->observed_identity, &borrow), CLEARTTY_INVALID_STATE);
        check_null(borrow); check_equal(cleartty_session_registry_used(f->observed_identity.registry), (size_t)1u);
        ++f->hidden_creates;
    }
    if (f->retire_on_create != NULL && *f->retire_on_create != NULL) {
        cleartty_session *retiring = *f->retire_on_create; *f->retire_on_create = NULL;
        cleartty_session_destroy(retiring);
    }
    check_greater(f->selection_queries, 0u);
    check_greater(f->links_queries, 0u); check_greater(f->ime_queries, 0u);
    check_null(*out);
    if (f->null_success || (f->create_status != CLEARTTY_OK && !f->partial)) return f->create_status;
    check_less(f->resources_created, 4u);
    cleartty_termio *io = &f->resources[f->resources_created++];
    *io = (cleartty_termio){.provider = f, .command = tstr_from_v(options->command_line), .alive = true};
    check_not_null(io->command); *out = io;
    return f->create_status;
}
static void session_native_close(void *self, cleartty_termio *io) {
    session_fixture *f = self;
    if (f->watched_memory != NULL) f->close_bytes = f->watched_memory->used;
    if (f->watched_owner != NULL) {
        vstr directory;
        check_equal(cleartty_session_launch_directory(f->watched_owner,&directory),CLEARTTY_OK);
        check_true(vstr_eq(directory,vstr_from_cstr(f->expected_launch_directory)));
        f->checked_launch_close = true;
    }
    check_true(f->alive); check_true(io->provider == f); check_true(io->alive);
    if (f->observed_identity.registry != NULL) {
        cleartty_session *borrow = NULL;
        check_equal(cleartty_session_registry_lookup(f->observed_identity.registry, f->observed_identity, &borrow), CLEARTTY_INVALID_STATE);
        check_null(borrow); check_equal(cleartty_session_registry_used(f->observed_identity.registry), (size_t)1u);
        ++f->hidden_closes;
    }
    f->close_used = f->budget->used; check_greater(f->close_used, UINT64_C(0));
    f->close_worker_used = f->worker_budget->used;
    io->alive = false; tstr_free(io->command); io->command = NULL; ++f->closes;
}
static cleartty_status session_native_poll(void *self, cleartty_termio *io, uint32_t *out_code) {
    session_fixture *f = self;
    check_true(f->alive); check_true(io->provider == f); check_true(io->alive);
    ++f->polls; *out_code = f->code; /* Deliberately writes even on failure. */
    return f->poll_status;
}
static session_fixture *session_native_live(void *self, cleartty_termio *io) {
    session_fixture *f = self;
    check_true(f->alive); check_true(io->provider == f); check_true(io->alive); return f;
}
static cleartty_status session_native_modes(void *self, cleartty_termio *io, cleartty_vt_input_modes *out) {
    session_fixture *f = session_native_live(self, io); ++f->mode_reads;
    *out = f->modes; return f->mode_status; /* Writes even on error. */
}
static cleartty_status session_native_scroll(void *self, cleartty_termio *io, int64_t rows) {
    session_fixture *f = session_native_live(self, io); ++f->scrolls;
    f->scroll_order = ++f->sequence; f->last_scroll = rows; return f->scroll_status;
}
static cleartty_status session_native_input(void *self, cleartty_termio *io, vstr bytes) {
    session_fixture *f = session_native_live(self, io); ++f->inputs;
    f->input_order = ++f->sequence;
    if (f->input_status == CLEARTTY_OK || f->input_commits_error) {
        tstr text = tstr_from_v(bytes); check_not_null(text);
        tstr_free(f->last_input); f->last_input = text; ++f->accepted_inputs;
    }
    return f->input_status;
}
static cleartty_status session_native_paste(void *self, cleartty_termio *io, vstr bytes) {
    session_fixture *f = session_native_live(self, io); ++f->pastes;
    if (f->paste_status == CLEARTTY_OK) {
        tstr text = tstr_from_v(bytes); check_not_null(text);
        tstr_free(f->last_paste); f->last_paste = text;
    }
    return f->paste_status;
}
static cleartty_status session_native_title(void *self, cleartty_termio *io, cleartty_session_title_buffer *buffer) {
    session_fixture *f = session_native_live(self, io); ++f->titles;
    buffer->length = strlen(f->title); buffer->generation = f->generation;
    if (f->title_status != CLEARTTY_OK) return f->title_status;
    if (buffer->capacity <= buffer->length) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(buffer->data, f->title, buffer->length+1u); return CLEARTTY_OK;
}
static cleartty_status session_native_history(void *self, cleartty_termio *io, cleartty_history_info *out) {
    session_fixture *f = session_native_live(self, io); ++f->histories;
    *out = f->history; return f->history_status;
}
static cleartty_status session_native_dimensions(void *self, cleartty_termio *io, uint32_t *out_rows, uint32_t *out_cols) {
    session_fixture *f = session_native_live(self, io); ++f->dimensions;
    *out_rows = f->rows; *out_cols = f->cols; return f->dimensions_status;
}
static cleartty_status session_native_capture(void *self,cleartty_termio *io,stl_allocator allocator,size_t maximum,cleartty_owned_bytes *out) {
    session_fixture *f = session_native_live(self, io); ++f->captures;
    check_null(out->bytes.data); f->capture_maximum = maximum;
    if (f->foreign_capture) allocator=f->capture_allocator;
    if (f->malformed_capture) { *out=(cleartty_owned_bytes){.bytes={.len=1u},.allocator=allocator}; return CLEARTTY_OK; }
    if (!f->null_capture && (f->capture_status == CLEARTTY_OK || f->partial_capture)) {
        cleartty_status status=cleartty_owned_bytes_copy(allocator,vstr_from_cstr(f->archive),CLEARTTY_TRANSCRIPT_MAX_BYTES,out);
        if (status!=CLEARTTY_OK) return status;
    }
    return f->capture_status;
}
static cleartty_status session_selection_begin(void *self, cleartty_termio *io, uint32_t row, uint32_t col, cleartty_selection_unit unit) {
    session_fixture *f = session_native_live(self, io); ++f->begins;
    f->begin_row = row; f->begin_col = col; f->begin_unit = unit; return f->begin_status;
}
static cleartty_status session_selection_drag(void *self, cleartty_termio *io, const cleartty_session_drag_request *request, bool *out) {
    session_fixture *f = session_native_live(self, io); ++f->drags;
    f->last_drag = *request; *out = f->dragging; return f->drag_status;
}
static cleartty_status session_selection_end(void *self, cleartty_termio *io) {
    session_fixture *f = session_native_live(self, io); ++f->ends; return f->end_status;
}
static cleartty_status session_selection_clear(void *self, cleartty_termio *io, bool *out) {
    session_fixture *f = session_native_live(self, io); ++f->clears; *out = f->cleared; return f->clear_status;
}
static cleartty_status session_selection_get(void *self, cleartty_termio *io, cleartty_selection *out) {
    session_fixture *f = session_native_live(self, io); ++f->gets; *out = f->selected; return f->get_status;
}
static cleartty_status session_selection_find(void *self, cleartty_termio *io, const cleartty_session_search_request *request, cleartty_search_match *out) {
    session_fixture *f = session_native_live(self, io); ++f->finds;
    f->last_regex = request->regex; f->last_backwards = request->backwards; f->last_restart = request->restart;
    tstr query = tstr_from_v(request->text); check_not_null(query);
    tstr_free(f->last_find_query); f->last_find_query = query;
    *out = f->match; return f->find_status;
}
static cleartty_status session_selection_copy(void *self, cleartty_termio *io, char *destination, size_t capacity, size_t *out_length) {
    session_fixture *f = session_native_live(self, io); ++f->copies; *out_length = strlen(f->copy_text);
    if (f->copy_status != CLEARTTY_OK) return f->copy_status;
    if (capacity <= *out_length) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(destination, f->copy_text, *out_length+1u); return CLEARTTY_OK;
}
static cleartty_status session_selection_shell(void *self, cleartty_termio *io, bool output, bool backwards, bool *out) {
    session_fixture *f = session_native_live(self,io); ++f->shell_actions;
    f->shell_output = output; f->shell_backwards = backwards; *out = f->shell_changed; return f->shell_status;
}
static cleartty_status session_selection_browse(void *self, cleartty_termio *io, const cleartty_browse_request *request, cleartty_browse_state *out) {
    session_fixture *f = session_native_live(self,io); ++f->browses;
    f->last_browse = *request; *out = f->browse_state; return f->browse_status;
}
CMETA_LOCAL const cleartty_session_selection_backend_vtable fixture_selection_vtable = {
    .implementation = "fixture_selection", .capabilities = 0u,
    .begin = session_selection_begin, .drag = session_selection_drag, .end = session_selection_end,
    .clear = session_selection_clear, .get = session_selection_get, .find = session_selection_find,
    .copy = session_selection_copy, .shell = session_selection_shell, .browse = session_selection_browse};
static cleartty_status session_native_selection(void *self, cleartty_session_selection_backend *out) {
    session_fixture *f = self; check_true(f->alive); ++f->selection_queries;
    *out = cleartty_session_selection_backend_bind(f, f->selection_vtable); return f->selection_status;
}
static cleartty_status session_link_copy(void *self, cleartty_termio *io, cleartty_session_link_buffer *buffer) {
    session_fixture *f = session_native_live(self, io); ++f->link_copies;
    f->link_row = buffer->row; f->link_col = buffer->col;
    buffer->length = strlen(f->uri); buffer->generation = f->link_generation;
    if (f->link_copy_status != CLEARTTY_OK) return f->link_copy_status;
    if (buffer->capacity <= buffer->length) return CLEARTTY_CAPACITY_EXCEEDED;
    memcpy(buffer->data, f->uri, buffer->length+1u); return CLEARTTY_OK;
}
static cleartty_status session_link_snapshot(void *self, cleartty_termio *io, cleartty_link_snapshot **out) {
    session_fixture *f = session_native_live(self, io); ++f->snapshots; check_null(*out);
    if (!f->null_snapshot && (f->snapshot_status == CLEARTTY_OK || f->partial_snapshot)) {
        const cleartty_link_target target={vstr_from_cstr(f->uri),2u,3u};
        check_equal(cleartty_link_snapshot_create(cleartty_heap_allocator(),&target,f->empty_snapshot?0u:1u,f->link_generation,out),CLEARTTY_OK);
    }
    return f->snapshot_status;
}
static cleartty_status session_link_current(void *self, cleartty_termio *io, const cleartty_link_snapshot *snapshot, size_t index, bool *out) {
    session_fixture *f = session_native_live(self, io); ++f->current_checks;
    check_less(index, snapshot->count); *out = f->current; return f->current_status;
}
static cleartty_status session_regex_capture(void *self, cleartty_termio *io, cleartty_regex_capture_request *request) {
    session_fixture *f = session_native_live(self,io); ++f->regex_captures;
    check_null(request->snapshot); check_equal(request->namespace_id,UINT64_C(0));
    f->regex_pattern = request->pattern; f->regex_length = request->length;
    request->snapshot = f->regex_output; f->regex_output = NULL; request->namespace_id = f->regex_namespace;
    return f->regex_capture_status;
}
static cleartty_status session_regex_current(void *self, cleartty_termio *io, cleartty_regex_current_request *request) {
    session_fixture *f = session_native_live(self,io); ++f->regex_checks;
    check_equal(request->namespace_id,f->regex_namespace);
    check_less(request->index,cleartty_regex_snapshot_count(request->snapshot));
    request->state = f->regex_state; return f->regex_current_status;
}
CMETA_LOCAL const cleartty_session_links_backend_vtable fixture_links_vtable = {
    .implementation = "fixture_links", .capabilities = 0u,
    .copy = session_link_copy, .snapshot = session_link_snapshot, .current = session_link_current,
    .regex_capture = session_regex_capture, .regex_current = session_regex_current};
static cleartty_status session_native_links(void *self, cleartty_session_links_backend *out) {
    session_fixture *f = self; check_true(f->alive); ++f->links_queries;
    *out = cleartty_session_links_backend_bind(f, f->links_vtable); return f->links_status;
}
static cleartty_status session_ime_preedit(void *self, cleartty_termio *io, const cleartty_session_preedit_request *request) {
    session_fixture *f = session_native_live(self, io); ++f->preedits;
    if (f->preedit_status == CLEARTTY_OK || f->preedit_commits_error) {
        tstr text = tstr_new_len(request->text.data, request->text.len); check_not_null(text);
        tstr_free(f->last_preedit); f->last_preedit = text;
        f->preedit_units = request->units; f->preedit_caret = request->caret;
        if (request->units != 0u) memcpy(f->attributes, request->attributes, request->units);
    }
    return f->preedit_status;
}
static cleartty_status session_ime_cursor(void *self, cleartty_termio *io, uint32_t *out_row, uint32_t *out_col) {
    session_fixture *f = session_native_live(self, io); ++f->ime_cursors;
    *out_row = f->ime_row; *out_col = f->ime_col; return f->cursor_status;
}
CMETA_LOCAL const cleartty_session_ime_backend_vtable fixture_ime_vtable = {
    .implementation = "fixture_ime", .capabilities = 0u,
    .preedit = session_ime_preedit, .cursor = session_ime_cursor};
static cleartty_status session_native_ime(void *self, cleartty_session_ime_backend *out) {
    session_fixture *f = self; check_true(f->alive); ++f->ime_queries;
    *out = cleartty_session_ime_backend_bind(f, f->ime_vtable); return f->ime_status;
}
static cleartty_status session_native_clipboard(void *self, cleartty_termio *io, const cleartty_clipboard_port *port) {
    session_fixture *f = self; check_true(f->alive); check_true(io->provider == f);
    ++f->clipboard_services; f->clipboard_port = *port; return f->clipboard_status;
}
static cleartty_status session_native_directory(void *self, cleartty_termio *io, cleartty_shell_directory *out) {
    session_fixture *f = session_native_live(self,io); ++f->directory_reads;
    *out = f->directory; return f->directory_status;
}
static cleartty_status session_native_progress(void *self, cleartty_termio *io, cleartty_progress *out) {
    session_fixture *f = session_native_live(self,io); ++f->progress_reads;
    *out = f->progress; return f->progress_status;
}
static cleartty_status session_native_notification(void *self,cleartty_termio *io,cleartty_notification *out) {
    session_fixture *f=session_native_live(self,io); ++f->notification_reads;
    *out=f->notification; return f->notification_status;
}
static cleartty_status session_clipboard_read(void *self,stl_allocator allocator,size_t maximum,cleartty_owned_bytes *out) {
    (void)self; (void)allocator; (void)maximum; (void)out; return CLEARTTY_DEPENDENCY_ERROR;
}
static cleartty_status session_clipboard_write(void *self, vstr text) {
    (void)self; (void)text; return CLEARTTY_DEPENDENCY_ERROR;
}
CMETA_IMPLEMENTS(cleartty_clipboard_port,session_clipboard,0u,.read=session_clipboard_read,.write=session_clipboard_write);
CMETA_IMPLEMENTS(cleartty_session_backend, fixture_backend, 0u, .runtime_threads = session_native_workers, .create = session_native_create,
    .directory = session_native_directory,
    .progress = session_native_progress,
    .notification = session_native_notification,
    .close = session_native_close, .poll_exit = session_native_poll,
    .input_modes = session_native_modes, .scroll_view = session_native_scroll,
    .enqueue_input = session_native_input, .enqueue_paste = session_native_paste,
    .copy_title = session_native_title, .history_info = session_native_history,
    .service_clipboard = session_native_clipboard,
    .dimensions = session_native_dimensions, .copy_transcript = session_native_capture,
    .selection = session_native_selection, .links = session_native_links, .ime = session_native_ime);

suite("portable Session resource ownership") {
    static session_fixture first, second;
    static cleartty_session *owner, *other;
    static cleartty_count_budget budget;
    static cleartty_count_budget worker_budget;
    static cleartty_count_reservation worker_group;
    static cleartty_session_registry *registry;
    static session_metadata_probe metadata;
    static allocation_probe selected_memory,capture_foreign;
    static cleartty_count_reservation reservation, extra;
    static cleartty_session_options options;
    static cleartty_session_backend backend;
    static tstr command;
    static cleartty_owned_bytes transcript;
    static cleartty_owned_bytes query;
    static allocation_probe query_memory;
    static cleartty_session_find_state search;
    static cleartty_session_link_list links;
    static cleartty_session_regex_list regex_list;
    static cleartty_regex_opening regex_opening;
    static cleartty_terminal regex_terminal;
    static cleartty_link_uri pending, opening;
    before_each() {
        query_memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        check_equal(cleartty_count_budget_init(&budget, 4u), CLEARTTY_OK);
        check_equal(cleartty_count_budget_init(&worker_budget, 8u), CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&worker_budget, 8u, &worker_group), CLEARTTY_OK);
        metadata = (session_metadata_probe){0};
        selected_memory = (allocation_probe){.limit = SIZE_MAX, .failure = STL_OUT_OF_MEMORY};
        capture_foreign = (allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        stl_allocator allocator = {&metadata, session_metadata_allocate, session_metadata_deallocate};
        check_equal(cleartty_session_registry_create(&budget, &allocator, &registry), CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&budget, 4u, &reservation), CLEARTTY_OK);
        first = (session_fixture){.budget = &budget, .worker_budget = &worker_budget, .worker_count = 2u,
            .alive = true, .code = 17u, .title = "shell title", .generation = 7u,
            .archive = "history\n", .rows = 24u, .cols = 80u, .history = {10u, 1000u, 5u},
            .selection_vtable = &fixture_selection_vtable, .dragging = true, .cleared = true,
            .selected = {.first_row = 1u, .first_col = 2u, .last_row = 3u, .last_col = 4u, .active = true},
            .match = {.row = 2u, .first_col = 1u, .last_col = 3u, .last_row = 2u, .found = true},
            .copy_text = "selected\r\n", .links_vtable = &fixture_links_vtable, .ime_vtable = &fixture_ime_vtable,
            .uri = "https://one.test/path", .link_generation = 8u, .current = true, .ime_row = 2u, .ime_col = 4u};
        first.notification_status=CLEARTTY_TIMEOUT;
        second = first;
        command = tstr_dup("child shell"); check_not_null(command);
        options = (cleartty_session_options){.cols = 80u, .rows = 24u, .command_line = tstr_to_v(command),
            .cell_width = 8u, .cell_height = 16u, .history_rows = 1000u,
            .cursor_style = CLEARTTY_CURSOR_DEFAULT_STYLE, .colors = cleartty_terminal_colors_defaults()};
        backend = fixture_backend_as_cleartty_session_backend(&first);
    }
    after_each() {
        cleartty_session_regex_reset(&regex_list); cleartty_regex_opening_reset(&regex_opening);
        cleartty_regex_snapshot_destroy(first.regex_output); cleartty_regex_snapshot_destroy(second.regex_output);
        cleartty_terminal_destroy(&regex_terminal);
        cleartty_session_links_reset(&links); cleartty_link_uri_destroy(&pending); cleartty_link_uri_destroy(&opening);
        cleartty_session_destroy(owner); owner = NULL; cleartty_session_destroy(other); other = NULL;
        cleartty_owned_bytes_destroy(&transcript);
        check_equal(selected_memory.used, (size_t)0u); check_equal(selected_memory.live, (size_t)0u);
        check_equal(capture_foreign.used,(size_t)0u); check_equal(capture_foreign.live,(size_t)0u);
        cleartty_count_reservation_cancel(&worker_group);
        check_equal(worker_budget.used, UINT64_C(0)); cleartty_count_budget_destroy(&worker_budget);
        check_equal(cleartty_session_registry_used(registry), (size_t)0u);
        cleartty_session_registry_destroy(registry); registry = NULL; check_equal(metadata.bytes, (size_t)0u);
        cleartty_count_reservation_cancel(&reservation); cleartty_count_reservation_cancel(&extra);
        check_equal(budget.used, UINT64_C(0)); cleartty_count_budget_destroy(&budget);
        for (unsigned i = 0u; i < first.resources_created; ++i) {
            check_false(first.resources[i].alive); tstr_free(first.resources[i].command);
        }
        for (unsigned i = 0u; i < second.resources_created; ++i) {
            check_false(second.resources[i].alive); tstr_free(second.resources[i].command);
        }
        check_equal(first.closes, first.resources_created); check_equal(second.closes, second.resources_created);
        tstr_free(first.last_input); tstr_free(first.last_paste); tstr_free(second.last_input); tstr_free(second.last_paste);
        tstr_free(first.last_find_query); tstr_free(second.last_find_query);
        tstr_free(first.last_preedit); tstr_free(second.last_preedit);
        cleartty_owned_bytes_destroy(&query); cleartty_session_find_reset(&search);
        check_equal(query_memory.used,(size_t)0u); check_equal(query_memory.live,(size_t)0u);
        tstr_free(command); command = NULL;
    }
    it("queries the originating provider and rejects malformed or failed progress snapshots atomically") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner),CLEARTTY_OK);
        cleartty_progress value = {.state=CLEARTTY_PROGRESS_PAUSED,.percent=61u};
        first.progress = (cleartty_progress){.state=CLEARTTY_PROGRESS_NORMAL,.percent=23u};
        check_equal(cleartty_session_progress(owner,&value),CLEARTTY_OK); check_equal(value.state,CLEARTTY_PROGRESS_NORMAL); check_equal(value.percent,23u);
        check_equal(first.progress_reads,1u); check_equal(second.progress_reads,0u);
        first.progress_status = CLEARTTY_DEPENDENCY_ERROR; first.progress.percent = 99u;
        check_equal(cleartty_session_progress(owner,&value),CLEARTTY_DEPENDENCY_ERROR); check_equal(value.percent,23u);
        first.progress_status = CLEARTTY_OK; first.progress.percent = 101u;
        check_equal(cleartty_session_progress(owner,&value),CLEARTTY_INVALID_DATA); check_equal(value.percent,23u);
        first.progress = (cleartty_progress){.state=CLEARTTY_PROGRESS_HIDDEN,.percent=1u};
        check_equal(cleartty_session_progress(owner,&value),CLEARTTY_INVALID_DATA); check_equal(value.state,CLEARTTY_PROGRESS_NORMAL);
        check_equal(cleartty_session_progress(NULL,&value),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_progress(owner,NULL),CLEARTTY_INVALID_ARGUMENT);
    }
    it("takes notification values from the originating backend and preserves output on every refusal") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        cleartty_notification value,before;
        memset(&value,0x2a,sizeof(value)); before=value;
        check_equal(cleartty_session_notification(owner,&value),CLEARTTY_TIMEOUT); check_equal(memcmp(&value,&before,sizeof(value)),0);
        check_equal(cleartty_notification_decode(vstr_from_cstr("9;accepted"),&first.notification),CLEARTTY_OK); first.notification_status=CLEARTTY_OK;
        check_equal(cleartty_session_notification(owner,&value),CLEARTTY_OK); check_equal(value.body,"accepted"); before=value;
        first.notification_status=CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_notification(owner,&value),CLEARTTY_IO_ERROR); check_equal(memcmp(&value,&before,sizeof(value)),0);
        first.notification_status=CLEARTTY_OK; first.notification.body_length=0u;
        check_equal(cleartty_session_notification(owner,&value),CLEARTTY_INVALID_DATA); check_equal(memcmp(&value,&before,sizeof(value)),0);
        check_equal(first.notification_reads,4u); check_equal(second.notification_reads,0u);
    }
    it("rejects an absent allocator before owner construction and backend entry") {
        stl_allocator invalid = {0};
        check_equal(cleartty_session_create(invalid, registry, &reservation, &worker_group,
            backend, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        check_null(owner); check_equal(first.creates, 0u); check_equal(reservation.remaining, UINT64_C(4));
        check_equal(cleartty_session_registry_used(registry), (size_t)0u);
    }
    for (unsigned capacity = 0u; capacity < 2u; ++capacity) {
    it("propagates selected owner allocation failure without consuming admission capacity=%u", capacity) {
        selected_memory.fail_at = 1u; selected_memory.failure = capacity != 0u ? STL_CAPACITY_EXCEEDED : STL_OUT_OF_MEMORY;
        check_equal(cleartty_session_create(allocation_probe_allocator(&selected_memory), registry, &reservation,
            &worker_group, backend, &options, &owner), capacity != 0u ? CLEARTTY_CAPACITY_EXCEEDED : CLEARTTY_OUT_OF_MEMORY);
        check_equal(selected_memory.calls, (size_t)1u); check_equal(selected_memory.used, (size_t)0u);
        check_null(owner); check_equal(first.creates, 0u); check_equal(reservation.remaining, UINT64_C(4));
        check_equal(worker_group.remaining, UINT64_C(8)); check_equal(cleartty_session_registry_used(registry), (size_t)0u);
    }
    }
    it("owns a launch-directory copy through source mutation transfer and synchronous close") {
        char initial[] = "C:/work \xe4\xb8\xad";
        options.directory = vstr_from_cstr(initial);
        check_equal(cleartty_session_create(allocation_probe_allocator(&selected_memory),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        vstr directory;
        check_equal(cleartty_session_launch_directory(owner,&directory),CLEARTTY_OK);
        check_true(directory.data != initial); check_true(vstr_eq(directory,options.directory));
        memset(initial,'x',sizeof(initial)-1u); options.directory = (vstr){0};
        check_equal(cleartty_shell_directory_parse(vstr_from_cstr("file:///C:/elsewhere"),&first.directory),CLEARTTY_OK);
        other = owner; owner = NULL;
        check_equal(cleartty_session_launch_directory(other,&directory),CLEARTTY_OK);
        check_true(vstr_eq(directory,vstr_from_cstr("C:/work \xe4\xb8\xad")));
        first.watched_owner = other; first.expected_launch_directory = "C:/work \xe4\xb8\xad";
        cleartty_session_destroy(other); other = NULL; check_true(first.checked_launch_close);
        first.watched_owner = NULL;
        check_equal(selected_memory.used,(size_t)0u); check_equal(selected_memory.live,(size_t)0u);
        directory = vstr_from_cstr("sentinel"); vstr original = directory;
        check_equal(cleartty_session_launch_directory(NULL,&directory),CLEARTTY_INVALID_ARGUMENT);
        check_true(directory.data == original.data && directory.len == original.len);
    }
    it("admits the exact selected directory-copy extent and rejects one byte less before child creation") {
        options.directory = vstr_from_cstr("C:/fixed/launch");
        check_equal(cleartty_session_create(allocation_probe_allocator(&selected_memory),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        size_t extent = selected_memory.used;
        cleartty_session_destroy(owner); owner = NULL;
        selected_memory.limit = extent-1u;
        uint64_t sessions = reservation.remaining, workers = worker_group.remaining;
        check_equal(cleartty_session_create(allocation_probe_allocator(&selected_memory),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(owner); check_equal(first.creates,1u); check_equal(reservation.remaining,sessions); check_equal(worker_group.remaining,workers);
        selected_memory.limit = extent;
        check_equal(cleartty_session_create(allocation_probe_allocator(&selected_memory),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        check_equal(selected_memory.used,extent);
        check_equal(cleartty_session_launch_directory(owner,NULL),CLEARTTY_INVALID_ARGUMENT);
    }
    it("rejects oversized directory views before provider queries or copying") {
        options.directory = vstr_from_buf("x",(size_t)CLEARTTY_SESSION_MAX_DIRECTORY_BYTES+1u);
        check_equal(cleartty_session_create(allocation_probe_allocator(&selected_memory),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(owner); check_equal(first.worker_queries,0u); check_equal(selected_memory.calls,(size_t)0u);
        check_equal(reservation.remaining,UINT64_C(4)); check_equal(worker_group.remaining,UINT64_C(8));
    }
    it("passes the copied allocator to the backend and holds metadata through synchronous close") {
        stl_allocator selected = allocation_probe_allocator(&selected_memory); first.watched_memory = &selected_memory;
        check_equal(cleartty_session_create(selected, registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_true(first.observed_allocator.context == selected.context);
        check_true(first.observed_allocator.allocate == selected.allocate);
        check_true(first.observed_allocator.deallocate == selected.deallocate);
        selected = (stl_allocator){0}; check_greater(selected_memory.used, (size_t)0u);
        cleartty_session_destroy(owner); owner = NULL;
        check_greater(first.close_bytes, (size_t)0u); check_equal(first.closes, 1u);
        check_equal(selected_memory.used, (size_t)0u); check_equal(selected_memory.live, (size_t)0u);
    }
    it("releases selected metadata after closing a partial backend and its worker ownership") {
        first.create_status = CLEARTTY_IO_ERROR; first.partial = true; first.watched_memory = &selected_memory;
        check_equal(cleartty_session_create(allocation_probe_allocator(&selected_memory), registry, &reservation,
            &worker_group, backend, &options, &owner), CLEARTTY_IO_ERROR);
        check_null(owner); check_equal(first.closes, 1u); check_greater(first.close_bytes, (size_t)0u);
        check_equal(selected_memory.used, (size_t)0u); check_equal(selected_memory.live, (size_t)0u);
        check_equal(worker_budget.used, worker_group.remaining); check_equal(budget.used, reservation.remaining);
        check_equal(cleartty_session_registry_used(registry), (size_t)0u);
    }
    it("releases the selected owner when registry storage rejects before backend creation") {
        metadata.fail_at = metadata.calls+1u;
        check_equal(cleartty_session_create(allocation_probe_allocator(&selected_memory), registry, &reservation,
            &worker_group, backend, &options, &owner), CLEARTTY_OUT_OF_MEMORY);
        check_equal(selected_memory.used, (size_t)0u); check_null(owner); check_equal(first.creates, 0u);
        check_equal(reservation.remaining, UINT64_C(4)); check_equal(worker_group.remaining, UINT64_C(8));
    }
    it("keeps all declared worker units charged through synchronous close then releases them") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_equal(worker_group.remaining, UINT64_C(6));
        cleartty_count_reservation_cancel(&worker_group); check_equal(worker_budget.used, UINT64_C(2));
        cleartty_session_destroy(owner); owner = NULL;
        check_equal(first.close_worker_used, UINT64_C(2)); check_equal(worker_budget.used, UINT64_C(0));
    }
    it("rejects missing or failed demand capabilities before child construction") {
        cleartty_session_backend_vtable missing = fixture_backend_vtable; missing.runtime_threads = NULL;
        cleartty_session_backend incomplete = cleartty_session_backend_bind(&first, &missing);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        first.worker_status = CLEARTTY_IO_ERROR; first.worker_count = UINT64_MAX;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_IO_ERROR);
        check_equal(first.creates, 0u); check_null(owner); check_equal(worker_group.remaining, UINT64_C(8));
        check_equal(reservation.remaining, UINT64_C(4)); check_equal(cleartty_session_registry_used(registry), (size_t)0u);
    }
    it("rejects insufficient or wrong-kind thread groups without consuming Session units") {
        cleartty_count_reservation_cancel(&worker_group);
        check_equal(cleartty_count_budget_reserve(&worker_budget, 1u, &worker_group), CLEARTTY_OK);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &reservation, backend, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, NULL, backend, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        check_equal(worker_group.remaining, UINT64_C(1)); check_equal(reservation.remaining, UINT64_C(4));
        check_equal(first.creates, 0u); check_equal(first.selection_queries, 0u); check_null(owner);
    }
    it("admits an explicitly declared zero-worker backend without a fabricated worker charge") {
        cleartty_count_reservation_cancel(&worker_group); first.worker_count = 0u;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_equal(worker_budget.used, UINT64_C(0)); check_null(worker_group.budget);
        cleartty_session_destroy(owner); owner = NULL; check_equal(first.close_worker_used, UINT64_C(0));
    }
    it("publishes only complete owners and hides lookup before synchronous backend close") {
        first.observed_identity = (cleartty_session_token){1u, registry};
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        cleartty_session_token token = cleartty_session_identity(owner);
        check_equal(token.id, UINT64_C(1)); check_true(token.registry == registry);
        cleartty_session *borrow = NULL;
        check_equal(cleartty_session_registry_lookup(registry, token, &borrow), CLEARTTY_OK); check_true(borrow == owner);
        other = owner; owner = NULL;
        check_equal(cleartty_session_identity(other).id, token.id);
        check_equal(cleartty_session_registry_lookup(registry, token, &borrow), CLEARTTY_OK); check_true(borrow == other);
        cleartty_session_destroy(other); other = NULL;
        check_equal(first.hidden_creates, 1u); check_equal(first.hidden_closes, 1u);
        borrow = NULL;
        check_equal(cleartty_session_registry_lookup(registry, token, &borrow), CLEARTTY_INVALID_STATE); check_null(borrow);
        check_equal(cleartty_session_registry_used(registry), (size_t)0u);
        first.observed_identity = (cleartty_session_token){0};
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_greater(cleartty_session_identity(owner).id, token.id);
        check_equal(cleartty_session_registry_lookup(registry, token, &borrow), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_session_identity(NULL).id, UINT64_C(0));
    }
    it("reacquires the pending ID after a backend callback closes an earlier indexed owner") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        cleartty_session_token retired = cleartty_session_identity(owner);
        first.retire_on_create = &owner;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &other), CLEARTTY_OK);
        check_null(owner); check_not_null(other); check_equal(first.closes, 1u);
        check_equal(cleartty_session_registry_used(registry), (size_t)1u);
        cleartty_session *resolved = NULL;
        check_equal(cleartty_session_registry_lookup(registry, retired, &resolved), CLEARTTY_INVALID_STATE); check_null(resolved);
        check_equal(cleartty_session_registry_lookup(registry, cleartty_session_identity(other), &resolved), CLEARTTY_OK);
        check_true(resolved == other);
    }
    it("rejects a registry from another Session budget before facet or child callbacks") {
        cleartty_count_budget foreign_budget = {0}; cleartty_count_reservation foreign = {0};
        check_equal(cleartty_count_budget_init(&foreign_budget, 1u), CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&foreign_budget, 1u, &foreign), CLEARTTY_OK);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), NULL, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &foreign, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        check_null(owner); check_equal(first.creates, 0u); check_equal(first.selection_queries, 0u);
        check_equal(foreign.remaining, UINT64_C(1)); check_equal(reservation.remaining, UINT64_C(4));
        cleartty_count_reservation_cancel(&foreign); cleartty_count_budget_destroy(&foreign_budget);
    }
    it("rejects metadata allocation before taking a unit or creating a backend child") {
        metadata.fail_at = metadata.calls+1u;
        size_t bytes = metadata.bytes;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OUT_OF_MEMORY);
        check_null(owner); check_equal(first.creates, 0u); check_equal(first.closes, 0u);
        check_equal(reservation.remaining, UINT64_C(4)); check_equal(budget.used, UINT64_C(4));
        check_equal(cleartty_session_registry_used(registry), (size_t)0u); check_equal(metadata.bytes, bytes);
    }
    it("removes pending identity on partial backend failure without recycling its ID") {
        first.observed_identity = (cleartty_session_token){1u, registry}; first.partial = true; first.create_status = CLEARTTY_TIMEOUT;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_TIMEOUT);
        check_null(owner); check_equal(first.hidden_creates, 1u); check_equal(first.hidden_closes, 1u);
        check_equal(cleartty_session_registry_used(registry), (size_t)0u);
        first.observed_identity = (cleartty_session_token){0}; first.create_status = CLEARTTY_OK;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_equal(cleartty_session_identity(owner).id, UINT64_C(2));
    }
    it("rejects a zero limit and duplicate initialization without changing the owner") {
        cleartty_session_registry_destroy(registry); registry = NULL;
        cleartty_count_reservation_cancel(&reservation); cleartty_count_budget_destroy(&budget);
        check_equal(cleartty_count_budget_init(&budget, 0u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(budget.limit, UINT64_C(0)); check_equal(budget.used, UINT64_C(0));
        check_equal(cleartty_count_budget_init(&budget, 1u), CLEARTTY_OK);
        check_equal(cleartty_count_budget_init(&budget, 2u), CLEARTTY_INVALID_STATE);
        check_equal(budget.limit, UINT64_C(1));
        stl_allocator allocator = {&metadata, session_metadata_allocate, session_metadata_deallocate};
        check_equal(cleartty_session_registry_create(&budget, &allocator, &registry), CLEARTTY_OK);
    }
    it("admits the full uint64 domain and rejects one more without wrapping counters") {
        cleartty_session_registry_destroy(registry); registry = NULL;
        cleartty_count_reservation_cancel(&reservation); cleartty_count_budget_destroy(&budget);
        check_equal(cleartty_count_budget_init(&budget, UINT64_MAX), CLEARTTY_OK);
        stl_allocator allocator = {&metadata, session_metadata_allocate, session_metadata_deallocate};
        check_equal(cleartty_session_registry_create(&budget, &allocator, &registry), CLEARTTY_OK);
        check_equal(cleartty_count_budget_reserve(&budget, UINT64_MAX, &reservation), CLEARTTY_OK);
        check_equal(budget.used, UINT64_MAX); check_equal(cleartty_count_budget_available(&budget), UINT64_C(0));
        check_equal(cleartty_count_budget_reserve(&budget, 1u, &extra), CLEARTTY_CAPACITY_EXCEEDED);
        check_null(extra.budget); check_equal(extra.remaining, UINT64_C(0)); check_equal(budget.used, UINT64_MAX);
        cleartty_count_reservation_cancel(&reservation);
        check_equal(cleartty_count_budget_available(&budget), UINT64_MAX);
        check_equal(cleartty_count_budget_reserve(&budget, 1u, &extra), CLEARTTY_OK);
    }
    it("rejects invalid or nonempty reservations without callbacks or partial charging") {
        check_equal(cleartty_count_budget_reserve(&budget, 0u, &extra), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_count_budget_reserve(&budget, 1u, &reservation), CLEARTTY_INVALID_STATE);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, NULL, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &extra, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_STATE);
        check_equal(first.selection_queries, 0u); check_equal(first.creates, 0u);
        check_equal(budget.used, UINT64_C(4)); check_equal(reservation.remaining, UINT64_C(4));
    }
    it("keeps live and closing units charged after cancelling unused reservations") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_equal(reservation.remaining, UINT64_C(3)); check_equal(budget.used, UINT64_C(4));
        cleartty_count_reservation_cancel(&reservation);
        check_equal(budget.used, UINT64_C(1));
        uint32_t code; check_equal(cleartty_session_poll_exit(owner, &code), CLEARTTY_OK);
        check_equal(budget.used, UINT64_C(1)); /* Child exit is not Session teardown. */
        cleartty_session_destroy(owner); owner = NULL;
        check_equal(first.close_used, UINT64_C(1)); check_equal(budget.used, UINT64_C(0));
        check_equal(cleartty_count_budget_reserve(&budget, 4u, &reservation), CLEARTTY_OK);
    }
    it("shares one limit across original providers and moved Session owners") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group,
            fixture_backend_as_cleartty_session_backend(&second), &options, &other), CLEARTTY_OK);
        cleartty_count_reservation_cancel(&reservation); check_equal(budget.used, UINT64_C(2));
        cleartty_session_destroy(owner); owner = other; other = NULL;
        check_equal(first.close_used, UINT64_C(2)); check_equal(budget.used, UINT64_C(1));
        cleartty_session_destroy(owner); owner = NULL;
        check_equal(second.close_used, UINT64_C(1)); check_equal(budget.used, UINT64_C(0));
    }
    it("releases a transferred failed construction unit only after partial backend close") {
        first.partial = true; first.create_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_IO_ERROR);
        check_null(owner); check_equal(first.close_used, UINT64_C(4));
        check_equal(budget.used, UINT64_C(3)); check_equal(reservation.remaining, UINT64_C(3));
        first.partial = false; first.create_status = CLEARTTY_OUT_OF_MEMORY;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OUT_OF_MEMORY);
        check_equal(first.closes, 1u); check_equal(budget.used, UINT64_C(2));
        check_equal(reservation.remaining, UINT64_C(2));
    }
    it("preserves pending admission when backend facets reject before construction") {
        first.selection_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_IO_ERROR);
        check_equal(budget.used, UINT64_C(4)); check_equal(reservation.remaining, UINT64_C(4));
        check_equal(first.creates, 0u);
    }
    it("keeps a stable borrowed IO through owner transfer and closes once with the original provider") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        cleartty_termio *borrow = cleartty_session_io(owner); check_not_null(borrow);
        tstr_free(command); command = NULL; options = (cleartty_session_options){0};
        check_equal(borrow->command, "child shell");
        other = owner; owner = NULL; /* Same ownership transfer used by window detach. */
        check_true(cleartty_session_io(other) == borrow);
        uint32_t code = 99u;
        check_equal(cleartty_session_poll_exit(other, &code), CLEARTTY_OK); check_equal(code, 17u);
        check_equal(first.creates, 1u); check_equal(first.closes, 0u);
        cleartty_session_destroy(other); other = NULL;
        check_equal(first.closes, 1u); check_false(first.resources[0].alive);
        check_null(cleartty_session_io(NULL)); cleartty_session_destroy(NULL);
    }
    it("uses each Session's original service after the caller selects another backend") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        backend = fixture_backend_as_cleartty_session_backend(&second);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &other), CLEARTTY_OK);
        cleartty_session_destroy(owner); owner = NULL;
        check_equal(first.closes, 1u); check_equal(second.closes, 0u);
        uint32_t code; check_equal(cleartty_session_poll_exit(other, &code), CLEARTTY_OK);
        check_equal(first.polls, 0u); check_equal(second.polls, 1u);
        cleartty_session_destroy(other); other = NULL; check_equal(second.closes, 1u);
    }
    it("closes partial factory outputs on every error without publishing an owner or changing the status") {
        const cleartty_status failures[] = {CLEARTTY_IO_ERROR, CLEARTTY_OUT_OF_MEMORY, CLEARTTY_TIMEOUT};
        first.partial = true;
        for (unsigned i = 0u; i < sizeof(failures)/sizeof(*failures); ++i) {
            first.create_status = failures[i];
            check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), failures[i]); check_null(owner);
            check_equal(first.closes, i+1u); check_equal(first.resources_created, i+1u);
        }
    }
    it("rejects success without IO and leaves failed empty construction without a close obligation") {
        first.null_success = true;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_DATA); check_null(owner);
        first.null_success = false; first.create_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_IO_ERROR); check_null(owner);
        check_equal(first.creates, 2u); check_equal(first.closes, 0u);
    }
    it("preserves exit output for timeout and errors even when the backend writes a code") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        const cleartty_status failures[] = {CLEARTTY_TIMEOUT, CLEARTTY_IO_ERROR, CLEARTTY_CLOSED, CLEARTTY_INVALID_STATE};
        uint32_t code = 99u;
        for (unsigned i = 0u; i < sizeof(failures)/sizeof(*failures); ++i) {
            first.poll_status = failures[i];
            check_equal(cleartty_session_poll_exit(owner, &code), failures[i]); check_equal(code, 99u);
        }
        first.poll_status = CLEARTTY_OK;
        check_equal(cleartty_session_poll_exit(owner, &code), CLEARTTY_OK); check_equal(code, 17u);
        check_equal(cleartty_session_poll_exit(NULL, &code), CLEARTTY_INVALID_ARGUMENT);
    }
    it("copies directory values and rejects provider corruption or error without publishing partial output") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        cleartty_shell_directory report, original = {0};
        check_equal(cleartty_session_directory(owner,&report),CLEARTTY_OK); check_equal(report.path_length,(uint16_t)0u);
        check_equal(cleartty_shell_directory_parse(vstr_from_cstr("file:///C:/work%20tree"),&first.directory),CLEARTTY_OK);
        check_equal(cleartty_session_directory(owner,&report),CLEARTTY_OK); check_equal(report.path,"/C:/work tree"); original = report;
        first.directory_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_directory(owner,&report),CLEARTTY_IO_ERROR); check_equal(memcmp(&report,&original,sizeof(report)),0);
        first.directory_status = CLEARTTY_OK; first.directory.path_length = CLEARTTY_SHELL_PATH_MAX_BYTES+1u;
        check_equal(cleartty_session_directory(owner,&report),CLEARTTY_INVALID_DATA); check_equal(memcmp(&report,&original,sizeof(report)),0);
        check_equal(cleartty_session_directory(NULL,&report),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_directory(owner,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(first.directory_reads,4u);
    }
    it("admits the complete operation backend before construction and rejects an occupied output unchanged") {
        cleartty_session_backend_vtable missing = fixture_backend_vtable; missing.close = NULL;
        cleartty_session_backend incomplete = cleartty_session_backend_bind(&first, &missing);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.poll_exit = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.input_modes = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.enqueue_paste = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.copy_title = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.copy_transcript = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.selection = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.links = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.ime = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.service_clipboard = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.directory = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.progress = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        missing = fixture_backend_vtable; missing.notification = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, incomplete, &options, &owner), CLEARTTY_INVALID_ARGUMENT);
        check_equal(first.creates, 0u);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        cleartty_session *original = owner;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_STATE);
        check_true(owner == original); check_equal(first.creates, 1u);
    }
    it("copies raw binary input and paste without scrolling or querying a stale paste-mode snapshot") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        char raw[] = {'a', '\0', 'b'};
        check_equal(cleartty_session_enqueue_input(owner, vstr_from_buf(raw, sizeof(raw))), CLEARTTY_OK);
        raw[0] = 'x'; check_equal(tstr_len(first.last_input), sizeof(raw)); check_equal(first.last_input[0], 'a');
        check_equal(first.last_input[1], '\0'); check_equal(first.last_input[2], 'b');
        tstr paste = tstr_dup("converted\rtext"); check_not_null(paste);
        cleartty_status status = cleartty_session_enqueue_paste(owner, tstr_to_v(paste)); tstr_free(paste);
        check_equal(status, CLEARTTY_OK); check_equal(first.last_paste, "converted\rtext");
        first.paste_status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_session_enqueue_paste(owner, vstr_from_cstr("rejected")), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(first.last_paste, "converted\rtext"); check_equal(first.pastes, 2u);
        check_equal(first.mode_reads, 0u); check_equal(first.scrolls, 0u); check_equal(first.inputs, 1u);
    }
    it("services the originating Session through a synchronous clipboard port without dispatching input") {
        cleartty_clipboard_port port = session_clipboard_as_cleartty_clipboard_port(&first);
        check_equal(cleartty_session_service_clipboard(NULL,&port),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        check_equal(cleartty_session_service_clipboard(owner,NULL),CLEARTTY_INVALID_ARGUMENT);
        cleartty_clipboard_port missing = {0};
        check_equal(cleartty_session_service_clipboard(owner,&missing),CLEARTTY_INVALID_ARGUMENT);
        check_equal(first.clipboard_services,0u);
        const cleartty_status results[] = {CLEARTTY_OK,CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED,CLEARTTY_INVALID_DATA,CLEARTTY_TIMEOUT,CLEARTTY_CLOSED};
        for (size_t i = 0u; i < sizeof(results)/sizeof(*results); ++i) {
            first.clipboard_status = results[i];
            check_equal(cleartty_session_service_clipboard(owner,&port),results[i]);
            check_true(first.clipboard_port.self == &first); check_true(first.clipboard_port.vtable == port.vtable);
            check_equal(first.clipboard_services,(unsigned)i+1u);
        }
        check_equal(first.inputs,0u); check_equal(first.pastes,0u); check_equal(first.scrolls,0u);
    }
    it("returns text input to live before enqueue and never retries rejected or post-commit errors") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        first.scroll_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_send_text(owner, vstr_from_cstr("key")), CLEARTTY_IO_ERROR);
        check_equal(first.scrolls, 1u); check_equal(first.inputs, 0u); check_equal(first.last_scroll, INT64_MIN);
        first.scroll_status = CLEARTTY_OK; first.input_status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_session_send_text(owner, vstr_from_cstr("key")), CLEARTTY_CAPACITY_EXCEEDED);
        check_less(first.scroll_order, first.input_order); check_equal(first.inputs, 1u); check_equal(first.accepted_inputs, 0u);
        first.input_commits_error = true; first.input_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_session_send_text(owner, vstr_from_cstr("key")), CLEARTTY_DEPENDENCY_ERROR);
        check_less(first.scroll_order, first.input_order); check_equal(first.inputs, 2u);
        check_equal(first.accepted_inputs, 1u); check_equal(first.last_input, "key");
    }
    it("uses current negotiated focus mode and preserves the viewport for both report directions") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_equal(cleartty_session_focus(owner, true), CLEARTTY_OK); check_equal(first.inputs, 0u);
        first.modes.focus_events = true; first.mode_status = CLEARTTY_TIMEOUT;
        check_equal(cleartty_session_focus(owner, true), CLEARTTY_TIMEOUT); check_equal(first.inputs, 0u);
        first.mode_status = CLEARTTY_OK;
        check_equal(cleartty_session_focus(owner, true), CLEARTTY_OK); check_equal(first.last_input, "\x1b[I");
        check_equal(cleartty_session_focus(owner, false), CLEARTTY_OK); check_equal(first.last_input, "\x1b[O");
        check_equal(first.inputs, 2u); check_equal(first.mode_reads, 4u); check_equal(first.scrolls, 0u);
    }
    it("publishes small metadata only on success even if the backend writes outputs before failing") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        cleartty_vt_input_modes modes = {.focus_events = true, .mouse_sgr = true};
        cleartty_history_info history = {90u, 91u, 92u}; uint32_t rows = 93u, cols = 94u;
        first.mode_status = CLEARTTY_IO_ERROR; first.history_status = CLEARTTY_TIMEOUT; first.dimensions_status = CLEARTTY_CLOSED;
        check_equal(cleartty_session_input_modes(owner, &modes), CLEARTTY_IO_ERROR); check_true(modes.focus_events); check_true(modes.mouse_sgr);
        check_equal(cleartty_session_history_info(owner, &history), CLEARTTY_TIMEOUT);
        check_equal(history.retained_rows, UINT32_C(90)); check_equal(history.capacity, UINT32_C(91));
        check_equal(history.view_offset, UINT32_C(92));
        check_equal(cleartty_session_dimensions(owner, &rows, &cols), CLEARTTY_CLOSED);
        check_equal(rows, UINT32_C(93)); check_equal(cols, UINT32_C(94));
        first.mode_status = first.history_status = first.dimensions_status = CLEARTTY_OK;
        check_equal(cleartty_session_input_modes(owner, &modes), CLEARTTY_OK); check_false(modes.focus_events); check_false(modes.mouse_sgr);
        check_equal(cleartty_session_history_info(owner, &history), CLEARTTY_OK);
        check_equal(history.retained_rows, first.history.retained_rows); check_equal(history.capacity, first.history.capacity);
        check_equal(history.view_offset, first.history.view_offset);
        check_equal(cleartty_session_dimensions(owner, &rows, &cols), CLEARTTY_OK); check_equal(rows, first.rows); check_equal(cols, first.cols);
        first.rows = 30u; first.history.view_offset = 0u;
        check_equal(cleartty_session_dimensions(owner, &rows, &cols), CLEARTTY_OK); check_equal(rows, UINT32_C(30));
        check_equal(cleartty_session_history_info(owner, &history), CLEARTTY_OK); check_equal(history.view_offset, UINT32_C(0));
    }
    it("retains title size and generation on capacity errors without publishing other failures or caching old titles") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        char text[32] = "unchanged"; size_t length = 99u; uint64_t generation = 98u;
        check_equal(cleartty_session_copy_title(owner, text, 0u, &length, &generation), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(text, "unchanged"); check_equal(length, strlen(first.title)); check_equal(generation, first.generation);
        check_equal(cleartty_session_copy_title(owner, text, length, &length, &generation), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(text, "unchanged");
        check_equal(cleartty_session_copy_title(owner, text, sizeof(text), &length, &generation), CLEARTTY_OK);
        check_equal(text, "shell title"); first.title = "new title"; first.generation = 8u; first.title_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_copy_title(owner, text, sizeof(text), &length, &generation), CLEARTTY_IO_ERROR);
        check_equal(text, "shell title"); check_equal(length, strlen("shell title")); check_equal(generation, UINT64_C(7));
        first.title_status = CLEARTTY_OK;
        check_equal(cleartty_session_copy_title(owner, text, sizeof(text), &length, &generation), CLEARTTY_OK);
        check_equal(text, "new title"); check_equal(generation, UINT64_C(8));
    }
    it("requires the selected transcript allocator and empty output before calling the original backend") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        stl_allocator missing={0},selected=allocation_probe_allocator(&selected_memory);
        check_equal(cleartty_session_copy_transcript(missing,owner,64u,&transcript),CLEARTTY_INVALID_ARGUMENT);
        check_equal(first.captures,0u); check_equal(selected_memory.calls,(size_t)0u);
        check_equal(cleartty_owned_bytes_copy(selected,vstr_from_cstr("existing"),64u,&transcript),CLEARTTY_OK);
        const char *original=transcript.bytes.data;
        check_equal(cleartty_session_copy_transcript(selected,owner,64u,&transcript),CLEARTTY_INVALID_STATE);
        check_true(transcript.bytes.data==original); check_equal(first.captures,0u); check_equal(selected_memory.calls,(size_t)1u);
    }
    it("propagates each selected transcript refusal and releases selected partial backend output") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        stl_allocator selected=allocation_probe_allocator(&selected_memory);
        const stl_status failures[]={STL_OUT_OF_MEMORY,STL_CAPACITY_EXCEEDED};
        const cleartty_status expected[]={CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED};
        for (size_t i=0u;i<2u;++i) {
            size_t calls=selected_memory.calls; selected_memory.fail_at=calls+1u; selected_memory.failure=failures[i];
            check_equal(cleartty_session_copy_transcript(selected,owner,64u,&transcript),expected[i]);
            check_null(transcript.bytes.data); check_equal(selected_memory.used,(size_t)0u); check_equal(selected_memory.calls,calls+1u);
        }
        selected_memory.fail_at=0u; first.capture_status=CLEARTTY_IO_ERROR; first.partial_capture=true;
        check_equal(cleartty_session_copy_transcript(selected,owner,64u,&transcript),CLEARTTY_IO_ERROR);
        check_null(transcript.bytes.data); check_equal(selected_memory.used,(size_t)0u); check_equal(selected_memory.calls,(size_t)3u);
    }
    it("rejects successful foreign or malformed transcript owners and frees their actual storage") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        stl_allocator selected=allocation_probe_allocator(&selected_memory);
        first.foreign_capture=true; first.capture_allocator=allocation_probe_allocator(&capture_foreign);
        check_equal(cleartty_session_copy_transcript(selected,owner,64u,&transcript),CLEARTTY_INVALID_DATA);
        check_null(transcript.bytes.data); check_equal(capture_foreign.calls,(size_t)1u); check_equal(capture_foreign.used,(size_t)0u);
        check_equal(selected_memory.calls,(size_t)0u);
        first.foreign_capture=false; first.malformed_capture=true;
        check_equal(cleartty_session_copy_transcript(selected,owner,64u,&transcript),CLEARTTY_INVALID_DATA);
        check_null(transcript.bytes.data); check_equal(selected_memory.calls,(size_t)0u);
    }
    it("retains one selected empty transcript after Session retirement with an independent allocator context") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        first.archive=""; stl_allocator selected=allocation_probe_allocator(&selected_memory);
        check_equal(cleartty_session_copy_transcript(selected,owner,0u,&transcript),CLEARTTY_OK);
        check_equal(selected_memory.calls,(size_t)1u); check_equal(selected_memory.used,(size_t)1u); check_equal(transcript.bytes.len,(size_t)0u);
        cleartty_session_destroy(owner); owner=NULL; selected=(stl_allocator){0}; check_null(selected.allocate);
        check_equal(transcript.bytes.data[0],'\0'); check_equal(selected_memory.used,(size_t)1u);
        cleartty_owned_bytes_destroy(&transcript); check_equal(selected_memory.used,(size_t)0u);
    }
    it("exports a unique bounded transcript and releases partial, missing and oversized backend outputs") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        size_t exact = strlen(first.archive);
        check_equal(cleartty_session_copy_transcript(cleartty_heap_allocator(),owner, exact, &transcript), CLEARTTY_OK);
        check_equal(transcript.bytes.data, first.archive); check_equal(first.capture_maximum, exact);
        const char *previous = transcript.bytes.data;
        check_equal(cleartty_session_copy_transcript(cleartty_heap_allocator(),owner, exact, &transcript), CLEARTTY_INVALID_STATE);
        check_true(transcript.bytes.data == previous); check_equal(first.captures, 1u);
        cleartty_owned_bytes_destroy(&transcript); first.partial_capture = true;
        const cleartty_status errors[] = {CLEARTTY_IO_ERROR, CLEARTTY_OUT_OF_MEMORY, CLEARTTY_TIMEOUT, CLEARTTY_CLOSED};
        for (size_t i = 0u; i < sizeof(errors)/sizeof(*errors); ++i) {
            first.capture_status = errors[i];
            check_equal(cleartty_session_copy_transcript(cleartty_heap_allocator(),owner, exact, &transcript), errors[i]); check_null(transcript.bytes.data);
        }
        first.capture_status = CLEARTTY_OK; first.null_capture = true;
        check_equal(cleartty_session_copy_transcript(cleartty_heap_allocator(),owner, exact, &transcript), CLEARTTY_INVALID_DATA); check_null(transcript.bytes.data);
        first.null_capture = false;
        check_equal(cleartty_session_copy_transcript(cleartty_heap_allocator(),owner, exact-1u, &transcript), CLEARTTY_CAPACITY_EXCEEDED); check_null(transcript.bytes.data);
        first.archive = "";
        check_equal(cleartty_session_copy_transcript(cleartty_heap_allocator(),owner, 0u, &transcript), CLEARTTY_OK); check_not_null(transcript.bytes.data);
        check_equal(transcript.bytes.len, (size_t)0u);
    }
    it("keeps operation routing with the original provider after owner movement and later backend selection") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        backend = fixture_backend_as_cleartty_session_backend(&second);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &other), CLEARTTY_OK);
        cleartty_session *swap = owner; owner = other; other = swap;
        second.title = "other provider"; second.rows = 40u; first.modes.focus_events = true;
        char title[32]; size_t length; uint64_t generation; uint32_t rows, cols;
        check_equal(cleartty_session_copy_title(other, title, sizeof(title), &length, &generation), CLEARTTY_OK);
        check_equal(title, first.title); check_equal(first.titles, 1u); check_equal(second.titles, 0u);
        check_equal(cleartty_session_dimensions(other, &rows, &cols), CLEARTTY_OK); check_equal(rows, UINT32_C(24));
        check_equal(cleartty_session_focus(other, true), CLEARTTY_OK); check_equal(first.last_input, "\x1b[I"); check_null(second.last_input);
        check_equal(first.mode_reads, 1u); check_equal(second.mode_reads, 0u);
        check_equal(cleartty_session_copy_transcript(cleartty_heap_allocator(),other, CLEARTTY_TRANSCRIPT_MAX_BYTES, &transcript), CLEARTTY_OK);
        check_equal(transcript.bytes.data, first.archive); check_equal(first.captures, 1u); check_equal(second.captures, 0u);
    }
    it("rejects invalid operation inputs before any callback or viewport change") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        vstr invalid = {.data = NULL, .len = 1u};
        check_equal(cleartty_session_send_text(owner, invalid), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_enqueue_input(owner, invalid), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_enqueue_paste(owner, invalid), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_focus(NULL, true), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_input_modes(owner, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_history_info(owner, NULL), CLEARTTY_INVALID_ARGUMENT);
        uint32_t rows = 1u;
        check_equal(cleartty_session_dimensions(owner, &rows, NULL), CLEARTTY_INVALID_ARGUMENT); check_equal(rows, UINT32_C(1));
        char text[8] = "intact"; size_t length = 12u; uint64_t generation = 13u;
        check_equal(cleartty_session_copy_title(owner, text, sizeof(text), NULL, &generation), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_copy_title(owner, NULL, 0u, &length, &generation), CLEARTTY_INVALID_ARGUMENT);
        check_equal(text, "intact"); check_equal(length, (size_t)12u); check_equal(generation, UINT64_C(13));
        check_equal(cleartty_session_copy_transcript(cleartty_heap_allocator(),owner, (size_t)CLEARTTY_TRANSCRIPT_MAX_BYTES+1u, &transcript), CLEARTTY_INVALID_ARGUMENT);
        check_equal(first.mode_reads, 0u); check_equal(first.scrolls, 0u); check_equal(first.inputs, 0u);
        check_equal(first.pastes, 0u); check_equal(first.titles, 0u); check_equal(first.histories, 0u);
        check_equal(first.dimensions, 0u); check_equal(first.captures, 0u);
    }
    it("admits the borrowed selection facet before creating a child and never independently destroys it") {
        first.selection_status = CLEARTTY_TIMEOUT;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_TIMEOUT); check_null(owner);
        check_equal(first.creates, 0u); check_equal(first.closes, 0u);
        first.selection_status = CLEARTTY_OK; first.selection_vtable = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_DATA); check_null(owner);
        cleartty_session_selection_backend_vtable incomplete = fixture_selection_vtable; incomplete.end = NULL;
        first.selection_vtable = &incomplete;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_DATA); check_null(owner);
        check_equal(first.creates, 0u); check_equal(first.closes, 0u); check_equal(first.selection_queries, 3u);
        first.selection_vtable = &fixture_selection_vtable;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK); check_equal(first.selection_queries, 4u);
        cleartty_session_destroy(owner); owner = NULL; check_equal(first.closes, 1u);
    }
    it("admits shell operations before child creation and preserves outputs on provider failure") {
        cleartty_session_selection_backend_vtable incomplete = fixture_selection_vtable; incomplete.shell = NULL;
        first.selection_vtable = &incomplete;
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_INVALID_DATA);
        check_equal(first.creates,0u); check_null(owner);
        first.selection_vtable = &fixture_selection_vtable;
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        bool changed = false; first.shell_changed = true;
        check_equal(cleartty_session_shell_action(owner,true,true,&changed),CLEARTTY_OK); check_true(changed);
        check_true(first.shell_output); check_true(first.shell_backwards); check_equal(first.shell_actions,1u);
        first.shell_status = CLEARTTY_IO_ERROR; changed = false;
        check_equal(cleartty_session_shell_action(owner,false,false,&changed),CLEARTTY_IO_ERROR); check_false(changed);
        check_equal(first.shell_actions,2u);
        check_equal(cleartty_session_shell_action(NULL,true,true,&changed),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_shell_action(owner,true,true,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(first.shell_actions,2u);
    }
    it("requires browse admission before child creation and copies only successful provider state") {
        cleartty_session_selection_backend_vtable incomplete = fixture_selection_vtable; incomplete.browse = NULL;
        first.selection_vtable = &incomplete;
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_INVALID_DATA);
        check_equal(first.creates,0u); check_null(owner);
        first.selection_vtable = &fixture_selection_vtable;
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        cleartty_browse_request request = {.operation=CLEARTTY_BROWSE_MOVE,.motion=CLEARTTY_TEXT_WORD_NEXT,.count=3u};
        first.browse_state = (cleartty_browse_state){.cursor={{2u,7u},7u,true},.selecting=true,.unit=CLEARTTY_SELECT_WORD};
        cleartty_browse_state state = {0};
        check_equal(cleartty_session_browse(owner,&request,&state),CLEARTTY_OK);
        check_true(state.cursor.active); check_equal(state.cursor.point.row,2u); check_equal(state.cursor.point.col,7u);
        check_true(state.selecting); check_equal(state.unit,CLEARTTY_SELECT_WORD);
        check_equal(first.last_browse.operation,CLEARTTY_BROWSE_MOVE); check_equal(first.last_browse.motion,CLEARTTY_TEXT_WORD_NEXT); check_equal(first.last_browse.count,3u);
        first.browse_status = CLEARTTY_DEPENDENCY_ERROR; state.cursor.point.row = 23u;
        check_equal(cleartty_session_browse(owner,&request,&state),CLEARTTY_DEPENDENCY_ERROR); check_equal(state.cursor.point.row,23u);
        check_equal(first.browses,2u); check_equal(first.selection_queries,2u);
    }
    it("validates only selected browse fields before dispatch and preserves original Session providers") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        backend = fixture_backend_as_cleartty_session_backend(&second);
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&other),CLEARTTY_OK);
        cleartty_browse_request request = {.operation=CLEARTTY_BROWSE_GET,.motion=(cleartty_text_motion)-1,.unit=(cleartty_selection_unit)-1};
        cleartty_browse_state state = {0};
        check_equal(cleartty_session_browse(other,&request,&state),CLEARTTY_OK); check_equal(second.browses,1u); check_equal(first.browses,0u);
        request.operation = CLEARTTY_BROWSE_SELECT;
        check_equal(cleartty_session_browse(owner,&request,&state),CLEARTTY_INVALID_ARGUMENT);
        request.operation = CLEARTTY_BROWSE_MOVE; request.count = 1u;
        check_equal(cleartty_session_browse(owner,&request,&state),CLEARTTY_INVALID_ARGUMENT);
        request.motion = CLEARTTY_TEXT_LEFT; request.count = 0u;
        check_equal(cleartty_session_browse(owner,&request,&state),CLEARTTY_INVALID_ARGUMENT);
        request.count = 65536u;
        check_equal(cleartty_session_browse(owner,&request,&state),CLEARTTY_INVALID_ARGUMENT);
        request.operation = (cleartty_browse_operation)-1;
        check_equal(cleartty_session_browse(owner,&request,&state),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_browse(NULL,&request,&state),CLEARTTY_INVALID_ARGUMENT);
        request.operation = CLEARTTY_BROWSE_ENTER;
        check_equal(cleartty_session_browse(owner,NULL,&state),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_browse(owner,&request,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(first.browses,0u); check_equal(first.selection_queries,1u); check_equal(second.selection_queries,1u);
    }
    it("keeps the original facet after owner moves and never reacquires it during operations") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        backend = fixture_backend_as_cleartty_session_backend(&second);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &other), CLEARTTY_OK);
        cleartty_session *swap = owner; owner = other; other = swap;
        first.selection_status = CLEARTTY_IO_ERROR; first.selection_vtable = NULL;
        check_equal(cleartty_session_selection_begin_unit(other, 3u, 8u, CLEARTTY_SELECT_RECTANGLE), CLEARTTY_OK);
        check_equal(first.begins, 1u); check_equal(second.begins, 0u);
        check_equal(first.begin_row, UINT32_C(3)); check_equal(first.begin_col, UINT32_C(8));
        check_equal(first.begin_unit, CLEARTTY_SELECT_RECTANGLE);
        check_equal(cleartty_session_selection_end(other), CLEARTTY_OK); check_equal(first.ends, 1u); check_equal(second.ends, 0u);
        check_equal(first.selection_queries, 1u); check_equal(second.selection_queries, 1u);
    }
    it("preserves selection and drag/clear outputs on errors while forwarding exact requests and cancellation") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        const cleartty_session_drag_request request = {.scroll_rows = -2, .row = 1u, .col = 9u, .finish = true};
        bool dragging = false, cleared = false; cleartty_selection selected = {.first_row = 91u};
        first.drag_status = CLEARTTY_DEPENDENCY_ERROR; first.clear_status = CLEARTTY_IO_ERROR; first.get_status = CLEARTTY_CLOSED;
        check_equal(cleartty_session_selection_drag(owner, &request, &dragging), CLEARTTY_DEPENDENCY_ERROR); check_false(dragging);
        check_equal(first.drags, 1u); check_equal(first.last_drag.scroll_rows, INT64_C(-2));
        check_equal(first.last_drag.row, UINT32_C(1)); check_equal(first.last_drag.col, UINT32_C(9)); check_true(first.last_drag.finish);
        check_equal(cleartty_session_selection_clear(owner, &cleared), CLEARTTY_IO_ERROR); check_false(cleared);
        check_equal(cleartty_session_selection_get(owner, &selected), CLEARTTY_CLOSED); check_equal(selected.first_row, UINT32_C(91));
        first.drag_status = first.clear_status = first.get_status = CLEARTTY_OK; first.dragging = false;
        dragging = true;
        check_equal(cleartty_session_selection_drag(owner, &request, &dragging), CLEARTTY_OK); check_false(dragging);
        check_equal(cleartty_session_selection_clear(owner, &cleared), CLEARTTY_OK); check_true(cleared);
        check_equal(cleartty_session_selection_get(owner, &selected), CLEARTTY_OK); check_true(selected.active);
        check_equal(selected.first_row, first.selected.first_row); check_equal(selected.last_col, first.selected.last_col);
        first.begin_status = CLEARTTY_CAPACITY_EXCEEDED; first.end_status = CLEARTTY_TIMEOUT;
        check_equal(cleartty_session_selection_begin_unit(owner, 0u, 0u, CLEARTTY_SELECT_WORD), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_session_selection_end(owner), CLEARTTY_TIMEOUT); check_equal(first.begins, 1u); check_equal(first.ends, 1u);
    }
    it("exports logical clipboard bytes with count/capacity metadata and no clipping or retry") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        size_t length = 99u; char text[32] = "intact";
        check_equal(cleartty_session_copy_for_clipboard(owner, NULL, 0u, &length), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(length, strlen(first.copy_text));
        check_equal(cleartty_session_copy_for_clipboard(owner, text, length, &length), CLEARTTY_CAPACITY_EXCEEDED); check_equal(text, "intact");
        first.copy_status = CLEARTTY_IO_ERROR; length = 98u;
        check_equal(cleartty_session_copy_for_clipboard(owner, text, sizeof(text), &length), CLEARTTY_IO_ERROR);
        check_equal(text, "intact"); check_equal(length, (size_t)98u); check_equal(first.copies, 3u);
        first.copy_status = CLEARTTY_OK;
        check_equal(cleartty_session_copy_for_clipboard(owner, text, sizeof(text), &length), CLEARTTY_OK);
        check_equal(text, first.copy_text); check_equal(length, strlen(first.copy_text));
    }
    it("moves successful find queries without copying and restarts only for query or mode changes") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        cleartty_search_match match = {0}; check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_cstr("needle"),CLEARTTY_SESSION_SEARCH_MAX_BYTES,&query),CLEARTTY_OK); check_not_null(query.bytes.data); const char *original = query.bytes.data;
        check_equal(cleartty_session_find_next(owner, &search, &query, false, false, &match), CLEARTTY_OK);
        check_null(query.bytes.data); check_true(search.query.bytes.data == original); check_true(first.last_restart); check_false(first.last_regex);
        check_true(match.found); check_equal(first.last_find_query, "needle");
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_cstr("needle"),CLEARTTY_SESSION_SEARCH_MAX_BYTES,&query),CLEARTTY_OK); check_not_null(query.bytes.data);
        check_equal(cleartty_session_find_next(owner, &search, &query, false, true, &match), CLEARTTY_OK);
        check_false(first.last_restart); check_true(first.last_backwards); check_null(query.bytes.data);
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_cstr("needle"),CLEARTTY_SESSION_SEARCH_MAX_BYTES,&query),CLEARTTY_OK); check_not_null(query.bytes.data);
        check_equal(cleartty_session_find_next(owner, &search, &query, true, false, &match), CLEARTTY_OK);
        check_true(first.last_restart); check_true(search.regex); check_true(first.last_regex);
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_cstr("different"),CLEARTTY_SESSION_SEARCH_MAX_BYTES,&query),CLEARTTY_OK); check_not_null(query.bytes.data); first.match.found = false;
        check_equal(cleartty_session_find_next(owner, &search, &query, true, false, &match), CLEARTTY_OK);
        check_true(first.last_restart); check_false(match.found); check_null(query.bytes.data); check_equal(search.query.bytes.data, "different");
        check_equal(first.finds, 4u); check_equal(first.selection_queries, 1u);
        cleartty_session_find_reset(&search); check_null(search.query.bytes.data);
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_cstr("different"),CLEARTTY_SESSION_SEARCH_MAX_BYTES,&query),CLEARTTY_OK); check_not_null(query.bytes.data);
        check_equal(cleartty_session_find_next(owner, &search, &query, true, false, &match), CLEARTTY_OK);
        check_true(first.last_restart); check_equal(first.finds, 5u);
    }
    it("preserves prior search state and input ownership after invalid regex or post-commit wake errors") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        cleartty_search_match match = {0}; check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_cstr("old"),CLEARTTY_SESSION_SEARCH_MAX_BYTES,&query),CLEARTTY_OK); check_not_null(query.bytes.data);
        check_equal(cleartty_session_find_next(owner, &search, &query, false, false, &match), CLEARTTY_OK);
        const char *previous = search.query.bytes.data; check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_cstr("new"),CLEARTTY_SESSION_SEARCH_MAX_BYTES,&query),CLEARTTY_OK); check_not_null(query.bytes.data); const char *attempted = query.bytes.data;
        const cleartty_status errors[] = {CLEARTTY_INVALID_DATA, CLEARTTY_DEPENDENCY_ERROR, CLEARTTY_CAPACITY_EXCEEDED};
        for (size_t i = 0u; i < sizeof(errors)/sizeof(*errors); ++i) {
            first.find_status = errors[i]; match = (cleartty_search_match){.row = 99u, .wrapped = true};
            check_equal(cleartty_session_find_next(owner, &search, &query, true, true, &match), errors[i]);
            check_true(query.bytes.data == attempted); check_true(search.query.bytes.data == previous); check_equal(search.query.bytes.data, "old");
            check_false(search.regex); check_equal(match.row, UINT32_C(99)); check_true(match.wrapped);
            check_equal(first.finds, (unsigned)i+2u); check_true(first.last_restart); check_true(first.last_regex);
        }
    }
    it("bounds owned queries and rejects aliasing and invalid selection arguments before callbacks") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        cleartty_search_match match = {.row = 99u}; char oversized[CLEARTTY_SESSION_SEARCH_MAX_BYTES+1u]={0};
        check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_buf(oversized,sizeof(oversized)),sizeof(oversized),&query),CLEARTTY_OK); check_not_null(query.bytes.data);
        check_equal(cleartty_session_find_next(owner, &search, &query, false, false, &match), CLEARTTY_CAPACITY_EXCEEDED);
        check_not_null(query.bytes.data); check_null(search.query.bytes.data); check_equal(match.row, UINT32_C(99)); check_equal(first.finds, 0u);
        cleartty_owned_bytes_destroy(&query); check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_cstr(""),CLEARTTY_SESSION_SEARCH_MAX_BYTES,&query),CLEARTTY_OK); check_not_null(query.bytes.data);
        check_equal(cleartty_session_find_next(owner, &search, &query, false, false, &match), CLEARTTY_INVALID_ARGUMENT);
        cleartty_owned_bytes_destroy(&query); check_equal(cleartty_owned_bytes_copy(allocation_probe_allocator(&query_memory),vstr_from_cstr("owned"),CLEARTTY_SESSION_SEARCH_MAX_BYTES,&search.query),CLEARTTY_OK); check_not_null(search.query.bytes.data);
        check_equal(cleartty_session_find_next(owner, &search, &search.query, false, false, &match), CLEARTTY_INVALID_STATE);
        check_equal(search.query.bytes.data, "owned"); check_equal(first.finds, 0u);
        bool flag = true;
        check_equal(cleartty_session_selection_begin_unit(owner, 0u, 0u, (cleartty_selection_unit)99), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_selection_drag(owner, NULL, &flag), CLEARTTY_INVALID_ARGUMENT); check_true(flag);
        check_equal(cleartty_session_selection_clear(owner, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_selection_get(owner, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_selection_end(NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_copy_for_clipboard(owner, NULL, 1u, NULL), CLEARTTY_INVALID_ARGUMENT);
        check_equal(first.begins, 0u); check_equal(first.drags, 0u); check_equal(first.clears, 0u);
        check_equal(first.gets, 0u); check_equal(first.ends, 0u); check_equal(first.copies, 0u);
    }
    it("rejects failed or incomplete link and IME facets before child creation") {
        first.links_status = CLEARTTY_TIMEOUT;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_TIMEOUT); check_null(owner);
        check_equal(first.ime_queries, 0u); check_equal(first.creates, 0u);
        first.links_status = CLEARTTY_OK;
        cleartty_session_links_backend_vtable bad_links = fixture_links_vtable; bad_links.current = NULL;
        first.links_vtable = &bad_links;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_DATA); check_null(owner);
        first.links_vtable = &fixture_links_vtable; first.ime_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_IO_ERROR); check_null(owner);
        first.ime_status = CLEARTTY_OK;
        cleartty_session_ime_backend_vtable bad_ime = fixture_ime_vtable; bad_ime.preedit = NULL; first.ime_vtable = &bad_ime;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_INVALID_DATA); check_null(owner);
        check_equal(first.creates, 0u); check_equal(first.closes, 0u);
    }
    it("requires both regex methods in the original links facet before constructing a child") {
        cleartty_session_links_backend_vtable incomplete = fixture_links_vtable;
        incomplete.regex_capture = NULL; first.links_vtable = &incomplete;
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_INVALID_DATA);
        check_null(owner); check_equal(first.creates,0u);
        incomplete = fixture_links_vtable; incomplete.regex_current = NULL;
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_INVALID_DATA);
        check_null(owner); check_equal(first.creates,0u);
        first.links_vtable = &fixture_links_vtable;
    }
    it("moves a validated independent regex opening through the originally admitted provider") {
        const uint32_t pattern[] = {'(','x',')'};
        const cleartty_regex_snapshot_limits limits = {8u,65536u,4096u,1024u*1024u};
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&selected_memory),&regex_terminal,2u,8u,2u),CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&regex_terminal,(const uint8_t *)"x",1u),CLEARTTY_OK);
        check_equal(cleartty_screen_regex_snapshot(allocation_probe_allocator(&selected_memory),&regex_terminal.screen,pattern,3u,
            0u,1u,limits,&first.regex_output),CLEARTTY_OK);
        const cleartty_regex_target *target;
        check_equal(cleartty_regex_snapshot_at(first.regex_output,0u,&target),CLEARTTY_OK);
        first.regex_state = (cleartty_regex_target_state){true,target->match}; first.regex_namespace = 42u;
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        first.links_vtable = NULL; first.links_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_regex_capture(owner,pattern,3u,limits,&regex_list),CLEARTTY_OK);
        check_true(first.regex_pattern == pattern); check_equal(first.regex_length,(size_t)3u);
        check_equal(first.links_queries,1u); check_equal(first.regex_captures,1u); check_equal(second.regex_captures,0u);
        cleartty_regex_snapshot *original = regex_list.snapshot; size_t calls = selected_memory.calls;
        first.regex_state.current = false;
        check_equal(cleartty_session_regex_take(&regex_list,owner,0u,&regex_opening),CLEARTTY_OK);
        check_null(regex_opening.snapshot); check_true(regex_list.snapshot == original);
        first.regex_state.current = true; first.regex_current_status = CLEARTTY_TIMEOUT;
        check_equal(cleartty_session_regex_take(&regex_list,owner,0u,&regex_opening),CLEARTTY_TIMEOUT);
        check_null(regex_opening.snapshot); check_true(regex_list.snapshot == original);
        first.regex_current_status = CLEARTTY_OK;
        check_equal(cleartty_session_regex_take(&regex_list,owner,0u,&regex_opening),CLEARTTY_OK);
        check_true(regex_opening.snapshot == original); check_null(regex_list.snapshot); check_null(regex_list.source);
        check_equal(selected_memory.calls,calls); check_equal(regex_opening.match.capture_count,(size_t)1u);
        cleartty_session_destroy(owner); owner = NULL; cleartty_terminal_destroy(&regex_terminal);
        cleartty_session_regex_reset(&regex_list);
        check_equal(cleartty_regex_snapshot_at(regex_opening.snapshot,0u,&target),CLEARTTY_OK);
        check_true(vstr_eq(target->text[1],vstr_from_cstr("x")));
    }
    it("rolls back partial and incomplete regex provider outputs and rejects invalid requests before dispatch") {
        const uint32_t pattern[] = {'x'};
        const cleartty_regex_snapshot_limits limits = {8u,65536u,4096u,1024u*1024u};
        check_equal(cleartty_terminal_init_with_history(allocation_probe_allocator(&selected_memory),&regex_terminal,2u,8u,2u),CLEARTTY_OK);
        check_equal(cleartty_terminal_feed(&regex_terminal,(const uint8_t *)"x",1u),CLEARTTY_OK);
        check_equal(cleartty_session_create(cleartty_heap_allocator(),registry,&reservation,&worker_group,backend,&options,&owner),CLEARTTY_OK);
        size_t retained = selected_memory.used;
        check_equal(cleartty_screen_regex_snapshot(allocation_probe_allocator(&selected_memory),&regex_terminal.screen,pattern,1u,
            0u,1u,limits,&first.regex_output),CLEARTTY_OK);
        first.regex_capture_status = CLEARTTY_IO_ERROR; first.regex_namespace = 42u;
        check_equal(cleartty_session_regex_capture(owner,pattern,1u,limits,&regex_list),CLEARTTY_IO_ERROR);
        check_null(regex_list.snapshot); check_null(regex_list.source); check_equal(selected_memory.used,retained);
        first.regex_capture_status = CLEARTTY_OK;
        check_equal(cleartty_session_regex_capture(owner,pattern,1u,limits,&regex_list),CLEARTTY_INVALID_DATA); check_null(regex_list.snapshot);
        check_equal(cleartty_screen_regex_snapshot(allocation_probe_allocator(&selected_memory),&regex_terminal.screen,pattern,1u,
            0u,1u,limits,&first.regex_output),CLEARTTY_OK);
        first.regex_namespace = 0u;
        check_equal(cleartty_session_regex_capture(owner,pattern,1u,limits,&regex_list),CLEARTTY_INVALID_DATA);
        check_null(regex_list.snapshot); check_equal(selected_memory.used,retained);
        unsigned calls = first.regex_captures;
        check_equal(cleartty_session_regex_capture(owner,NULL,1u,limits,&regex_list),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_regex_capture(owner,pattern,0u,limits,&regex_list),CLEARTTY_INVALID_ARGUMENT);
        cleartty_regex_snapshot_limits invalid = limits; invalid.work = 0u;
        check_equal(cleartty_session_regex_capture(owner,pattern,1u,invalid,&regex_list),CLEARTTY_INVALID_ARGUMENT);
        regex_list.source = owner;
        check_equal(cleartty_session_regex_capture(owner,pattern,1u,limits,&regex_list),CLEARTTY_INVALID_STATE);
        regex_list.source = NULL; check_equal(first.regex_captures,calls);
    }
    it("copies link capacity metadata and claims a pending URI only for the exact current generation and target") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        char text[64] = "intact"; size_t length = 99u; uint64_t generation = 98u;
        check_equal(cleartty_session_copy_hyperlink(owner, 2u, 3u, text, 2u, &length, &generation), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(text, "intact"); check_equal(length, strlen(first.uri)); check_equal(generation, first.link_generation);
        first.link_copy_status = CLEARTTY_IO_ERROR; length = 99u; generation = 98u;
        check_equal(cleartty_session_copy_hyperlink(owner, 2u, 3u, text, sizeof(text), &length, &generation), CLEARTTY_IO_ERROR);
        check_equal(length, (size_t)99u); check_equal(generation, UINT64_C(98)); check_equal(text, "intact");
        first.link_copy_status = CLEARTTY_OK;
        check_equal(cleartty_link_uri_copy(allocation_probe_allocator(&selected_memory),vstr_from_cstr(first.uri),&pending),CLEARTTY_OK);
        const char *original = pending.uri.data;
        size_t calls = selected_memory.calls, bytes = selected_memory.used;
        check_equal(cleartty_session_link_take(owner, 2u, 3u, first.link_generation-1u, &pending, &opening), CLEARTTY_OK);
        check_true(pending.uri.data == original); check_null(opening.uri.data);
        first.uri = "https://changed.test/";
        check_equal(cleartty_session_link_take(owner, 2u, 3u, first.link_generation, &pending, &opening), CLEARTTY_OK);
        check_true(pending.uri.data == original); check_null(opening.uri.data);
        first.uri = "https://one.test/path"; first.link_copy_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_session_link_take(owner, 2u, 3u, first.link_generation, &pending, &opening), CLEARTTY_DEPENDENCY_ERROR);
        check_true(pending.uri.data == original); check_null(opening.uri.data);
        first.link_copy_status = CLEARTTY_OK;
        check_equal(cleartty_session_link_take(owner, 2u, 3u, first.link_generation, &pending, &opening), CLEARTTY_OK);
        check_null(pending.uri.data); check_null(pending.allocator.allocate);
        check_true(opening.uri.data == original); check_equal(first.link_copies, 6u);
        check_equal(selected_memory.calls,calls); check_equal(selected_memory.used,bytes);
        check_equal(first.link_row, UINT32_C(2)); check_equal(first.link_col, UINT32_C(3));
        cleartty_session_destroy(owner); owner = NULL; check_equal(opening.uri.data, first.uri);
    }
    it("owns snapshot outputs, releases partial failures and accepts an owned empty list") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        first.partial_snapshot = true;
        const cleartty_status errors[] = {CLEARTTY_IO_ERROR, CLEARTTY_OUT_OF_MEMORY, CLEARTTY_CAPACITY_EXCEEDED};
        for (size_t i = 0u; i < sizeof(errors)/sizeof(*errors); ++i) {
            first.snapshot_status = errors[i];
            check_equal(cleartty_session_links_capture(owner, &links), errors[i]); check_null(links.snapshot); check_null(links.source);
        }
        first.snapshot_status = CLEARTTY_OK; first.null_snapshot = true;
        check_equal(cleartty_session_links_capture(owner, &links), CLEARTTY_INVALID_DATA); check_null(links.source);
        first.null_snapshot = false; first.empty_snapshot = true;
        check_equal(cleartty_session_links_capture(owner, &links), CLEARTTY_OK); check_not_null(links.snapshot);
        check_equal(links.snapshot->count, (size_t)0u); check_true(links.source == owner);
        check_equal(cleartty_session_links_capture(owner, &links), CLEARTTY_INVALID_STATE); check_equal(first.snapshots, 5u);
        cleartty_session_links_reset(&links); check_null(links.snapshot); check_null(links.source);
    }
    it("revalidates list identity and staleness and creates an independent opening owner before UI teardown") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &other), CLEARTTY_OK);
        check_equal(cleartty_session_links_capture(owner, &links), CLEARTTY_OK);
        stl_allocator uri_allocator = allocation_probe_allocator(&selected_memory);
        check_equal(cleartty_session_links_prepare_open(uri_allocator,&links, other, 0u, &opening), CLEARTTY_INVALID_STATE);
        check_equal(first.current_checks, 0u); check_null(opening.uri.data);
        first.current = false;
        check_equal(cleartty_session_links_prepare_open(uri_allocator,&links, owner, 0u, &opening), CLEARTTY_OK); check_null(opening.uri.data);
        first.current = true; first.current_status = CLEARTTY_IO_ERROR;
        check_equal(cleartty_session_links_prepare_open(uri_allocator,&links, owner, 0u, &opening), CLEARTTY_IO_ERROR); check_null(opening.uri.data);
        first.current_status = CLEARTTY_OK;
        check_equal(cleartty_session_links_prepare_open(uri_allocator,&links, owner, 0u, &opening), CLEARTTY_OK); check_not_null(opening.uri.data);
        check_true(opening.uri.data != links.snapshot->targets[0].uri.data); check_equal(opening.uri.data, first.uri); check_equal(first.current_checks, 3u);
        check_equal(selected_memory.calls,(size_t)1u); check_equal(selected_memory.used,opening.uri.len+1u);
        check_equal(cleartty_session_links_prepare_open(uri_allocator,&links, owner, 0u, &opening), CLEARTTY_INVALID_STATE);
        cleartty_session_links_reset(&links); cleartty_session_destroy(owner); owner = NULL;
        check_equal(opening.uri.data, "https://one.test/path");
    }
    it("propagates opening allocation refusal after validation without consuming the list") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner),CLEARTTY_OK);
        check_equal(cleartty_session_links_capture(owner,&links),CLEARTTY_OK);
        stl_allocator allocator=allocation_probe_allocator(&selected_memory);
        cleartty_link_snapshot *snapshot=links.snapshot;
        const stl_status failures[]={STL_OUT_OF_MEMORY,STL_CAPACITY_EXCEEDED};
        const cleartty_status expected[]={CLEARTTY_OUT_OF_MEMORY,CLEARTTY_CAPACITY_EXCEEDED};
        for (size_t i=0u;i<2u;++i) {
            size_t calls=selected_memory.calls; selected_memory.fail_at=calls+1u; selected_memory.failure=failures[i];
            check_equal(cleartty_session_links_prepare_open(allocator,&links,owner,0u,&opening),expected[i]);
            check_equal(selected_memory.calls,calls+1u); check_equal(selected_memory.used,(size_t)0u);
            check_null(opening.uri.data); check_null(opening.allocator.allocate); check_true(links.snapshot==snapshot);
        }
        selected_memory.fail_at=0u; selected_memory.limit=strlen(first.uri);
        check_equal(cleartty_session_links_prepare_open(allocator,&links,owner,0u,&opening),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(opening.uri.data); check_equal(selected_memory.used,(size_t)0u);
        selected_memory.limit=strlen(first.uri)+1u;
        check_equal(cleartty_session_links_prepare_open(allocator,&links,owner,0u,&opening),CLEARTTY_OK);
        check_equal(selected_memory.used,strlen(first.uri)+1u); check_equal(first.current_checks,4u);
    }
    it("requires an explicit opening allocator and distinct empty transfer destination before callbacks") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner),CLEARTTY_OK);
        check_equal(cleartty_session_links_capture(owner,&links),CLEARTTY_OK);
        stl_allocator allocator=allocation_probe_allocator(&selected_memory);
        stl_allocator missing={0};
        check_equal(cleartty_session_links_prepare_open(missing,&links,owner,0u,&opening),CLEARTTY_INVALID_ARGUMENT);
        opening.allocator.context=&selected_memory;
        check_equal(cleartty_session_links_prepare_open(allocator,&links,owner,0u,&opening),CLEARTTY_INVALID_STATE);
        check_equal(first.current_checks,0u); check_equal(selected_memory.calls,(size_t)0u); opening=(cleartty_link_uri){0};
        check_equal(cleartty_link_uri_copy(allocator,vstr_from_cstr(first.uri),&pending),CLEARTTY_OK);
        check_equal(cleartty_session_link_take(owner,0u,0u,first.link_generation,&pending,&pending),CLEARTTY_INVALID_ARGUMENT);
        opening.uri.len=1u;
        check_equal(cleartty_session_link_take(owner,0u,0u,first.link_generation,&pending,&opening),CLEARTTY_INVALID_STATE);
        opening=(cleartty_link_uri){0}; check_equal(first.link_copies,0u); check_not_null(pending.uri.data);
    }
    it("keeps link and IME routing with the original admitted facets after owner movement") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        backend = fixture_backend_as_cleartty_session_backend(&second);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &other), CLEARTTY_OK);
        cleartty_session *swap = owner; owner = other; other = swap;
        first.links_vtable = NULL; first.ime_vtable = NULL; first.links_status = first.ime_status = CLEARTTY_IO_ERROR;
        char text[64]; size_t length; uint64_t generation;
        check_equal(cleartty_session_copy_hyperlink(other, 0u, 1u, text, sizeof(text), &length, &generation), CLEARTTY_OK);
        check_equal(first.link_copies, 1u); check_equal(second.link_copies, 0u);
        const uint8_t attr = 1u;
        check_equal(cleartty_session_preedit(other, vstr_from_cstr("x"), &attr, 1u, 1u), CLEARTTY_OK);
        check_equal(first.last_preedit, "x"); check_equal(first.preedits, 1u); check_equal(second.preedits, 0u);
        uint32_t row, col;
        check_equal(cleartty_session_ime_cursor(other, &row, &col), CLEARTTY_OK); check_equal(row, first.ime_row); check_equal(col, first.ime_col);
        check_equal(first.links_queries, 1u); check_equal(first.ime_queries, 1u);
    }
    it("borrows preedit data synchronously and preserves cursor outputs on errors without retries") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        char text[] = "ab"; uint8_t attrs[] = {0u, 1u};
        check_equal(cleartty_session_preedit(owner, vstr_from_buf(text, 2u), attrs, 2u, 1u), CLEARTTY_OK);
        text[0] = 'x'; attrs[0] = 5u;
        check_equal(first.last_preedit, "ab"); check_equal(first.attributes[0], (uint8_t)0u);
        check_equal(first.preedit_units, (size_t)2u); check_equal(first.preedit_caret, (size_t)1u);
        first.preedit_commits_error = true; first.preedit_status = CLEARTTY_DEPENDENCY_ERROR;
        check_equal(cleartty_session_preedit(owner, vstr_from_cstr("cd"), attrs, 2u, 2u), CLEARTTY_DEPENDENCY_ERROR);
        check_equal(first.last_preedit, "cd"); check_equal(first.preedits, 2u);
        uint32_t row = 99u, col = 98u; first.cursor_status = CLEARTTY_CAPACITY_EXCEEDED;
        check_equal(cleartty_session_ime_cursor(owner, &row, &col), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(row, UINT32_C(99)); check_equal(col, UINT32_C(98)); check_equal(first.ime_cursors, 1u);
        first.cursor_status = first.preedit_status = CLEARTTY_OK;
        check_equal(cleartty_session_ime_cursor(owner, &row, &col), CLEARTTY_OK); check_equal(row, first.ime_row); check_equal(col, first.ime_col);
        const vstr empty = {0};
        check_equal(cleartty_session_preedit(owner, empty, NULL, 0u, 0u), CLEARTTY_OK); check_equal(tstr_len(first.last_preedit), (size_t)0u);
    }
    it("rejects unsafe link claims and invalid IME views or bounds before backend callbacks") {
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &options, &owner), CLEARTTY_OK);
        check_equal(cleartty_link_uri_copy(allocation_probe_allocator(&selected_memory),vstr_from_cstr("file:///blocked"),&pending),CLEARTTY_OK);
        check_equal(cleartty_session_link_take(owner, 0u, 0u, 0u, &pending, &opening), CLEARTTY_INVALID_DATA);
        check_not_null(pending.uri.data); check_null(opening.uri.data); check_equal(first.link_copies, 0u);
        const uint8_t attr = 0u;
        const vstr invalid = {.len = 1u};
        check_equal(cleartty_session_preedit(owner, invalid, &attr, 1u, 0u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_preedit(owner, vstr_from_cstr("x"), NULL, 1u, 0u), CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_preedit(owner, vstr_from_cstr("x"), &attr, CLEARTTY_PREEDIT_MAX_UNITS+1u, 0u), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(cleartty_session_preedit(owner, vstr_from_cstr("x"), &attr, 1u, 2u), CLEARTTY_INVALID_DATA);
        check_equal(first.preedits, 0u);
        check_equal(cleartty_session_ime_cursor(owner, NULL, NULL), CLEARTTY_INVALID_ARGUMENT); check_equal(first.ime_cursors, 0u);
    }
    it("shares scalar bounds with native launch and never calls a backend for invalid options") {
        cleartty_session_options invalid = options;
        invalid.cell_width = 0u;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_INVALID_ARGUMENT);
        invalid = options; invalid.cols = 4097u;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_INVALID_ARGUMENT);
        invalid = options; invalid.history_rows = CLEARTTY_HISTORY_MAX_ROWS+1u;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_INVALID_ARGUMENT);
        invalid = options; invalid.cursor_style = (cleartty_cursor_style)0;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_INVALID_ARGUMENT);
        invalid = options; invalid.colors.foreground = 0u;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_INVALID_ARGUMENT);
        invalid = options; invalid.clipboard_permissions = 4u;
        check_equal(cleartty_session_options_validate(&invalid),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_INVALID_ARGUMENT);
        invalid = options; invalid.launch_kind = (cleartty_session_launch_kind)99;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_INVALID_ARGUMENT);
        invalid = options; invalid.posix.executable = "/bin/sh";
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_INVALID_ARGUMENT);
        invalid = options; invalid.launch_kind = CLEARTTY_SESSION_LAUNCH_POSIX;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_INVALID_ARGUMENT);
        invalid = options; invalid.cols = 4096u; invalid.history_rows = 1025u;
        check_equal(cleartty_session_create(cleartty_heap_allocator(), registry, &reservation, &worker_group, backend, &invalid, &owner), CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(first.creates, 0u); check_null(owner);
    }
}
