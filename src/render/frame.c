#include <cleartty/render.h>

#include <string.h>

cleartty_status cleartty_frame_build(cleartty_pass *pass, uint32_t clear_rgba, uint32_t glyph_count) {
    if (pass == NULL) return CLEARTTY_INVALID_ARGUMENT;
    *pass = (cleartty_pass){0};
    pass->clear_rgba = clear_rgba;
    pass->step_count = 3u;
    pass->steps[0] = (cleartty_step){CLEARTTY_STEP_BACKGROUND, 0u, 1u};
    pass->steps[1] = (cleartty_step){CLEARTTY_STEP_CELL_BACKGROUND, 0u, 1u};
    pass->steps[2] = (cleartty_step){CLEARTTY_STEP_CELL_TEXT, 0u, glyph_count};
    return CLEARTTY_OK;
}

cleartty_status cleartty_render_frame(const cleartty_render_backend *backend, const cleartty_pass *pass) {
    if (backend == NULL || pass == NULL || backend->context == NULL ||
        backend->begin_frame == NULL || backend->submit == NULL || backend->present == NULL)
        return CLEARTTY_INVALID_ARGUMENT;
    if (!backend->begin_frame(backend->context)) return CLEARTTY_INVALID_STATE;
    backend->submit(backend->context, pass);
    backend->present(backend->context);
    return CLEARTTY_OK;
}

static bool record_begin(void *context) {
    cleartty_recording_backend *recording = (cleartty_recording_backend *)context;
    ++recording->frames_started;
    recording->pass_count = 0u;
    return recording->healthy;
}

static void record_submit(void *context, const cleartty_pass *pass) {
    cleartty_recording_backend *recording = (cleartty_recording_backend *)context;
    if (recording->pass_count < sizeof(recording->passes) / sizeof(recording->passes[0]))
        recording->passes[recording->pass_count++] = *pass;
}

static void record_present(void *context) {
    cleartty_recording_backend *recording = (cleartty_recording_backend *)context;
    ++recording->frames_presented;
}

void cleartty_recording_backend_init(cleartty_recording_backend *recording) {
    if (recording == NULL) return;
    memset(recording, 0, sizeof(*recording));
    recording->healthy = true;
}

cleartty_render_backend cleartty_recording_backend_view(cleartty_recording_backend *recording) {
    return (cleartty_render_backend){recording, record_begin, record_submit, record_present};
}
