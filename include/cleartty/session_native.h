#ifndef CLEARTTY_SESSION_NATIVE_H
#define CLEARTTY_SESSION_NATIVE_H

#include <cleartty/session.h>

/* Native transport dispatch has no UI or GPU dependency. The host supplies a
 * non-NULL borrowed identity, alive through all Sessions and their synchronous
 * close. The single immutable table is compiled into the selected native
 * transport target (Transport on Windows, PosixTermIO on POSIX). Binding allocates nothing
 * and launches no child. gty_session_create remains the admission owner. */
gty_session_backend gty_native_session_backend(void *context);

/* Native Session backend operations used by the production/injected factories.
 * Provider context is borrowed; close owns only its explicit native IO argument. */
void gty_app_session_close(void *context, gty_termio *io);
gty_status gty_app_session_runtime_threads(void *context, uint64_t *out_count);
gty_status gty_app_session_poll_exit(void *context, gty_termio *io, uint32_t *out_code);
gty_status gty_app_session_input_modes(void *context, gty_termio *io, gty_vt_input_modes *out);
gty_status gty_app_session_scroll_view(void *context, gty_termio *io, int64_t rows);
gty_status gty_app_session_enqueue_input(void *context, gty_termio *io, vstr bytes);
gty_status gty_app_session_enqueue_paste(void *context, gty_termio *io, vstr bytes);
gty_status gty_app_session_copy_title(void *context, gty_termio *io, gty_session_title_buffer *buffer);
gty_status gty_app_session_service_clipboard(void *context, gty_termio *io, const gty_clipboard_port *port);
gty_status gty_app_session_history_info(void *context, gty_termio *io, gty_history_info *out);
gty_status gty_app_session_directory(void *context, gty_termio *io, gty_shell_directory *out);
gty_status gty_app_session_progress(void *context, gty_termio *io, gty_progress *out);
gty_status gty_app_session_notification(void *context,gty_termio *io,gty_notification *out);
gty_status gty_app_session_dimensions(void *context, gty_termio *io, uint32_t *out_rows, uint32_t *out_cols);
gty_status gty_app_session_copy_transcript(void *context,gty_termio *io,stl_allocator allocator,size_t maximum,gty_owned_bytes *out);
/* Required borrowed facet owned by this same provider; no independent close. */
gty_status gty_app_session_selection(void *context, gty_session_selection_backend *out);
gty_status gty_app_session_links(void *context, gty_session_links_backend *out);
gty_status gty_app_session_ime(void *context, gty_session_ime_backend *out);

#endif
