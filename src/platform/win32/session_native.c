#include <cleartty/session_native.h>
#include <cleartty/termio.h>

/* Native Session dispatch owns no UI, font or renderer state. */
static gty_status gty_native_pty(void *self, stl_allocator allocator, const gty_session_options *request, gty_termio **out) {
    (void)self;
    if (request == NULL) return GTY_INVALID_ARGUMENT;
    return gty_termio_launch(allocator, request, out);
}
void gty_app_session_close(void *context, gty_termio *io) {
    (void)context; gty_termio_destroy(io);
}
gty_status gty_app_session_poll_exit(void *context, gty_termio *io, uint32_t *out_code) {
    (void)context; return gty_termio_poll_exit(io, out_code);
}
gty_status gty_app_session_input_modes(void *context, gty_termio *io, gty_vt_input_modes *out) {
    (void)context; return gty_termio_input_modes(io, out);
}
gty_status gty_app_session_scroll_view(void *context, gty_termio *io, int64_t rows) {
    (void)context; return gty_termio_scroll_view(io, rows);
}
gty_status gty_app_session_enqueue_input(void *context, gty_termio *io, vstr bytes) {
    (void)context; return gty_termio_enqueue_input(io, (const uint8_t *)bytes.data, bytes.len);
}
gty_status gty_app_session_enqueue_paste(void *context, gty_termio *io, vstr bytes) {
    (void)context; return gty_termio_enqueue_paste(io, (const uint8_t *)bytes.data, bytes.len);
}
gty_status gty_app_session_copy_title(void *context, gty_termio *io, gty_session_title_buffer *buffer) {
    (void)context; return gty_termio_copy_title(io, buffer->data, buffer->capacity, &buffer->length, &buffer->generation);
}
gty_status gty_app_session_service_clipboard(void *context, gty_termio *io, const gty_clipboard_port *port) {
    (void)context; return gty_termio_service_clipboard(io,port);
}
gty_status gty_app_session_history_info(void *context, gty_termio *io, gty_history_info *out) {
    (void)context; return gty_termio_history_info(io, out);
}
gty_status gty_app_session_directory(void *context, gty_termio *io, gty_shell_directory *out) {
    (void)context; return gty_termio_directory(io,out);
}
gty_status gty_app_session_progress(void *context, gty_termio *io, gty_progress *out) {
    (void)context; return gty_termio_progress(io,out);
}
gty_status gty_app_session_notification(void *context,gty_termio *io,gty_notification *out) {
    (void)context; return gty_termio_notification(io,out);
}
gty_status gty_app_session_dimensions(void *context, gty_termio *io, uint32_t *out_rows, uint32_t *out_cols) {
    (void)context; return gty_termio_dimensions(io, out_rows, out_cols);
}
gty_status gty_app_session_copy_transcript(void *context,gty_termio *io,stl_allocator allocator,size_t maximum,gty_owned_bytes *out) {
    (void)context; return gty_termio_copy_transcript(allocator,io,maximum,out);
}
static gty_status gty_native_selection_begin(void *context, gty_termio *io, uint32_t row, uint32_t col, gty_selection_unit unit) {
    (void)context; return gty_termio_selection_begin_unit(io, row, col, unit);
}
static gty_status gty_native_selection_drag(void *context, gty_termio *io, const gty_session_drag_request *request, bool *out) {
    (void)context;
    return gty_termio_selection_drag(io, request->scroll_rows, request->row, request->col, request->finish, out);
}
static gty_status gty_native_selection_end(void *context, gty_termio *io) {
    (void)context; return gty_termio_selection_end(io);
}
static gty_status gty_native_selection_clear(void *context, gty_termio *io, bool *out) {
    (void)context; return gty_termio_selection_clear(io, out);
}
static gty_status gty_native_selection_get(void *context, gty_termio *io, gty_selection *out) {
    (void)context; return gty_termio_selection_get(io, out);
}
static gty_status gty_native_selection_find(void *context, gty_termio *io,
    const gty_session_search_request *request, gty_search_match *out) {
    (void)context;
    return request->regex ? gty_termio_find_regex(io, request->text, request->backwards, request->restart, out) :
        gty_termio_find(io, request->text, request->backwards, request->restart, out);
}
static gty_status gty_native_selection_copy(void *context, gty_termio *io, char *destination, size_t capacity, size_t *out_length) {
    (void)context; return gty_termio_copy_for_clipboard(io, destination, capacity, out_length);
}
static gty_status gty_native_selection_shell(void *context, gty_termio *io, bool output, bool backwards, bool *out) {
    (void)context; return gty_termio_shell_action(io,output,backwards,out);
}
static gty_status gty_native_selection_browse(void *context, gty_termio *io, const gty_browse_request *request, gty_browse_state *out) {
    (void)context; return gty_termio_browse(io,request,out);
}
CMETA_IMPLEMENTS(gty_session_selection_backend, gty_native_selection, 0u,
    .begin = gty_native_selection_begin, .drag = gty_native_selection_drag, .end = gty_native_selection_end,
    .clear = gty_native_selection_clear, .get = gty_native_selection_get, .find = gty_native_selection_find,
    .copy = gty_native_selection_copy, .shell = gty_native_selection_shell, .browse = gty_native_selection_browse);
gty_status gty_app_session_selection(void *context, gty_session_selection_backend *out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    *out = gty_session_selection_backend_bind(context, &gty_native_selection_vtable); return GTY_OK;
}
static gty_status gty_native_link_copy(void *context, gty_termio *io, gty_session_link_buffer *buffer) {
    (void)context;
    return gty_termio_copy_hyperlink(io, buffer->row, buffer->col, buffer->data, buffer->capacity, &buffer->length, &buffer->generation);
}
static gty_status gty_native_link_snapshot(void *context, gty_termio *io, gty_link_snapshot **out) {
    (void)context; return gty_termio_links_snapshot(io, out);
}
static gty_status gty_native_link_current(void *context, gty_termio *io, const gty_link_snapshot *snapshot, size_t index, bool *out) {
    (void)context; return gty_termio_link_current(io, snapshot, index, out);
}
static gty_status gty_native_regex_capture(void *context, gty_termio *io, gty_regex_capture_request *request) {
    (void)context; return gty_termio_regex_capture(io,request);
}
static gty_status gty_native_regex_current(void *context, gty_termio *io, gty_regex_current_request *request) {
    (void)context; return gty_termio_regex_current(io,request);
}
CMETA_IMPLEMENTS(gty_session_links_backend, gty_native_links, 0u,
    .copy = gty_native_link_copy, .snapshot = gty_native_link_snapshot, .current = gty_native_link_current,
    .regex_capture = gty_native_regex_capture, .regex_current = gty_native_regex_current);
gty_status gty_app_session_links(void *context, gty_session_links_backend *out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    *out = gty_session_links_backend_bind(context, &gty_native_links_vtable); return GTY_OK;
}
static gty_status gty_native_ime_preedit(void *context, gty_termio *io, const gty_session_preedit_request *request) {
    (void)context; return gty_termio_preedit(io, request->text, request->attributes, request->units, request->caret);
}
static gty_status gty_native_ime_cursor(void *context, gty_termio *io, uint32_t *out_row, uint32_t *out_col) {
    (void)context; return gty_termio_ime_cursor(io, out_row, out_col);
}
CMETA_IMPLEMENTS(gty_session_ime_backend, gty_native_ime, 0u,
    .preedit = gty_native_ime_preedit, .cursor = gty_native_ime_cursor);
gty_status gty_app_session_ime(void *context, gty_session_ime_backend *out) {
    if (out == NULL) return GTY_INVALID_ARGUMENT;
    *out = gty_session_ime_backend_bind(context, &gty_native_ime_vtable); return GTY_OK;
}
gty_status gty_app_session_runtime_threads(void *context, uint64_t *out_count) {
    (void)context;
    if (out_count == NULL) return GTY_INVALID_ARGUMENT;
    *out_count = GTY_TERMIO_RUNTIME_THREADS; return GTY_OK;
}
CMETA_IMPLEMENTS(gty_session_backend, gty_native_ptys, 0u,
    .directory = gty_app_session_directory,
    .progress = gty_app_session_progress,
    .notification = gty_app_session_notification,
    .runtime_threads = gty_app_session_runtime_threads, .create = gty_native_pty,
    .close = gty_app_session_close, .poll_exit = gty_app_session_poll_exit,
    .input_modes = gty_app_session_input_modes, .scroll_view = gty_app_session_scroll_view,
    .enqueue_input = gty_app_session_enqueue_input, .enqueue_paste = gty_app_session_enqueue_paste,
    .copy_title = gty_app_session_copy_title, .history_info = gty_app_session_history_info,
    .service_clipboard = gty_app_session_service_clipboard,
    .dimensions = gty_app_session_dimensions, .copy_transcript = gty_app_session_copy_transcript,
    .selection = gty_app_session_selection, .links = gty_app_session_links, .ime = gty_app_session_ime);

gty_session_backend gty_native_session_backend(void *context) {
    return gty_session_backend_bind(context, &gty_native_ptys_vtable);
}
