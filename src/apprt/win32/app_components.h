#ifndef CLEARTTY_APP_COMPONENTS_H
#define CLEARTTY_APP_COMPONENTS_H

#include <cleartty/font.h>
#include <cleartty/gl_renderer.h>
#include <cleartty/termio.h>
#include <cleartty/session.h>
#include <cmeta/interface.h>

/* Private process services. Requests borrow through create; Session backend
 * views outlive every Session they create, through all operations and close. The
 * Component graph retains the provider until all surface Sessions are closed. */
typedef struct gty_app_font_request {
    gty_font_source sources[GTY_FONT_CHAIN_MAX];
    size_t source_count;
    gty_font_style_source styles[GTY_FONT_STYLE_COUNT-1];
    gty_font_options options;
    float icon_height_scale;
    gty_font_axes axes;
    uint32_t weight;
    stl_allocator allocator; /* Copied by each constructed font; process outlives all clones. */
} gty_app_font_request;

#define GTY_APP_FONT_METHODS(X, I) \
    X(I, R2, gty_status, create, const gty_app_font_request *, request, gty_font **, out)
#define GTY_APP_RENDER_METHODS(X, I) \
    X(I, R2, gty_status, create, const gty_gl_renderer_config *, config, gty_gl_renderer **, out)
CMETA_INTERFACE(gty_app_font_factory, GTY_APP_FONT_METHODS);
CMETA_INTERFACE(gty_app_render_factory, GTY_APP_RENDER_METHODS);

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

typedef struct gty_app_services {
    gty_app_font_factory fonts;
    gty_app_render_factory renderers;
    gty_session_backend ptys;
} gty_app_services;

typedef struct gty_app_component_host {
    void *context;
    gty_status (*open)(void *context, const gty_app_services *services);
    void (*close)(void *context); /* Accepts partial open; synchronous no-fail cleanup. */
    int (*run)(void *context);
} gty_app_component_host;

typedef struct gty_app_components gty_app_components;

/* Single GUI controller; no live copies. Host and injected views outlive destroy.
 * NULL factories selects native providers; non-NULL must supply all three.
 * Required allocator owns one fixed zeroed root including graph arrays. Its
 * copied context/code outlive destroy, including host close and stopped graph.
 * out initially NULL; occupied output is preserved/rejected. Failure closes
 * partial resources, returns original error and preserves output. Native process
 * must select retained storage: root exists before/after runtime activation. */
gty_status gty_app_components_start(stl_allocator allocator,const gty_app_component_host *host,
    const gty_app_services *factories, gty_app_components **out);
int gty_app_components_run(gty_app_components *components);
/* Requests closure of all host-owned surfaces while the graph remains active
 * until run returns. A native dispatch callback fences immediately and defers
 * owner release until that callback returns; run drains it before returning.
 * Individual WM_CLOSE is handled by the process surface owner. This operation
 * never frees graph storage during a callback. */
void gty_app_components_close_surface(gty_app_components *components);
gty_status gty_app_components_stop(gty_app_components *components);
/* Call after run returns; a running callback still borrows graph storage.
 * Terminates if stop fails; silently abandoning live graph storage is invalid. */
void gty_app_components_destroy(gty_app_components *components);

#endif
