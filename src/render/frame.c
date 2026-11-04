#include <cleartty/render.h>

#include <string.h>

gty_status gty_frame_build(gty_pass *pass, uint32_t clear_rgba, uint32_t glyph_count) {
    if (pass == NULL) return GTY_INVALID_ARGUMENT;
    *pass = (gty_pass){0};
    pass->clear_rgba = clear_rgba;
    pass->step_count = 3u;
    pass->steps[0] = (gty_step){GTY_STEP_BACKGROUND, 0u, 1u};
    pass->steps[1] = (gty_step){GTY_STEP_CELL_BACKGROUND, 0u, 1u};
    pass->steps[2] = (gty_step){GTY_STEP_CELL_TEXT, 0u, glyph_count};
    return GTY_OK;
}

gty_status gty_render_frame(const gty_render_backend *backend, const gty_pass *pass) {
    if (backend == NULL || pass == NULL || backend->context == NULL ||
        backend->begin_frame == NULL || backend->submit == NULL || backend->present == NULL)
        return GTY_INVALID_ARGUMENT;
    if (!backend->begin_frame(backend->context)) return GTY_INVALID_STATE;
    backend->submit(backend->context, pass);
    backend->present(backend->context);
    return GTY_OK;
}

static bool gty_record_begin(void *context) {
    gty_recording_backend *recording = (gty_recording_backend *)context;
    ++recording->frames_started;
    recording->pass_count = 0u;
    return recording->healthy;
}

static void gty_record_submit(void *context, const gty_pass *pass) {
    gty_recording_backend *recording = (gty_recording_backend *)context;
    if (recording->pass_count < sizeof(recording->passes) / sizeof(recording->passes[0]))
        recording->passes[recording->pass_count++] = *pass;
}

static void gty_record_present(void *context) {
    gty_recording_backend *recording = (gty_recording_backend *)context;
    ++recording->frames_presented;
}

void gty_recording_backend_init(gty_recording_backend *recording) {
    if (recording == NULL) return;
    memset(recording, 0, sizeof(*recording));
    recording->healthy = true;
}

gty_render_backend gty_recording_backend_view(gty_recording_backend *recording) {
    return (gty_render_backend){recording, gty_record_begin, gty_record_submit, gty_record_present};
}
