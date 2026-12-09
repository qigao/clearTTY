#ifndef CLEARTTY_SESSION_NATIVE_H
#define CLEARTTY_SESSION_NATIVE_H

#include <cleartty/session.h>

/* Native transport dispatch has no UI or GPU dependency. The host supplies a
 * non-NULL borrowed identity, alive through all Sessions and their synchronous
 * close. The single immutable table is compiled into the selected native
 * transport target (Transport on Windows, PosixTermIO on POSIX). Binding allocates nothing
 * and launches no child. cleartty_session_create remains the admission owner. */
cleartty_session_backend cleartty_native_session_backend(void *context);

/* Native Session backend operations used by the production/injected factories.
 * Provider context is borrowed; close owns only its explicit native IO argument. */
void cleartty_app_session_close(void *context, cleartty_termio *io);
cleartty_status cleartty_app_session_runtime_threads(void *context, uint64_t *out_count);
cleartty_status cleartty_app_session_poll_exit(void *context, cleartty_termio *io, uint32_t *out_code);
cleartty_status cleartty_app_session_input_modes(void *context, cleartty_termio *io, cleartty_vt_input_modes *out);
cleartty_status cleartty_app_session_scroll_view(void *context, cleartty_termio *io, int64_t rows);
cleartty_status cleartty_app_session_enqueue_input(void *context, cleartty_termio *io, vstr bytes);
cleartty_status cleartty_app_session_enqueue_paste(void *context, cleartty_termio *io, vstr bytes);
cleartty_status cleartty_app_session_copy_title(void *context, cleartty_termio *io, cleartty_session_title_buffer *buffer);
cleartty_status cleartty_app_session_service_clipboard(void *context, cleartty_termio *io, const cleartty_clipboard_port *port);
cleartty_status cleartty_app_session_history_info(void *context, cleartty_termio *io, cleartty_history_info *out);
cleartty_status cleartty_app_session_directory(void *context, cleartty_termio *io, cleartty_shell_directory *out);
cleartty_status cleartty_app_session_progress(void *context, cleartty_termio *io, cleartty_progress *out);
cleartty_status cleartty_app_session_notification(void *context,cleartty_termio *io,cleartty_notification *out);
cleartty_status cleartty_app_session_dimensions(void *context, cleartty_termio *io, uint32_t *out_rows, uint32_t *out_cols);
cleartty_status cleartty_app_session_copy_transcript(void *context,cleartty_termio *io,stl_allocator allocator,size_t maximum,cleartty_owned_bytes *out);
/* Required borrowed facet owned by this same provider; no independent close. */
cleartty_status cleartty_app_session_selection(void *context, cleartty_session_selection_backend *out);
cleartty_status cleartty_app_session_links(void *context, cleartty_session_links_backend *out);
cleartty_status cleartty_app_session_ime(void *context, cleartty_session_ime_backend *out);

#endif
