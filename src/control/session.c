#include <cleartty/session.h>
#include "session_registry_internal.h"
#include "../common/owned_bytes_internal.h"
#include <stdlib.h>

struct gty_session {
    stl_allocator allocator;
    gty_count_lease charge;
    gty_count_lease workers;
    gty_session_registry *registry;
    gty_session_token identity;
    bool published;
    gty_session_backend backend;
    gty_session_selection_backend selection;
    gty_session_links_backend links;
    gty_session_ime_backend ime;
    gty_termio *io;
    size_t allocation_bytes;
    vstr launch_directory; /* Immutable view into this block's copied tail. */
};

gty_status gty_session_service_clipboard(gty_session *session, const gty_clipboard_port *port) {
    if (session == NULL || !gty_clipboard_port_valid(port)) return GTY_INVALID_ARGUMENT;
    return gty_session_backend_service_clipboard(&session->backend,session->io,port);
}

gty_status gty_session_progress(gty_session *session, gty_progress *out) {
    if (session == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    gty_progress next;
    gty_status status = gty_session_backend_progress(&session->backend,session->io,&next);
    if (status == GTY_OK && !gty_progress_valid(&next)) return GTY_INVALID_DATA;
    if (status == GTY_OK) *out = next;
    return status;
}
gty_status gty_session_notification(gty_session *session,gty_notification *out) {
    if (session==NULL || out==NULL) return GTY_INVALID_ARGUMENT;
    gty_notification next;
    gty_status status=gty_session_backend_notification(&session->backend,session->io,&next);
    if (status==GTY_OK && !gty_notification_valid(&next)) return GTY_INVALID_DATA;
    if (status==GTY_OK) *out=next;
    return status;
}

gty_status gty_session_create(stl_allocator allocator, gty_session_registry *registry, gty_count_reservation *reservation,
    gty_count_reservation *worker_reservation,
    gty_session_backend backend, const gty_session_options *options, gty_session **out) {
    if (!gty_allocator_valid(allocator) || registry == NULL || reservation == NULL || worker_reservation == NULL || out == NULL || !gty_session_backend_valid(&backend)) return GTY_INVALID_ARGUMENT;
    if (*out != NULL) return GTY_INVALID_STATE;
    if (!gty_count_reservation_ready(reservation)) return GTY_INVALID_STATE;
    if (!gty_session_registry_matches(registry, reservation->budget)) return GTY_INVALID_ARGUMENT;
    if (worker_reservation->budget == reservation->budget) return GTY_INVALID_ARGUMENT;
    gty_status status = gty_session_options_validate(options);
    if (status != GTY_OK) return status;
    uint64_t workers;
    status = gty_session_backend_runtime_threads(&backend, &workers);
    if (status != GTY_OK) return status;
    if (workers != 0u) {
        if (!gty_count_reservation_ready(worker_reservation)) return GTY_INVALID_STATE;
        if (workers > worker_reservation->remaining) return GTY_CAPACITY_EXCEEDED;
    }
    gty_session_selection_backend selection = {0};
    status = gty_session_backend_selection(&backend, &selection);
    if (status != GTY_OK) return status;
    if (!gty_session_selection_backend_valid(&selection)) return GTY_INVALID_DATA;
    gty_session_links_backend links = {0};
    status = gty_session_backend_links(&backend, &links);
    if (status != GTY_OK) return status;
    if (!gty_session_links_backend_valid(&links)) return GTY_INVALID_DATA;
    gty_session_ime_backend ime = {0};
    status = gty_session_backend_ime(&backend, &ime);
    if (status != GTY_OK) return status;
    if (!gty_session_ime_backend_valid(&ime)) return GTY_INVALID_DATA;
    void *storage = NULL; size_t bytes;
    if (options->directory.len > SIZE_MAX-sizeof(gty_session)-1u) return GTY_CAPACITY_EXCEEDED;
    size_t extent = sizeof(gty_session)+options->directory.len+1u;
    status = gty_array_allocate(allocator, 1u, extent, &storage, &bytes);
    if (status != GTY_OK) return status;
    gty_session *candidate = storage; candidate->allocator = allocator;
    candidate->allocation_bytes = bytes;
    char *directory = (char *)(candidate+1);
    if (options->directory.len != 0u) memcpy(directory,options->directory.data,options->directory.len);
    candidate->launch_directory = vstr_from_buf(directory,options->directory.len);
    status = gty_session_registry_reserve(registry, &candidate->identity);
    if (status != GTY_OK) { allocator.deallocate(allocator.context, candidate, bytes); return status; }
    candidate->registry = registry;
    if (workers != 0u) {
        status = gty_count_reservation_take_many(worker_reservation, workers, &candidate->workers);
        if (status != GTY_OK) { gty_session_destroy(candidate); return status; }
    }
    status = gty_count_reservation_take(reservation, &candidate->charge);
    if (status != GTY_OK) { gty_session_destroy(candidate); return status; }
    candidate->backend = backend;
    candidate->selection = selection;
    candidate->links = links; candidate->ime = ime;
    status = gty_session_backend_create(&candidate->backend, allocator, options, &candidate->io);
    if (status == GTY_OK && candidate->io == NULL) status = GTY_INVALID_DATA;
    if (status != GTY_OK) { gty_session_destroy(candidate); return status; }
    gty_session_registry_publish(registry, candidate->identity, candidate);
    candidate->published = true;
    *out = candidate; return GTY_OK;
}

gty_session_token gty_session_identity(const gty_session *session) {
    return session != NULL ? session->identity : (gty_session_token){0};
}
gty_termio *gty_session_io(const gty_session *session) { return session != NULL ? session->io : NULL; }
gty_status gty_session_launch_directory(const gty_session *session, vstr *out) {
    if (session == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    *out = session->launch_directory; return GTY_OK;
}
gty_status gty_session_poll_exit(gty_session *session, uint32_t *out_code) {
    if (session == NULL || out_code == NULL) return GTY_INVALID_ARGUMENT;
    uint32_t code;
    gty_status status = gty_session_backend_poll_exit(&session->backend, session->io, &code);
    if (status == GTY_OK) *out_code = code;
    return status;
}
static bool gty_session_input_valid(const gty_session *session, vstr bytes) {
    return session != NULL && (bytes.len == 0u || bytes.data != NULL);
}
gty_status gty_session_enqueue_input(gty_session *session, vstr bytes) {
    if (!gty_session_input_valid(session, bytes)) return GTY_INVALID_ARGUMENT;
    return gty_session_backend_enqueue_input(&session->backend, session->io, bytes);
}
gty_status gty_session_enqueue_paste(gty_session *session, vstr bytes) {
    if (!gty_session_input_valid(session, bytes)) return GTY_INVALID_ARGUMENT;
    return gty_session_backend_enqueue_paste(&session->backend, session->io, bytes);
}
gty_status gty_session_scroll_view(gty_session *session, int64_t rows) {
    if (session == NULL) return GTY_INVALID_ARGUMENT;
    return gty_session_backend_scroll_view(&session->backend, session->io, rows);
}
gty_status gty_session_send_text(gty_session *session, vstr bytes) {
    if (!gty_session_input_valid(session, bytes)) return GTY_INVALID_ARGUMENT;
    gty_status status = gty_session_scroll_view(session, INT64_MIN);
    return status == GTY_OK ? gty_session_enqueue_input(session, bytes) : status;
}
gty_status gty_session_input_modes(gty_session *session, gty_vt_input_modes *out) {
    if (session == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    gty_vt_input_modes next;
    gty_status status = gty_session_backend_input_modes(&session->backend, session->io, &next);
    if (status == GTY_OK) *out = next;
    return status;
}
gty_status gty_session_focus(gty_session *session, bool focused) {
    gty_vt_input_modes modes;
    gty_status status = gty_session_input_modes(session, &modes);
    if (status != GTY_OK || !modes.focus_events) return status;
    return gty_session_enqueue_input(session, vstr_from_buf(focused ? "\x1b[I" : "\x1b[O", 3u));
}
gty_status gty_session_copy_title(gty_session *session, char *destination, size_t capacity,
    size_t *out_length, uint64_t *out_generation) {
    if (session == NULL || destination == NULL || out_length == NULL || out_generation == NULL)
        return GTY_INVALID_ARGUMENT;
    gty_session_title_buffer buffer = {.data = destination, .capacity = capacity};
    gty_status status = gty_session_backend_copy_title(&session->backend, session->io, &buffer);
    if (status == GTY_OK || status == GTY_CAPACITY_EXCEEDED) {
        *out_length = buffer.length; *out_generation = buffer.generation;
    }
    return status;
}
gty_status gty_session_history_info(gty_session *session, gty_history_info *out) {
    if (session == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    gty_history_info next;
    gty_status status = gty_session_backend_history_info(&session->backend, session->io, &next);
    if (status == GTY_OK) *out = next;
    return status;
}

gty_status gty_session_directory(gty_session *session, gty_shell_directory *out) {
    if (session == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    gty_shell_directory next;
    gty_status status = gty_session_backend_directory(&session->backend,session->io,&next);
    if (status == GTY_OK && !gty_shell_directory_valid(&next)) status = GTY_INVALID_DATA;
    if (status == GTY_OK) *out = next;
    return status;
}
gty_status gty_session_dimensions(gty_session *session, uint32_t *out_rows, uint32_t *out_cols) {
    if (session == NULL || out_rows == NULL || out_cols == NULL) return GTY_INVALID_ARGUMENT;
    uint32_t rows, cols;
    gty_status status = gty_session_backend_dimensions(&session->backend, session->io, &rows, &cols);
    if (status == GTY_OK) { *out_rows = rows; *out_cols = cols; }
    return status;
}
gty_status gty_session_copy_transcript(stl_allocator allocator,gty_session *session,size_t maximum,gty_owned_bytes *out) {
    if (!gty_allocator_valid(allocator) || session == NULL || out == NULL || maximum > GTY_TRANSCRIPT_MAX_BYTES) return GTY_INVALID_ARGUMENT;
    if (!gty_owned_bytes_empty(out)) return GTY_INVALID_STATE;
    gty_owned_bytes text={0};
    gty_status status = gty_session_backend_copy_transcript(&session->backend, session->io, allocator, maximum, &text);
    if (status == GTY_OK && (text.bytes.data == NULL || !gty_owned_bytes_matches(&text,allocator))) status = GTY_INVALID_DATA;
    if (status == GTY_OK && text.bytes.len > maximum) status = GTY_CAPACITY_EXCEEDED;
    if (status != GTY_OK) { gty_owned_bytes_destroy(&text); return status; }
    *out = text; return GTY_OK;
}
gty_status gty_session_selection_begin_unit(gty_session *session, uint32_t row, uint32_t col, gty_selection_unit unit) {
    if (session == NULL || unit < GTY_SELECT_CHARACTER || unit > GTY_SELECT_RECTANGLE) return GTY_INVALID_ARGUMENT;
    return gty_session_selection_backend_begin(&session->selection, session->io, row, col, unit);
}
gty_status gty_session_selection_drag(gty_session *session, const gty_session_drag_request *request, bool *out_dragging) {
    if (session == NULL || request == NULL || out_dragging == NULL) return GTY_INVALID_ARGUMENT;
    bool dragging;
    gty_status status = gty_session_selection_backend_drag(&session->selection, session->io, request, &dragging);
    if (status == GTY_OK) *out_dragging = dragging;
    return status;
}
gty_status gty_session_selection_end(gty_session *session) {
    if (session == NULL) return GTY_INVALID_ARGUMENT;
    return gty_session_selection_backend_end(&session->selection, session->io);
}
gty_status gty_session_selection_clear(gty_session *session, bool *out_cleared) {
    if (session == NULL || out_cleared == NULL) return GTY_INVALID_ARGUMENT;
    bool cleared;
    gty_status status = gty_session_selection_backend_clear(&session->selection, session->io, &cleared);
    if (status == GTY_OK) *out_cleared = cleared;
    return status;
}
gty_status gty_session_selection_get(gty_session *session, gty_selection *out) {
    if (session == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    gty_selection next;
    gty_status status = gty_session_selection_backend_get(&session->selection, session->io, &next);
    if (status == GTY_OK) *out = next;
    return status;
}

gty_status gty_session_shell_action(gty_session *session, bool output, bool backwards, bool *out_changed) {
    if (session == NULL || out_changed == NULL) return GTY_INVALID_ARGUMENT;
    bool changed;
    gty_status status = gty_session_selection_backend_shell(&session->selection,session->io,output,backwards,&changed);
    if (status == GTY_OK) *out_changed = changed;
    return status;
}

gty_status gty_session_browse(gty_session *session, const gty_browse_request *request, gty_browse_state *out) {
    if (session == NULL || out == NULL || !gty_browse_request_valid(request)) return GTY_INVALID_ARGUMENT;
    gty_browse_state state;
    gty_status status = gty_session_selection_backend_browse(&session->selection,session->io,request,&state);
    if (status == GTY_OK) *out = state;
    return status;
}
gty_status gty_session_copy_for_clipboard(gty_session *session, char *destination, size_t capacity, size_t *out_length) {
    if (session == NULL || out_length == NULL || (capacity != 0u && destination == NULL)) return GTY_INVALID_ARGUMENT;
    size_t length;
    gty_status status = gty_session_selection_backend_copy(&session->selection, session->io, destination, capacity, &length);
    if (status == GTY_OK || status == GTY_CAPACITY_EXCEEDED) *out_length = length;
    return status;
}
gty_status gty_session_find_next(gty_session *session, gty_session_find_state *state,
    gty_owned_bytes *query, bool regex, bool backwards, gty_search_match *out) {
    if (session == NULL || state == NULL || query == NULL || query->bytes.data == NULL ||
        !gty_allocator_valid(query->allocator) || !vstr_is_valid(query->bytes) || out == NULL) return GTY_INVALID_ARGUMENT;
    size_t length = query->bytes.len;
    if (length == 0u) return GTY_INVALID_ARGUMENT;
    if (length > GTY_SESSION_SEARCH_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (query == &state->query || query->bytes.data == state->query.bytes.data) return GTY_INVALID_STATE;
    gty_session_search_request request = {.text = query->bytes, .regex = regex, .backwards = backwards,
        .restart = regex != state->regex || !vstr_eq(query->bytes, state->query.bytes)};
    gty_search_match match;
    gty_status status = gty_session_selection_backend_find(&session->selection, session->io, &request, &match);
    if (status == GTY_OK) {
        gty_owned_bytes_destroy(&state->query); state->query = *query; state->regex = regex;
        *query = (gty_owned_bytes){0}; *out = match;
    }
    return status;
}
void gty_session_find_reset(gty_session_find_state *state) {
    gty_owned_bytes_destroy(&state->query); *state = (gty_session_find_state){0};
}
gty_status gty_session_copy_hyperlink(gty_session *session, uint32_t row, uint32_t col,
    char *destination, size_t capacity, size_t *out_length, uint64_t *out_generation) {
    if (session == NULL || out_length == NULL || out_generation == NULL || (capacity != 0u && destination == NULL))
        return GTY_INVALID_ARGUMENT;
    gty_session_link_buffer buffer = {.data = destination, .capacity = capacity, .row = row, .col = col};
    gty_status status = gty_session_links_backend_copy(&session->links, session->io, &buffer);
    if (status == GTY_OK || status == GTY_CAPACITY_EXCEEDED) {
        *out_length = buffer.length; *out_generation = buffer.generation;
    }
    return status;
}
gty_status gty_session_link_take(gty_session *session, uint32_t row, uint32_t col,
    uint64_t generation, gty_link_uri *pending, gty_link_uri *opening) {
    if (session == NULL || pending == NULL || pending->uri.data == NULL || opening == NULL ||
        pending == opening || !gty_allocator_valid(pending->allocator)) return GTY_INVALID_ARGUMENT;
    if (opening->uri.data != NULL || opening->uri.len != 0u || opening->allocator.context != NULL ||
        opening->allocator.allocate != NULL || opening->allocator.deallocate != NULL) return GTY_INVALID_STATE;
    if (!gty_hyperlink_uri_allowed(pending->uri)) return GTY_INVALID_DATA;
    char uri[GTY_LINK_MAX_BYTES+1u]; size_t length; uint64_t current;
    gty_status status = gty_session_copy_hyperlink(session, row, col, uri, sizeof(uri), &length, &current);
    if (status == GTY_OK && current == generation && vstr_eq(vstr_from_buf(uri, length), pending->uri)) {
        *opening = *pending; *pending = (gty_link_uri){0};
    }
    return status;
}
gty_status gty_session_links_capture(gty_session *session, gty_session_link_list *out) {
    if (session == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    if (out->snapshot != NULL || out->source != NULL) return GTY_INVALID_STATE;
    gty_link_snapshot *snapshot = NULL;
    gty_status status = gty_session_links_backend_snapshot(&session->links, session->io, &snapshot);
    if (status == GTY_OK && snapshot == NULL) status = GTY_INVALID_DATA;
    if (status != GTY_OK) { gty_link_snapshot_destroy(snapshot); return status; }
    *out = (gty_session_link_list){snapshot, session}; return GTY_OK;
}
gty_status gty_session_links_prepare_open(stl_allocator allocator, const gty_session_link_list *list,
    gty_session *current, size_t index, gty_link_uri *opening) {
    if (!gty_allocator_valid(allocator) || list == NULL || current == NULL || list->snapshot == NULL || opening == NULL ||
        list->snapshot->count > GTY_LINK_MAX_VISIBLE_TARGETS || index >= list->snapshot->count) return GTY_INVALID_ARGUMENT;
    if (current != list->source || opening->uri.data != NULL || opening->uri.len != 0u ||
        opening->allocator.context != NULL || opening->allocator.allocate != NULL ||
        opening->allocator.deallocate != NULL) return GTY_INVALID_STATE;
    bool valid;
    gty_status status = gty_session_links_backend_current(&current->links, current->io, list->snapshot, index, &valid);
    if (status != GTY_OK || !valid) return status;
    vstr uri = list->snapshot->targets[index].uri;
    if (!gty_hyperlink_uri_allowed(uri)) return GTY_INVALID_DATA;
    return gty_link_uri_copy(allocator,uri,opening);
}
void gty_session_links_reset(gty_session_link_list *list) {
    gty_link_snapshot_destroy(list->snapshot); *list = (gty_session_link_list){0};
}

gty_status gty_session_regex_capture(gty_session *session, const uint32_t *pattern,
    size_t length, gty_regex_snapshot_limits limits, gty_session_regex_list *out) {
    if (session == NULL || pattern == NULL || length == 0u || length > GTY_SEARCH_MAX_CODEPOINTS || out == NULL ||
        limits.matches > GTY_REGEX_MAX_MATCHES || limits.work == 0u || limits.work > GTY_REGEX_MAX_WORK ||
        limits.text_bytes > GTY_REGEX_SNAPSHOT_MAX_TEXT || limits.storage_bytes == 0u ||
        limits.storage_bytes > GTY_REGEX_SNAPSHOT_MAX_STORAGE) return GTY_INVALID_ARGUMENT;
    if (out->snapshot != NULL || out->source != NULL || out->namespace_id != 0u) return GTY_INVALID_STATE;
    gty_regex_capture_request request = {.pattern=pattern,.length=length,.limits=limits};
    gty_status status = gty_session_links_backend_regex_capture(&session->links,session->io,&request);
    if (status == GTY_OK && (request.snapshot == NULL || request.namespace_id == 0u)) status = GTY_INVALID_DATA;
    if (status != GTY_OK) { gty_regex_snapshot_destroy(request.snapshot); return status; }
    *out = (gty_session_regex_list){request.snapshot,session,request.namespace_id}; return GTY_OK;
}
gty_status gty_session_regex_take(gty_session_regex_list *list, gty_session *current,
    size_t index, gty_regex_opening *opening) {
    if (list == NULL || current == NULL || opening == NULL || list->snapshot == NULL ||
        list->namespace_id == 0u || index >= gty_regex_snapshot_count(list->snapshot)) return GTY_INVALID_ARGUMENT;
    if (current != list->source || opening->snapshot != NULL) return GTY_INVALID_STATE;
    gty_regex_current_request request = {.snapshot=list->snapshot,.namespace_id=list->namespace_id,.index=index};
    gty_status status = gty_session_links_backend_regex_current(&current->links,current->io,&request);
    if (status != GTY_OK || !request.state.current) return status;
    *opening = (gty_regex_opening){list->snapshot,index,request.state.match};
    *list = (gty_session_regex_list){0}; return GTY_OK;
}
void gty_session_regex_reset(gty_session_regex_list *list) {
    if (list == NULL) return;
    gty_regex_snapshot_destroy(list->snapshot); *list = (gty_session_regex_list){0};
}
void gty_regex_opening_reset(gty_regex_opening *opening) {
    if (opening == NULL) return;
    gty_regex_snapshot_destroy(opening->snapshot); *opening = (gty_regex_opening){0};
}
gty_status gty_session_preedit(gty_session *session, vstr text, const uint8_t *attributes, size_t units, size_t caret) {
    if (session == NULL || !vstr_is_valid(text) || (units != 0u && attributes == NULL)) return GTY_INVALID_ARGUMENT;
    if (units > GTY_PREEDIT_MAX_UNITS || text.len > GTY_PREEDIT_MAX_BYTES) return GTY_CAPACITY_EXCEEDED;
    if (caret > units) return GTY_INVALID_DATA;
    const gty_session_preedit_request request = {text, attributes, units, caret};
    return gty_session_ime_backend_preedit(&session->ime, session->io, &request);
}
gty_status gty_session_ime_cursor(gty_session *session, uint32_t *out_row, uint32_t *out_col) {
    if (session == NULL || out_row == NULL || out_col == NULL) return GTY_INVALID_ARGUMENT;
    uint32_t row, col;
    gty_status status = gty_session_ime_backend_cursor(&session->ime, session->io, &row, &col);
    if (status == GTY_OK) { *out_row = row; *out_col = col; }
    return status;
}
void gty_session_destroy(gty_session *session) {
    if (session == NULL) return;
    if (session->published) gty_session_registry_unpublish(session->registry, session->identity, session);
    if (session->io != NULL) gty_session_backend_close(&session->backend, session->io);
    gty_count_lease_release(&session->workers);
    gty_session_registry_remove(session->registry, session->identity);
    gty_count_lease_release(&session->charge);
    stl_allocator allocator = session->allocator;
    allocator.deallocate(allocator.context, session, session->allocation_bytes);
}
