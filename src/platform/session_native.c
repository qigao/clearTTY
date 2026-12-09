#include <cleartty/session_native.h>
#include <cleartty/termio.h>

/* Native Session dispatch owns no UI, font or renderer state. */
static cleartty_status native_pty(void *self, stl_allocator allocator, const cleartty_session_options *request, cleartty_termio **out) {
    (void)self;
    if (request == NULL) return CLEARTTY_INVALID_ARGUMENT;
    return cleartty_termio_launch(allocator, request, out);
}
void cleartty_app_session_close(void *context, cleartty_termio *io) {
    (void)context; cleartty_termio_destroy(io);
}
cleartty_status cleartty_app_session_poll_exit(void *context, cleartty_termio *io, uint32_t *out_code) {
    (void)context; return cleartty_termio_poll_exit(io, out_code);
}
cleartty_status cleartty_app_session_input_modes(void *context, cleartty_termio *io, cleartty_vt_input_modes *out) {
    (void)context; return cleartty_termio_input_modes(io, out);
}
cleartty_status cleartty_app_session_scroll_view(void *context, cleartty_termio *io, int64_t rows) {
    (void)context; return cleartty_termio_scroll_view(io, rows);
}
cleartty_status cleartty_app_session_enqueue_input(void *context, cleartty_termio *io, vstr bytes) {
    (void)context; return cleartty_termio_enqueue_input(io, (const uint8_t *)bytes.data, bytes.len);
}
cleartty_status cleartty_app_session_enqueue_paste(void *context, cleartty_termio *io, vstr bytes) {
    (void)context; return cleartty_termio_enqueue_paste(io, (const uint8_t *)bytes.data, bytes.len);
}
cleartty_status cleartty_app_session_copy_title(void *context, cleartty_termio *io, cleartty_session_title_buffer *buffer) {
    (void)context; return cleartty_termio_copy_title(io, buffer->data, buffer->capacity, &buffer->length, &buffer->generation);
}
cleartty_status cleartty_app_session_service_clipboard(void *context, cleartty_termio *io, const cleartty_clipboard_port *port) {
    (void)context; return cleartty_termio_service_clipboard(io,port);
}
cleartty_status cleartty_app_session_history_info(void *context, cleartty_termio *io, cleartty_history_info *out) {
    (void)context; return cleartty_termio_history_info(io, out);
}
cleartty_status cleartty_app_session_directory(void *context, cleartty_termio *io, cleartty_shell_directory *out) {
    (void)context; return cleartty_termio_directory(io,out);
}
cleartty_status cleartty_app_session_progress(void *context, cleartty_termio *io, cleartty_progress *out) {
    (void)context; return cleartty_termio_progress(io,out);
}
cleartty_status cleartty_app_session_notification(void *context,cleartty_termio *io,cleartty_notification *out) {
    (void)context; return cleartty_termio_notification(io,out);
}
cleartty_status cleartty_app_session_dimensions(void *context, cleartty_termio *io, uint32_t *out_rows, uint32_t *out_cols) {
    (void)context; return cleartty_termio_dimensions(io, out_rows, out_cols);
}
cleartty_status cleartty_app_session_copy_transcript(void *context,cleartty_termio *io,stl_allocator allocator,size_t maximum,cleartty_owned_bytes *out) {
    (void)context; return cleartty_termio_copy_transcript(allocator,io,maximum,out);
}
static cleartty_status native_selection_begin(void *context, cleartty_termio *io, uint32_t row, uint32_t col, cleartty_selection_unit unit) {
    (void)context; return cleartty_termio_selection_begin_unit(io, row, col, unit);
}
static cleartty_status native_selection_drag(void *context, cleartty_termio *io, const cleartty_session_drag_request *request, bool *out) {
    (void)context;
    return cleartty_termio_selection_drag(io, request->scroll_rows, request->row, request->col, request->finish, out);
}
static cleartty_status native_selection_end(void *context, cleartty_termio *io) {
    (void)context; return cleartty_termio_selection_end(io);
}
static cleartty_status native_selection_clear(void *context, cleartty_termio *io, bool *out) {
    (void)context; return cleartty_termio_selection_clear(io, out);
}
static cleartty_status native_selection_get(void *context, cleartty_termio *io, cleartty_selection *out) {
    (void)context; return cleartty_termio_selection_get(io, out);
}
static cleartty_status native_selection_find(void *context, cleartty_termio *io,
    const cleartty_session_search_request *request, cleartty_search_match *out) {
    (void)context;
    return request->regex ? cleartty_termio_find_regex(io, request->text, request->backwards, request->restart, out) :
        cleartty_termio_find(io, request->text, request->backwards, request->restart, out);
}
static cleartty_status native_selection_copy(void *context, cleartty_termio *io, char *destination, size_t capacity, size_t *out_length) {
    (void)context; return cleartty_termio_copy_for_clipboard(io, destination, capacity, out_length);
}
static cleartty_status native_selection_shell(void *context, cleartty_termio *io, bool output, bool backwards, bool *out) {
    (void)context; return cleartty_termio_shell_action(io,output,backwards,out);
}
static cleartty_status native_selection_browse(void *context, cleartty_termio *io, const cleartty_browse_request *request, cleartty_browse_state *out) {
    (void)context; return cleartty_termio_browse(io,request,out);
}
CMETA_IMPLEMENTS(cleartty_session_selection_backend, native_selection, 0u,
    .begin = native_selection_begin, .drag = native_selection_drag, .end = native_selection_end,
    .clear = native_selection_clear, .get = native_selection_get, .find = native_selection_find,
    .copy = native_selection_copy, .shell = native_selection_shell, .browse = native_selection_browse);
cleartty_status cleartty_app_session_selection(void *context, cleartty_session_selection_backend *out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = native_selection_as_cleartty_session_selection_backend(context); return CLEARTTY_OK;
}
static cleartty_status native_link_copy(void *context, cleartty_termio *io, cleartty_session_link_buffer *buffer) {
    (void)context;
    return cleartty_termio_copy_hyperlink(io, buffer->row, buffer->col, buffer->data, buffer->capacity, &buffer->length, &buffer->generation);
}
static cleartty_status native_link_snapshot(void *context, cleartty_termio *io, cleartty_link_snapshot **out) {
    (void)context; return cleartty_termio_links_snapshot(io, out);
}
static cleartty_status native_link_current(void *context, cleartty_termio *io, const cleartty_link_snapshot *snapshot, size_t index, bool *out) {
    (void)context; return cleartty_termio_link_current(io, snapshot, index, out);
}
static cleartty_status native_regex_capture(void *context, cleartty_termio *io, cleartty_regex_capture_request *request) {
    (void)context; return cleartty_termio_regex_capture(io,request);
}
static cleartty_status native_regex_current(void *context, cleartty_termio *io, cleartty_regex_current_request *request) {
    (void)context; return cleartty_termio_regex_current(io,request);
}
CMETA_IMPLEMENTS(cleartty_session_links_backend, native_links, 0u,
    .copy = native_link_copy, .snapshot = native_link_snapshot, .current = native_link_current,
    .regex_capture = native_regex_capture, .regex_current = native_regex_current);
cleartty_status cleartty_app_session_links(void *context, cleartty_session_links_backend *out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = native_links_as_cleartty_session_links_backend(context); return CLEARTTY_OK;
}
static cleartty_status native_ime_preedit(void *context, cleartty_termio *io, const cleartty_session_preedit_request *request) {
    (void)context; return cleartty_termio_preedit(io, request->text, request->attributes, request->units, request->caret);
}
static cleartty_status native_ime_cursor(void *context, cleartty_termio *io, uint32_t *out_row, uint32_t *out_col) {
    (void)context; return cleartty_termio_ime_cursor(io, out_row, out_col);
}
CMETA_IMPLEMENTS(cleartty_session_ime_backend, native_ime, 0u,
    .preedit = native_ime_preedit, .cursor = native_ime_cursor);
cleartty_status cleartty_app_session_ime(void *context, cleartty_session_ime_backend *out) {
    if (out == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out = native_ime_as_cleartty_session_ime_backend(context); return CLEARTTY_OK;
}
cleartty_status cleartty_app_session_runtime_threads(void *context, uint64_t *out_count) {
    (void)context;
    if (out_count == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *out_count = CLEARTTY_TERMIO_RUNTIME_THREADS; return CLEARTTY_OK;
}
CMETA_IMPLEMENTS(cleartty_session_backend, native_ptys, 0u,
    .directory = cleartty_app_session_directory,
    .progress = cleartty_app_session_progress,
    .notification = cleartty_app_session_notification,
    .runtime_threads = cleartty_app_session_runtime_threads, .create = native_pty,
    .close = cleartty_app_session_close, .poll_exit = cleartty_app_session_poll_exit,
    .input_modes = cleartty_app_session_input_modes, .scroll_view = cleartty_app_session_scroll_view,
    .enqueue_input = cleartty_app_session_enqueue_input, .enqueue_paste = cleartty_app_session_enqueue_paste,
    .copy_title = cleartty_app_session_copy_title, .history_info = cleartty_app_session_history_info,
    .service_clipboard = cleartty_app_session_service_clipboard,
    .dimensions = cleartty_app_session_dimensions, .copy_transcript = cleartty_app_session_copy_transcript,
    .selection = cleartty_app_session_selection, .links = cleartty_app_session_links, .ime = cleartty_app_session_ime);

cleartty_session_backend cleartty_native_session_backend(void *context) {
    return native_ptys_as_cleartty_session_backend(context);
}
