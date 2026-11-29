#include <cleartty/render_source_native.h>
#include <cleartty/termio.h>

static gty_status gty_native_source_dimensions(void *context, gty_termio *io, uint32_t *rows, uint32_t *cols) {
    (void)context; return gty_termio_dimensions(io, rows, cols);
}
static gty_status gty_native_source_resize(void *context, gty_termio *io, uint16_t cols, uint16_t rows) {
    (void)context; return gty_termio_resize(io, cols, rows);
}
static gty_status gty_native_source_metrics(void *context, gty_termio *io, uint32_t width, uint32_t height) {
    (void)context; return gty_termio_set_cell_metrics(io, width, height);
}
static gty_status gty_native_source_sync(void *context, gty_termio *io, gty_render_state *state, size_t *copied) {
    (void)context; return gty_termio_sync_render_state(io, state, copied);
}
static gty_status gty_native_source_end_sync(void *context, gty_termio *io) {
    (void)context; return gty_termio_end_synchronized_output(io);
}
static gty_status gty_native_source_rebase(void *context, gty_termio *io, const gty_terminal_colors *colors) {
    (void)context; return gty_termio_rebase_colors(io,colors);
}
CMETA_IMPLEMENTS(gty_render_source_backend, gty_native_source, 0u,
    .dimensions = gty_native_source_dimensions, .resize = gty_native_source_resize,
    .cell_metrics = gty_native_source_metrics, .sync = gty_native_source_sync,
    .end_synchronized_output = gty_native_source_end_sync, .rebase_colors = gty_native_source_rebase);

gty_render_source_backend gty_native_render_source_backend(void *context) {
    return gty_native_source_as_gty_render_source_backend(context);
}
