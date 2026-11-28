#include "app_components.h"
#include "settings.h"
#include "../../common/allocation_internal.h"
#include <stdlib.h>

struct gty_app_components {
    stl_allocator allocator;
    gty_app_component_host host;
    gty_app_services services;
    bool opened, running, closing, stopped;
};

static gty_status gty_native_font(void *self, const gty_app_font_request *request, gty_font **out) {
    (void)self;
    return gty_app_font_create(request,out);
}
static gty_status gty_native_renderer(void *self, const gty_gl_renderer_config *config,
    gty_gl_renderer **out) {
    (void)self;
    return gty_gl_renderer_create(config, out);
}
CMETA_IMPLEMENTS(gty_app_font_factory, gty_native_fonts, 0u, .create = gty_native_font);
CMETA_IMPLEMENTS(gty_app_render_factory, gty_native_renderers, 0u, .create = gty_native_renderer);

gty_status gty_app_components_start(stl_allocator allocator,const gty_app_component_host *host,
    const gty_app_services *factories, gty_app_components **out) {
    if (!gty_allocator_valid(allocator) || out==NULL) return GTY_INVALID_ARGUMENT;
    if (*out!=NULL) return GTY_INVALID_STATE;
    if (host == NULL || host->open == NULL || host->close == NULL || host->run == NULL ||
        (factories != NULL && (!gty_app_font_factory_valid(&factories->fonts) ||
        !gty_app_render_factory_valid(&factories->renderers) || !gty_session_backend_valid(&factories->ptys))))
        return GTY_INVALID_ARGUMENT;
    void *storage=NULL; size_t bytes=0u;
    gty_status status=gty_array_allocate(allocator,1u,sizeof(gty_app_components),&storage,&bytes);
    if (status!=GTY_OK) return status;
    gty_app_components *r=storage;
    r->allocator=allocator;
    r->host=*host;
    r->services=factories != NULL ? *factories : (gty_app_services){
        gty_app_font_factory_bind(r, &gty_native_fonts_vtable),
        gty_app_render_factory_bind(r, &gty_native_renderers_vtable),
        gty_native_session_backend(r)};
    /* These are fixed, linked providers, not a dynamically resolved graph.
     * An attempted open owes a synchronous close, including on partial failure.
     * The providers and root remain live until that close has returned. */
    r->opened=true;
    status=r->host.open(r->host.context,&r->services);
    if (status!=GTY_OK) {
        gty_app_components_close_surface(r);
        allocator.deallocate(allocator.context,r,sizeof(*r));
        return status;
    }
    *out=r;
    return GTY_OK;
}

int gty_app_components_run(gty_app_components *r) {
    if (r==NULL || !r->opened || r->running || r->closing || r->stopped) return 1;
    r->running=true;
    int result=r->host.run(r->host.context);
    r->running=false;
    return result;
}

void gty_app_components_close_surface(gty_app_components *r) {
    if (r==NULL || !r->opened) return;
    r->opened=false; /* Withdraw admission before native close callbacks. */
    r->closing=true;
    r->host.close(r->host.context);
    r->closing=false;
}

gty_status gty_app_components_stop(gty_app_components *r) {
    if (r==NULL) return GTY_INVALID_ARGUMENT;
    if (r->running || r->closing) return GTY_INVALID_STATE;
    if (r->stopped) return GTY_OK;
    gty_app_components_close_surface(r);
    r->services=(gty_app_services){0};
    r->stopped=true;
    return GTY_OK;
}

void gty_app_components_destroy(gty_app_components *r) {
    if (r==NULL) return;
    if (gty_app_components_stop(r)!=GTY_OK) abort(); /* A callback still borrows the root. */
    stl_allocator allocator=r->allocator;
    allocator.deallocate(allocator.context,r,sizeof(*r));
}
