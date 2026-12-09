#include <cleartty/session.h>
#include "session_registry_internal.h"
#include "../common/owned_bytes_internal.h"
#include <stdlib.h>

struct cleartty_session {
    stl_allocator allocator;
    cleartty_count_lease charge;
    cleartty_count_lease workers;
    cleartty_session_registry *registry;
    cleartty_session_token identity;
    bool published;
    cleartty_session_backend backend;
    cleartty_session_selection_backend selection;
    cleartty_session_links_backend links;
    cleartty_session_ime_backend ime;
    cleartty_termio *io;
    size_t allocation_bytes;
    vstr launch_directory; /* Immutable view into this block's copied tail. */
};

cleartty_status cleartty_session_service_clipboard(cleartty_session *session, const cleartty_clipboard_port *port) {
    if (session == NULL || !cleartty_clipboard_port_valid(port)) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_session_backend_service_clipboard(&session->backend,session->io,port);
}

cleartty_status cleartty_session_progress(cleartty_session *session, cleartty_progress *out) {
    if (session == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_progress next;
    cleartty_status status = cleartty_session_backend_progress(&session->backend,session->io,&next);
    if (status == CLEARTTY_OK && !cleartty_progress_valid(&next)) return CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK) *out = next;
    return status;
}
cleartty_status cleartty_session_notification(cleartty_session *session,cleartty_notification *out) {
    if (session==NULL || out==NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_notification next;
    cleartty_status status=cleartty_session_backend_notification(&session->backend,session->io,&next);
    if (status==CLEARTTY_OK && !cleartty_notification_valid(&next)) return CLEARTTY_INVALID_DATA;
    if (status==CLEARTTY_OK) *out=next;
    return status;
}

cleartty_status cleartty_session_create(stl_allocator allocator, cleartty_session_registry *registry, cleartty_count_reservation *reservation,
    cleartty_count_reservation *worker_reservation,
    cleartty_session_backend backend, const cleartty_session_options *options, cleartty_session **out) {
    if (!allocator_valid(allocator) || registry == NULL || reservation == NULL || worker_reservation == NULL || out == NULL || !cleartty_session_backend_valid(&backend)) return CLEARTTY_INVALID_ARGUMENT;
    if (*out != NULL) return CLEARTTY_INVALID_STATE;
    if (!cleartty_count_reservation_ready(reservation)) return CLEARTTY_INVALID_STATE;
    if (!session_registry_matches(registry, reservation->budget)) return CLEARTTY_INVALID_ARGUMENT;
    if (worker_reservation->budget == reservation->budget) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = cleartty_session_options_validate(options);
    if (status != CLEARTTY_OK) return status;
    uint64_t workers;
    status = cleartty_session_backend_runtime_threads(&backend, &workers);
    if (status != CLEARTTY_OK) return status;
    if (workers != 0u) {
        if (!cleartty_count_reservation_ready(worker_reservation)) return CLEARTTY_INVALID_STATE;
        if (workers > worker_reservation->remaining) return CLEARTTY_CAPACITY_EXCEEDED;
    }
    cleartty_session_selection_backend selection = {0};
    status = cleartty_session_backend_selection(&backend, &selection);
    if (status != CLEARTTY_OK) return status;
    if (!cleartty_session_selection_backend_valid(&selection)) return CLEARTTY_INVALID_DATA;
    cleartty_session_links_backend links = {0};
    status = cleartty_session_backend_links(&backend, &links);
    if (status != CLEARTTY_OK) return status;
    if (!cleartty_session_links_backend_valid(&links)) return CLEARTTY_INVALID_DATA;
    cleartty_session_ime_backend ime = {0};
    status = cleartty_session_backend_ime(&backend, &ime);
    if (status != CLEARTTY_OK) return status;
    if (!cleartty_session_ime_backend_valid(&ime)) return CLEARTTY_INVALID_DATA;
    void *storage = NULL; size_t bytes;
    if (options->directory.len > SIZE_MAX-sizeof(cleartty_session)-1u) return CLEARTTY_CAPACITY_EXCEEDED;
    size_t extent = sizeof(cleartty_session)+options->directory.len+1u;
    status = array_allocate(allocator, 1u, extent, &storage, &bytes);
    if (status != CLEARTTY_OK) return status;
    cleartty_session *candidate = storage; candidate->allocator = allocator;
    candidate->allocation_bytes = bytes;
    char *directory = (char *)(candidate+1);
    if (options->directory.len != 0u) memcpy(directory,options->directory.data,options->directory.len);
    candidate->launch_directory = vstr_from_buf(directory,options->directory.len);
    status = session_registry_reserve(registry, &candidate->identity);
    if (status != CLEARTTY_OK) { allocator.deallocate(allocator.context, candidate, bytes); return status; }
    candidate->registry = registry;
    if (workers != 0u) {
        status = cleartty_count_reservation_take_many(worker_reservation, workers, &candidate->workers);
        if (status != CLEARTTY_OK) { cleartty_session_destroy(candidate); return status; }
    }
    status = cleartty_count_reservation_take(reservation, &candidate->charge);
    if (status != CLEARTTY_OK) { cleartty_session_destroy(candidate); return status; }
    candidate->backend = backend;
    candidate->selection = selection;
    candidate->links = links; candidate->ime = ime;
    status = cleartty_session_backend_create(&candidate->backend, allocator, options, &candidate->io);
    if (status == CLEARTTY_OK && candidate->io == NULL) status = CLEARTTY_INVALID_DATA;
    if (status != CLEARTTY_OK) { cleartty_session_destroy(candidate); return status; }
    session_registry_publish(registry, candidate->identity, candidate);
    candidate->published = true;
    *out = candidate; return CLEARTTY_OK;
}

cleartty_session_token cleartty_session_identity(const cleartty_session *session) {
    return session != NULL ? session->identity : (cleartty_session_token){0};
}
cleartty_termio *cleartty_session_io(const cleartty_session *session) { return session != NULL ? session->io : NULL; }
cleartty_status cleartty_session_launch_directory(const cleartty_session *session, vstr *out) {
    if (session == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = session->launch_directory; return CLEARTTY_OK;
}
cleartty_status cleartty_session_poll_exit(cleartty_session *session, uint32_t *out_code) {
    if (session == NULL || out_code == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t code;
    cleartty_status status = cleartty_session_backend_poll_exit(&session->backend, session->io, &code);
    if (status == CLEARTTY_OK) *out_code = code;
    return status;
}
static bool session_input_valid(const cleartty_session *session, vstr bytes) {
    return session != NULL && (bytes.len == 0u || bytes.data != NULL);
}
cleartty_status cleartty_session_enqueue_input(cleartty_session *session, vstr bytes) {
    if (!session_input_valid(session, bytes)) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_session_backend_enqueue_input(&session->backend, session->io, bytes);
}
cleartty_status cleartty_session_enqueue_paste(cleartty_session *session, vstr bytes) {
    if (!session_input_valid(session, bytes)) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_session_backend_enqueue_paste(&session->backend, session->io, bytes);
}
cleartty_status cleartty_session_scroll_view(cleartty_session *session, int64_t rows) {
    if (session == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_session_backend_scroll_view(&session->backend, session->io, rows);
}
cleartty_status cleartty_session_send_text(cleartty_session *session, vstr bytes) {
    if (!session_input_valid(session, bytes)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_status status = cleartty_session_scroll_view(session, INT64_MIN);
    return status == CLEARTTY_OK ? cleartty_session_enqueue_input(session, bytes) : status;
}
cleartty_status cleartty_session_input_modes(cleartty_session *session, cleartty_vt_input_modes *out) {
    if (session == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_vt_input_modes next;
    cleartty_status status = cleartty_session_backend_input_modes(&session->backend, session->io, &next);
    if (status == CLEARTTY_OK) *out = next;
    return status;
}
cleartty_status cleartty_session_focus(cleartty_session *session, bool focused) {
    cleartty_vt_input_modes modes;
    cleartty_status status = cleartty_session_input_modes(session, &modes);
    if (status != CLEARTTY_OK || !modes.focus_events) return status;
    return cleartty_session_enqueue_input(session, vstr_from_buf(focused ? "\x1b[I" : "\x1b[O", 3u));
}
cleartty_status cleartty_session_copy_title(cleartty_session *session, char *destination, size_t capacity,
    size_t *out_length, uint64_t *out_generation) {
    if (session == NULL || destination == NULL || out_length == NULL || out_generation == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    cleartty_session_title_buffer buffer = {.data = destination, .capacity = capacity};
    cleartty_status status = cleartty_session_backend_copy_title(&session->backend, session->io, &buffer);
    if (status == CLEARTTY_OK || status == CLEARTTY_CAPACITY_EXCEEDED) {
        *out_length = buffer.length; *out_generation = buffer.generation;
    }
    return status;
}
cleartty_status cleartty_session_history_info(cleartty_session *session, cleartty_history_info *out) {
    if (session == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_history_info next;
    cleartty_status status = cleartty_session_backend_history_info(&session->backend, session->io, &next);
    if (status == CLEARTTY_OK) *out = next;
    return status;
}

cleartty_status cleartty_session_directory(cleartty_session *session, cleartty_shell_directory *out) {
    if (session == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_shell_directory next;
    cleartty_status status = cleartty_session_backend_directory(&session->backend,session->io,&next);
    if (status == CLEARTTY_OK && !cleartty_shell_directory_valid(&next)) status = CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK) *out = next;
    return status;
}
cleartty_status cleartty_session_dimensions(cleartty_session *session, uint32_t *out_rows, uint32_t *out_cols) {
    if (session == NULL || out_rows == NULL || out_cols == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t rows, cols;
    cleartty_status status = cleartty_session_backend_dimensions(&session->backend, session->io, &rows, &cols);
    if (status == CLEARTTY_OK) { *out_rows = rows; *out_cols = cols; }
    return status;
}
cleartty_status cleartty_session_copy_transcript(stl_allocator allocator,cleartty_session *session,size_t maximum,cleartty_owned_bytes *out) {
    if (!allocator_valid(allocator) || session == NULL || out == NULL || maximum > CLEARTTY_TRANSCRIPT_MAX_BYTES) return CLEARTTY_INVALID_ARGUMENT;
    if (!owned_bytes_empty(out)) return CLEARTTY_INVALID_STATE;
    cleartty_owned_bytes text={0};
    cleartty_status status = cleartty_session_backend_copy_transcript(&session->backend, session->io, allocator, maximum, &text);
    if (status == CLEARTTY_OK && (text.bytes.data == NULL || !owned_bytes_matches(&text,allocator))) status = CLEARTTY_INVALID_DATA;
    if (status == CLEARTTY_OK && text.bytes.len > maximum) status = CLEARTTY_CAPACITY_EXCEEDED;
    if (status != CLEARTTY_OK) { cleartty_owned_bytes_destroy(&text); return status; }
    *out = text; return CLEARTTY_OK;
}
cleartty_status cleartty_session_selection_begin_unit(cleartty_session *session, uint32_t row, uint32_t col, cleartty_selection_unit unit) {
    if (session == NULL || unit < CLEARTTY_SELECT_CHARACTER || unit > CLEARTTY_SELECT_RECTANGLE) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_session_selection_backend_begin(&session->selection, session->io, row, col, unit);
}
cleartty_status cleartty_session_selection_drag(cleartty_session *session, const cleartty_session_drag_request *request, bool *out_dragging) {
    if (session == NULL || request == NULL || out_dragging == NULL) return CLEARTTY_INVALID_ARGUMENT;
    bool dragging;
    cleartty_status status = cleartty_session_selection_backend_drag(&session->selection, session->io, request, &dragging);
    if (status == CLEARTTY_OK) *out_dragging = dragging;
    return status;
}
cleartty_status cleartty_session_selection_end(cleartty_session *session) {
    if (session == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_session_selection_backend_end(&session->selection, session->io);
}
cleartty_status cleartty_session_selection_clear(cleartty_session *session, bool *out_cleared) {
    if (session == NULL || out_cleared == NULL) return CLEARTTY_INVALID_ARGUMENT;
    bool cleared;
    cleartty_status status = cleartty_session_selection_backend_clear(&session->selection, session->io, &cleared);
    if (status == CLEARTTY_OK) *out_cleared = cleared;
    return status;
}
cleartty_status cleartty_session_selection_get(cleartty_session *session, cleartty_selection *out) {
    if (session == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_selection next;
    cleartty_status status = cleartty_session_selection_backend_get(&session->selection, session->io, &next);
    if (status == CLEARTTY_OK) *out = next;
    return status;
}

cleartty_status cleartty_session_shell_action(cleartty_session *session, bool output, bool backwards, bool *out_changed) {
    if (session == NULL || out_changed == NULL) return CLEARTTY_INVALID_ARGUMENT;
    bool changed;
    cleartty_status status = cleartty_session_selection_backend_shell(&session->selection,session->io,output,backwards,&changed);
    if (status == CLEARTTY_OK) *out_changed = changed;
    return status;
}

cleartty_status cleartty_session_browse(cleartty_session *session, const cleartty_browse_request *request, cleartty_browse_state *out) {
    if (session == NULL || out == NULL || !cleartty_browse_request_valid(request)) return CLEARTTY_INVALID_ARGUMENT;
    cleartty_browse_state state;
    cleartty_status status = cleartty_session_selection_backend_browse(&session->selection,session->io,request,&state);
    if (status == CLEARTTY_OK) *out = state;
    return status;
}
cleartty_status cleartty_session_copy_for_clipboard(cleartty_session *session, char *destination, size_t capacity, size_t *out_length) {
    if (session == NULL || out_length == NULL || (capacity != 0u && destination == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    size_t length;
    cleartty_status status = cleartty_session_selection_backend_copy(&session->selection, session->io, destination, capacity, &length);
    if (status == CLEARTTY_OK || status == CLEARTTY_CAPACITY_EXCEEDED) *out_length = length;
    return status;
}
cleartty_status cleartty_session_find_next(cleartty_session *session, cleartty_session_find_state *state,
    cleartty_owned_bytes *query, bool regex, bool backwards, cleartty_search_match *out) {
    if (session == NULL || state == NULL || query == NULL || query->bytes.data == NULL ||
        !allocator_valid(query->allocator) || !vstr_is_valid(query->bytes) || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    size_t length = query->bytes.len;
    if (length == 0u) return CLEARTTY_INVALID_ARGUMENT;
    if (length > CLEARTTY_SESSION_SEARCH_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (query == &state->query || query->bytes.data == state->query.bytes.data) return CLEARTTY_INVALID_STATE;
    cleartty_session_search_request request = {.text = query->bytes, .regex = regex, .backwards = backwards,
        .restart = regex != state->regex || !vstr_eq(query->bytes, state->query.bytes)};
    cleartty_search_match match;
    cleartty_status status = cleartty_session_selection_backend_find(&session->selection, session->io, &request, &match);
    if (status == CLEARTTY_OK) {
        cleartty_owned_bytes_destroy(&state->query); state->query = *query; state->regex = regex;
        *query = (cleartty_owned_bytes){0}; *out = match;
    }
    return status;
}
void cleartty_session_find_reset(cleartty_session_find_state *state) {
    cleartty_owned_bytes_destroy(&state->query); *state = (cleartty_session_find_state){0};
}
cleartty_status cleartty_session_copy_hyperlink(cleartty_session *session, uint32_t row, uint32_t col,
    char *destination, size_t capacity, size_t *out_length, uint64_t *out_generation) {
    if (session == NULL || out_length == NULL || out_generation == NULL || (capacity != 0u && destination == NULL))
        return CLEARTTY_INVALID_ARGUMENT;
    cleartty_session_link_buffer buffer = {.data = destination, .capacity = capacity, .row = row, .col = col};
    cleartty_status status = cleartty_session_links_backend_copy(&session->links, session->io, &buffer);
    if (status == CLEARTTY_OK || status == CLEARTTY_CAPACITY_EXCEEDED) {
        *out_length = buffer.length; *out_generation = buffer.generation;
    }
    return status;
}
cleartty_status cleartty_session_link_take(cleartty_session *session, uint32_t row, uint32_t col,
    uint64_t generation, cleartty_link_uri *pending, cleartty_link_uri *opening) {
    if (session == NULL || pending == NULL || pending->uri.data == NULL || opening == NULL ||
        pending == opening || !allocator_valid(pending->allocator)) return CLEARTTY_INVALID_ARGUMENT;
    if (opening->uri.data != NULL || opening->uri.len != 0u || opening->allocator.context != NULL ||
        opening->allocator.allocate != NULL || opening->allocator.deallocate != NULL) return CLEARTTY_INVALID_STATE;
    if (!cleartty_hyperlink_uri_allowed(pending->uri)) return CLEARTTY_INVALID_DATA;
    char uri[CLEARTTY_LINK_MAX_BYTES+1u]; size_t length; uint64_t current;
    cleartty_status status = cleartty_session_copy_hyperlink(session, row, col, uri, sizeof(uri), &length, &current);
    if (status == CLEARTTY_OK && current == generation && vstr_eq(vstr_from_buf(uri, length), pending->uri)) {
        *opening = *pending; *pending = (cleartty_link_uri){0};
    }
    return status;
}
cleartty_status cleartty_session_links_capture(cleartty_session *session, cleartty_session_link_list *out) {
    if (session == NULL || out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    if (out->snapshot != NULL || out->source != NULL) return CLEARTTY_INVALID_STATE;
    cleartty_link_snapshot *snapshot = NULL;
    cleartty_status status = cleartty_session_links_backend_snapshot(&session->links, session->io, &snapshot);
    if (status == CLEARTTY_OK && snapshot == NULL) status = CLEARTTY_INVALID_DATA;
    if (status != CLEARTTY_OK) { cleartty_link_snapshot_destroy(snapshot); return status; }
    *out = (cleartty_session_link_list){snapshot, session}; return CLEARTTY_OK;
}
cleartty_status cleartty_session_links_prepare_open(stl_allocator allocator, const cleartty_session_link_list *list,
    cleartty_session *current, size_t index, cleartty_link_uri *opening) {
    if (!allocator_valid(allocator) || list == NULL || current == NULL || list->snapshot == NULL || opening == NULL ||
        list->snapshot->count > CLEARTTY_LINK_MAX_VISIBLE_TARGETS || index >= list->snapshot->count) return CLEARTTY_INVALID_ARGUMENT;
    if (current != list->source || opening->uri.data != NULL || opening->uri.len != 0u ||
        opening->allocator.context != NULL || opening->allocator.allocate != NULL ||
        opening->allocator.deallocate != NULL) return CLEARTTY_INVALID_STATE;
    bool valid;
    cleartty_status status = cleartty_session_links_backend_current(&current->links, current->io, list->snapshot, index, &valid);
    if (status != CLEARTTY_OK || !valid) return status;
    vstr uri = list->snapshot->targets[index].uri;
    if (!cleartty_hyperlink_uri_allowed(uri)) return CLEARTTY_INVALID_DATA;
    return cleartty_link_uri_copy(allocator,uri,opening);
}
void cleartty_session_links_reset(cleartty_session_link_list *list) {
    cleartty_link_snapshot_destroy(list->snapshot); *list = (cleartty_session_link_list){0};
}

cleartty_status cleartty_session_regex_capture(cleartty_session *session, const uint32_t *pattern,
    size_t length, cleartty_regex_snapshot_limits limits, cleartty_session_regex_list *out) {
    if (session == NULL || pattern == NULL || length == 0u || length > CLEARTTY_SEARCH_MAX_CODEPOINTS || out == NULL ||
        limits.matches > CLEARTTY_REGEX_MAX_MATCHES || limits.work == 0u || limits.work > CLEARTTY_REGEX_MAX_WORK ||
        limits.text_bytes > CLEARTTY_REGEX_SNAPSHOT_MAX_TEXT || limits.storage_bytes == 0u ||
        limits.storage_bytes > CLEARTTY_REGEX_SNAPSHOT_MAX_STORAGE) return CLEARTTY_INVALID_ARGUMENT;
    if (out->snapshot != NULL || out->source != NULL || out->namespace_id != 0u) return CLEARTTY_INVALID_STATE;
    cleartty_regex_capture_request request = {.pattern=pattern,.length=length,.limits=limits};
    cleartty_status status = cleartty_session_links_backend_regex_capture(&session->links,session->io,&request);
    if (status == CLEARTTY_OK && (request.snapshot == NULL || request.namespace_id == 0u)) status = CLEARTTY_INVALID_DATA;
    if (status != CLEARTTY_OK) { cleartty_regex_snapshot_destroy(request.snapshot); return status; }
    *out = (cleartty_session_regex_list){request.snapshot,session,request.namespace_id}; return CLEARTTY_OK;
}
cleartty_status cleartty_session_regex_take(cleartty_session_regex_list *list, cleartty_session *current,
    size_t index, cleartty_regex_opening *opening) {
    if (list == NULL || current == NULL || opening == NULL || list->snapshot == NULL ||
        list->namespace_id == 0u || index >= cleartty_regex_snapshot_count(list->snapshot)) return CLEARTTY_INVALID_ARGUMENT;
    if (current != list->source || opening->snapshot != NULL) return CLEARTTY_INVALID_STATE;
    cleartty_regex_current_request request = {.snapshot=list->snapshot,.namespace_id=list->namespace_id,.index=index};
    cleartty_status status = cleartty_session_links_backend_regex_current(&current->links,current->io,&request);
    if (status != CLEARTTY_OK || !request.state.current) return status;
    *opening = (cleartty_regex_opening){list->snapshot,index,request.state.match};
    *list = (cleartty_session_regex_list){0}; return CLEARTTY_OK;
}
void cleartty_session_regex_reset(cleartty_session_regex_list *list) {
    if (list == NULL) return;
    cleartty_regex_snapshot_destroy(list->snapshot); *list = (cleartty_session_regex_list){0};
}
void cleartty_regex_opening_reset(cleartty_regex_opening *opening) {
    if (opening == NULL) return;
    cleartty_regex_snapshot_destroy(opening->snapshot); *opening = (cleartty_regex_opening){0};
}
cleartty_status cleartty_session_preedit(cleartty_session *session, vstr text, const uint8_t *attributes, size_t units, size_t caret) {
    if (session == NULL || !vstr_is_valid(text) || (units != 0u && attributes == NULL)) return CLEARTTY_INVALID_ARGUMENT;
    if (units > CLEARTTY_PREEDIT_MAX_UNITS || text.len > CLEARTTY_PREEDIT_MAX_BYTES) return CLEARTTY_CAPACITY_EXCEEDED;
    if (caret > units) return CLEARTTY_INVALID_DATA;
    const cleartty_session_preedit_request request = {text, attributes, units, caret};
    return cleartty_session_ime_backend_preedit(&session->ime, session->io, &request);
}
cleartty_status cleartty_session_ime_cursor(cleartty_session *session, uint32_t *out_row, uint32_t *out_col) {
    if (session == NULL || out_row == NULL || out_col == NULL) return CLEARTTY_INVALID_ARGUMENT;
    uint32_t row, col;
    cleartty_status status = cleartty_session_ime_backend_cursor(&session->ime, session->io, &row, &col);
    if (status == CLEARTTY_OK) { *out_row = row; *out_col = col; }
    return status;
}
void cleartty_session_destroy(cleartty_session *session) {
    if (session == NULL) return;
    if (session->published) session_registry_unpublish(session->registry, session->identity, session);
    if (session->io != NULL) cleartty_session_backend_close(&session->backend, session->io);
    cleartty_count_lease_release(&session->workers);
    session_registry_remove(session->registry, session->identity);
    cleartty_count_lease_release(&session->charge);
    stl_allocator allocator = session->allocator;
    allocator.deallocate(allocator.context, session, session->allocation_bytes);
}
