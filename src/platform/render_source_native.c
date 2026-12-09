#include <cleartty/render_source_native.h>
#include <cleartty/termio.h>

static cleartty_status native_source_dimensions(void *context, cleartty_termio *io, uint32_t *rows, uint32_t *cols) {
    (void)context; return cleartty_termio_dimensions(io, rows, cols);
}
static cleartty_status native_source_resize(void *context, cleartty_termio *io, uint16_t cols, uint16_t rows) {
    (void)context; return cleartty_termio_resize(io, cols, rows);
}
static cleartty_status native_source_metrics(void *context, cleartty_termio *io, uint32_t width, uint32_t height) {
    (void)context; return cleartty_termio_set_cell_metrics(io, width, height);
}
static cleartty_status native_source_sync(void *context, cleartty_termio *io, cleartty_render_state *state, size_t *copied) {
    (void)context; return cleartty_termio_sync_render_state(io, state, copied);
}
static cleartty_status native_source_end_sync(void *context, cleartty_termio *io) {
    (void)context; return cleartty_termio_end_synchronized_output(io);
}
static cleartty_status native_source_rebase(void *context, cleartty_termio *io, const cleartty_terminal_colors *colors) {
    (void)context; return cleartty_termio_rebase_colors(io,colors);
}
CMETA_IMPLEMENTS(cleartty_render_source_backend, native_render_source, 0u,
    .dimensions = native_source_dimensions, .resize = native_source_resize,
    .cell_metrics = native_source_metrics, .sync = native_source_sync,
    .end_synchronized_output = native_source_end_sync, .rebase_colors = native_source_rebase);

cleartty_render_source_backend cleartty_native_render_source_backend(void *context) {
    return native_render_source_as_cleartty_render_source_backend(context);
}
