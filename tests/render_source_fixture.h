#ifndef CLEARTTY_RENDER_SOURCE_FIXTURE_H
#define CLEARTTY_RENDER_SOURCE_FIXTURE_H
#include <cmeta/compiler.h>
#include <cleartty/render_scene.h>
#include <cleartty/terminal.h>
#include <string.h>

/* A portable source fixture: no native IO implementation or OS event is linked. */
struct gty_termio {
    gty_terminal terminal;
    size_t dimensions, resizes, metrics, syncs, end_syncs, rebases;
    uint32_t width, height;
    gty_status dimensions_error, resize_error, metrics_error, sync_error, end_sync_error, rebase_error;
};
typedef struct scene_probe { size_t calls; } scene_probe;

static gty_status scene_dimensions(void *context, gty_termio *io, uint32_t *rows, uint32_t *cols) {
    ++((scene_probe *)context)->calls; ++io->dimensions;
    if (io->dimensions_error != GTY_OK) return io->dimensions_error;
    *rows = io->terminal.screen.rows; *cols = io->terminal.screen.cols;
    return GTY_OK;
}
static gty_status scene_resize(void *context, gty_termio *io, uint16_t cols, uint16_t rows) {
    ++((scene_probe *)context)->calls; ++io->resizes;
    if (io->resize_error != GTY_OK) return io->resize_error;
    gty_screen next = {0};
    gty_status status = gty_screen_init(io->terminal.screen._allocator, &next, rows, cols);
    if (status == GTY_OK) status = gty_screen_copy_reflowed(&io->terminal.screen, &next);
    if (status != GTY_OK) { gty_screen_destroy(&next); return status; }
    gty_screen_destroy(&io->terminal.screen); io->terminal.screen = next;
    return GTY_OK;
}
static gty_status scene_metrics(void *context, gty_termio *io, uint32_t width, uint32_t height) {
    ++((scene_probe *)context)->calls; ++io->metrics;
    if (io->metrics_error != GTY_OK) return io->metrics_error;
    io->width = width; io->height = height;
    io->terminal.screen.cell_width = width; io->terminal.screen.cell_height = height;
    return GTY_OK;
}
static gty_status scene_sync(void *context, gty_termio *io, gty_render_state *state, size_t *copied) {
    ++((scene_probe *)context)->calls; ++io->syncs;
    if (io->sync_error != GTY_OK) { *copied = 123u; return io->sync_error; }
    return gty_render_state_sync(state, &io->terminal.screen, copied);
}
static gty_status scene_end_sync(void *context, gty_termio *io) {
    ++((scene_probe *)context)->calls; ++io->end_syncs;
    if (io->end_sync_error != GTY_OK) return io->end_sync_error;
    return gty_screen_set_synchronized_output(&io->terminal.screen,false);
}
static gty_status scene_rebase(void *context, gty_termio *io, const gty_terminal_colors *colors) {
    ++((scene_probe *)context)->calls; ++io->rebases;
    if (io->rebase_error != GTY_OK) return io->rebase_error;
    return gty_screen_rebase_colors(&io->terminal.screen,colors);
}
CMETA_LOCAL const gty_render_source_backend_vtable scene_io_vtable = {
    .implementation = "scene_io", .capabilities = 0u,
    .dimensions = scene_dimensions, .resize = scene_resize,
    .cell_metrics = scene_metrics, .sync = scene_sync, .end_synchronized_output = scene_end_sync,
    .rebase_colors = scene_rebase};

CMETA_LOCAL gty_status scene_feed(gty_termio *io, const char *text) {
    return gty_terminal_feed(&io->terminal, (const uint8_t *)text, strlen(text));
}

#endif
