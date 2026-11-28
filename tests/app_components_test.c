#include "../src/apprt/win32/app_components.h"
#include <tinytest.h>
#include "allocation_fixture.h"

typedef struct process_fixture {
    gty_app_components *runtime;
    gty_app_services services;
    allocation_probe memory;
    bool root_live;
    unsigned opens, closes, runs, creates;
    bool fail_open, close_during_run, reenter_close;
    gty_status stop_in_run, stop_in_close;
    int run_in_close;
} process_fixture;

static gty_status fixture_font(void *self, const gty_app_font_request *request, gty_font **out) {
    process_fixture *f = self;
    if (request == NULL || out == NULL) return GTY_INVALID_ARGUMENT;
    ++f->creates;
    *out = NULL;
    return GTY_CAPACITY_EXCEEDED;
}
static gty_status fixture_renderer(void *self, const gty_gl_renderer_config *config, gty_gl_renderer **out) {
    (void)self; (void)config;
    *out = NULL; return GTY_OUT_OF_MEMORY;
}
static gty_status fixture_pty(void *self, stl_allocator allocator, const gty_session_options *request, gty_termio **out) {
    (void)self; (void)allocator; (void)request;
    *out = NULL; return GTY_IO_ERROR;
}
CMETA_IMPLEMENTS(gty_app_font_factory, fixture_fonts, 0u, .create = fixture_font);
CMETA_IMPLEMENTS(gty_app_render_factory, fixture_renderers, 0u, .create = fixture_renderer);
CMETA_IMPLEMENTS(gty_session_backend, fixture_ptys, 0u, .runtime_threads = gty_app_session_runtime_threads, .create = fixture_pty,
    .directory = gty_app_session_directory,
    .progress = gty_app_session_progress,
    .notification = gty_app_session_notification,
    .close = gty_app_session_close, .poll_exit = gty_app_session_poll_exit,
    .input_modes = gty_app_session_input_modes, .scroll_view = gty_app_session_scroll_view,
    .enqueue_input = gty_app_session_enqueue_input, .enqueue_paste = gty_app_session_enqueue_paste,
    .copy_title = gty_app_session_copy_title, .history_info = gty_app_session_history_info,
    .service_clipboard = gty_app_session_service_clipboard,
    .dimensions = gty_app_session_dimensions, .copy_transcript = gty_app_session_copy_transcript,
    .selection = gty_app_session_selection, .links = gty_app_session_links, .ime = gty_app_session_ime);

static gty_status fixture_open(void *context, const gty_app_services *services) {
    process_fixture *f = context;
    ++f->opens; f->root_live=f->root_live && f->memory.live==1u;
    f->services = *services;
    return f->fail_open ? GTY_IO_ERROR : GTY_OK;
}
static void fixture_close(void *context) {
    process_fixture *f = context;
    const gty_app_font_request request = {0};
    gty_font *out = NULL;
    ++f->closes; f->root_live=f->root_live && f->memory.live==1u;
    /* A close callback still borrows the root and its services. */
    if (f->reenter_close) {
        f->stop_in_close=gty_app_components_stop(f->runtime);
        f->run_in_close=gty_app_components_run(f->runtime);
        gty_app_components_close_surface(f->runtime);
    }
    if (gty_app_font_factory_create(&f->services.fonts, &request, &out) != GTY_CAPACITY_EXCEEDED)
        f->creates += 100u;
}
static int fixture_run(void *context) {
    process_fixture *f = context;
    ++f->runs;
    f->stop_in_run = gty_app_components_stop(f->runtime);
    if (f->close_during_run) {
        gty_app_components_close_surface(f->runtime);
        gty_app_components_close_surface(f->runtime);
    }
    return 37;
}

suite("production linked process service root") {
    static process_fixture f;
    static gty_app_component_host host;
    static gty_app_services factories;

    before_each() {
        f=(process_fixture){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY},.root_live=true};
        host = (gty_app_component_host){&f, fixture_open, fixture_close, fixture_run};
        factories = (gty_app_services){
            gty_app_font_factory_bind(&f, &fixture_fonts_vtable),
            gty_app_render_factory_bind(&f, &fixture_renderers_vtable),
            gty_session_backend_bind(&f, &fixture_ptys_vtable)};
    }
    after_each() {
        gty_app_components_destroy(f.runtime); f.runtime=NULL;
        check_true(f.root_live); check_equal(f.memory.used,(size_t)0u); check_equal(f.memory.live,(size_t)0u);
    }

    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates root allocation refusal before host admission capacity=%u",capacity) {
        f.memory.fail_at=1u; f.memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host,&factories,&f.runtime),capacity?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_null(f.runtime); check_equal(f.memory.calls,(size_t)1u); check_equal(f.opens,0u); check_equal(f.closes,0u);
    }
    }
    it("copies the root descriptor and holds the same allocation through run stop and host release") {
        stl_allocator allocator=allocation_probe_allocator(&f.memory);
        check_equal(gty_app_components_start(allocator,&host,&factories,&f.runtime),GTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate); size_t bytes=f.memory.used;
        check_greater(bytes,(size_t)0u); check_equal(f.memory.calls,(size_t)1u);
        check_equal(gty_app_components_run(f.runtime),37); check_equal(f.stop_in_run,GTY_INVALID_STATE);
        check_equal(gty_app_components_stop(f.runtime),GTY_OK); check_equal(f.closes,1u);
        check_equal(f.memory.used,bytes); check_equal(f.memory.live,(size_t)1u); check_true(f.root_live);
        gty_app_components_destroy(f.runtime); f.runtime=NULL; check_equal(f.memory.used,(size_t)0u);
    }
    it("preserves an occupied root instead of overwriting its only owner") {
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host,&factories,&f.runtime),GTY_OK);
        gty_app_components *before=f.runtime; size_t calls=f.memory.calls;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host,&factories,&f.runtime),GTY_INVALID_STATE);
        check_true(f.runtime==before); check_equal(f.memory.calls,calls); check_equal(f.opens,1u); check_equal(f.closes,0u);
    }
    for (unsigned fits=0u;fits<2u;++fits) {
    it("admits the exact native service root extent fits=%u",fits) {
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host,&factories,&f.runtime),GTY_OK);
        size_t bytes=f.memory.used; gty_app_components_destroy(f.runtime); f.runtime=NULL;
        check_equal(f.memory.used,(size_t)0u); f.memory.limit=bytes-(fits?0u:1u);
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host,&factories,&f.runtime),fits?GTY_OK:GTY_CAPACITY_EXCEEDED);
        if (fits) check_equal(f.memory.used,bytes); else check_null(f.runtime);
    }
    }
    it("requires complete explicit allocation before opening the host") {
        stl_allocator invalid[]={{0},{&f.memory,allocation_probe_allocate,NULL},{&f.memory,NULL,allocation_probe_deallocate}};
        for (size_t i=0u;i<sizeof(invalid)/sizeof(*invalid);++i)
            check_equal(gty_app_components_start(invalid[i],&host,&factories,&f.runtime),GTY_INVALID_ARGUMENT);
        check_null(f.runtime); check_equal(f.memory.calls,(size_t)0u); check_equal(f.opens,0u); check_equal(f.closes,0u);
    }
    it("binds factories once and preserves concrete errors and loop results") {
        const gty_app_font_request font_request = {0};
        const gty_session_options pty_request = {0};
        gty_gl_renderer_config config = {0};
        gty_font *font = NULL;
        gty_gl_renderer *renderer = NULL;
        gty_termio *pty = NULL;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host, &factories, &f.runtime), GTY_OK);
        check_equal(f.opens, 1u);
        check_equal(gty_app_font_factory_create(&f.services.fonts, &font_request, &font), GTY_CAPACITY_EXCEEDED);
        check_equal(gty_app_render_factory_create(&f.services.renderers, &config, &renderer), GTY_OUT_OF_MEMORY);
        check_equal(gty_session_backend_create(&f.services.ptys, gty_heap_allocator(), &pty_request, &pty), GTY_IO_ERROR);
        check_equal(gty_app_components_run(f.runtime), 37);
        check_equal(f.stop_in_run, GTY_INVALID_STATE);
        check_equal(f.closes, 0u);
        check_equal(gty_app_components_stop(f.runtime), GTY_OK);
        check_equal(gty_app_components_stop(f.runtime), GTY_OK);
        check_equal(f.closes, 1u);
        check_equal(f.creates, 2u);
        check_equal(gty_app_components_run(f.runtime), 1);
    }
    it("closes a partial activation before returning the original error") {
        f.fail_open = true;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host, &factories, &f.runtime), GTY_IO_ERROR);
        check_null(f.runtime);
        check_equal(f.opens, 1u);
        check_equal(f.closes, 1u);
        check_equal(f.creates, 1u);
    }
    it("permits window closure during run without destroying borrowed root storage") {
        f.close_during_run = true;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host, &factories, &f.runtime), GTY_OK);
        check_equal(gty_app_components_run(f.runtime), 37);
        check_equal(f.closes, 1u);
        check_equal(f.creates, 1u);
        check_equal(gty_app_components_run(f.runtime), 1);
        check_equal(gty_app_components_stop(f.runtime), GTY_OK);
        check_equal(f.closes, 1u);
    }
    it("rejects stop and run during close without releasing the borrowed root") {
        f.reenter_close=true;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host,&factories,&f.runtime),GTY_OK);
        check_equal(gty_app_components_stop(f.runtime),GTY_OK);
        check_equal(f.stop_in_close,GTY_INVALID_STATE);
        check_equal(f.run_in_close,1);
        check_equal(f.closes,1u);
        check_equal(f.creates,1u);
        check_equal(f.memory.live,(size_t)1u);
        check_equal(gty_app_components_stop(f.runtime),GTY_OK);
        check_equal(f.closes,1u);
    }
    it("rejects incomplete injection without opening any native resource") {
        factories.ptys = gty_session_backend_bind(NULL, NULL);
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host, &factories, &f.runtime), GTY_INVALID_ARGUMENT);
        check_null(f.runtime);
        check_equal(f.opens, 0u);
        check_equal(f.closes, 0u);
        check_equal(gty_app_components_run(NULL), 1);
        check_equal(gty_app_components_stop(NULL), GTY_INVALID_ARGUMENT);
    }
    it("rejects a Session provider missing a metadata or input operation before activation") {
        gty_session_backend_vtable missing = fixture_ptys_vtable; missing.copy_title = NULL;
        factories.ptys = gty_session_backend_bind(&f, &missing);
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host, &factories, &f.runtime), GTY_INVALID_ARGUMENT);
        missing = fixture_ptys_vtable; missing.enqueue_input = NULL;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host, &factories, &f.runtime), GTY_INVALID_ARGUMENT);
        missing = fixture_ptys_vtable; missing.selection = NULL;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host, &factories, &f.runtime), GTY_INVALID_ARGUMENT);
        missing = fixture_ptys_vtable; missing.links = NULL;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host, &factories, &f.runtime), GTY_INVALID_ARGUMENT);
        missing = fixture_ptys_vtable; missing.ime = NULL;
        check_equal(gty_app_components_start(allocation_probe_allocator(&f.memory),&host, &factories, &f.runtime), GTY_INVALID_ARGUMENT);
        check_null(f.runtime); check_equal(f.opens, 0u); check_equal(f.closes, 0u); check_equal(f.creates, 0u);
    }
}
