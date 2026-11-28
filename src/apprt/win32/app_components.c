#include "app_components.h"
#include "settings.h"
#include "../../common/allocation_internal.h"
#include <cmeta/data_reflect.h>
#include <cmeta/object_interface.h>
#include <salts/component.h>
#include <stdlib.h>

#define GTY_SURFACE_METHODS(X, I) \
    X(I, R0, gty_status, open, _) \
    X(I, V0, void, close, _)
#define GTY_LOOP_METHODS(X, I) X(I, R0, int, run, _)
CMETA_INTERFACE(gty_app_surface_factory, GTY_SURFACE_METHODS);
CMETA_INTERFACE(gty_app_loop, GTY_LOOP_METHODS);
CMETA_OBJECT_INTERFACE_ADAPTER(gty_app_font_factory);
CMETA_OBJECT_INTERFACE_ADAPTER(gty_app_render_factory);
CMETA_OBJECT_INTERFACE_ADAPTER(gty_session_backend);
CMETA_OBJECT_INTERFACE_ADAPTER(gty_app_surface_factory);
CMETA_OBJECT_INTERFACE_ADAPTER(gty_app_loop);

cmeta_component(ClearTTYFontRegistry, cmeta_provides(gty_app_font_factory));
cmeta_component(ClearTTYRendererGl, cmeta_provides(gty_app_render_factory));
cmeta_component(ClearTTYPtyConPty, cmeta_provides(gty_session_backend));
cmeta_component(ClearTTYSurfaceHost, cmeta_provides(gty_app_surface_factory)
    cmeta_requires(gty_app_font_factory) cmeta_requires(gty_app_render_factory)
    cmeta_requires(gty_session_backend));
cmeta_component(ClearTTYAppWin32, cmeta_provides(gty_app_loop)
    cmeta_requires(gty_app_surface_factory));

enum { GTY_PROCESS_FONTS, GTY_PROCESS_RENDERER, GTY_PROCESS_PTY,
       GTY_PROCESS_SURFACE, GTY_PROCESS_APP, GTY_PROCESS_COUNT, GTY_PROCESS_EDGES = 4 };

typedef struct gty_process_node {
    int kind;
    gty_app_components *runtime;
} gty_process_node;
cmeta_reflect_data(gty_process_node, "cleartty.PrivateProcessNode", cmeta_field(int, kind));

struct gty_app_components {
    stl_allocator allocator;
    salts_component_context graph;
    salts_component_provider_binding providers[GTY_PROCESS_COUNT];
    salts_component_deployment deployments[GTY_PROCESS_COUNT];
    salts_component_instance instances[GTY_PROCESS_COUNT];
    salts_component_dependency dependencies[GTY_PROCESS_EDGES];
    size_t order[GTY_PROCESS_COUNT];
    gty_process_node nodes[GTY_PROCESS_COUNT];
    cmeta_object_interface_provider projections[GTY_PROCESS_COUNT];
    cmeta_object_lifecycle app_lifetime;
    gty_app_component_host host;
    gty_app_services factories, services;
    gty_app_surface_factory surface;
    gty_app_loop loop;
    gty_status native_status;
    bool opened, running;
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
static gty_status gty_surface_open(void *self) {
    gty_app_components *runtime = self;
    if (runtime->opened) return GTY_INVALID_STATE;
    /* A failed open still owes partial cleanup; finalizer covers activate failure. */
    runtime->opened = true;
    runtime->native_status = runtime->host.open(runtime->host.context, &runtime->services);
    return runtime->native_status;
}
static void gty_surface_close(void *self) {
    gty_app_components *runtime = self;
    if (!runtime->opened) return;
    runtime->opened = false; /* Withdraw admission before reentrant window destruction. */
    runtime->host.close(runtime->host.context);
}
static int gty_loop_run(void *self) {
    gty_app_components *runtime = self;
    return runtime->host.run(runtime->host.context);
}
CMETA_IMPLEMENTS(gty_app_surface_factory, gty_surface, 0u,
    .open = gty_surface_open, .close = gty_surface_close);
CMETA_IMPLEMENTS(gty_app_loop, gty_loop, 0u, .run = gty_loop_run);

static cmeta_status gty_process_project(void *context, const cmeta_object_ref *object,
    const cmeta_interface_desc *expected, cmeta_interface_projection *out) {
    gty_process_node *node = context;
    gty_app_components *r = node->runtime;
    if (object == NULL || object->object != node || out == NULL) return CMETA_INVALID_ARGUMENT;
    out->size = sizeof(*out);
    out->interface = expected;
    switch (node->kind) {
    case GTY_PROCESS_FONTS:
        if (!cmeta_interface_desc_equal(expected, gty_app_font_factory_interface())) return CMETA_TRAIT_MISSING;
        out->self = r->factories.fonts.self; out->dispatch = r->factories.fonts.vtable; break;
    case GTY_PROCESS_RENDERER:
        if (!cmeta_interface_desc_equal(expected, gty_app_render_factory_interface())) return CMETA_TRAIT_MISSING;
        out->self = r->factories.renderers.self; out->dispatch = r->factories.renderers.vtable; break;
    case GTY_PROCESS_PTY:
        if (!cmeta_interface_desc_equal(expected, gty_session_backend_interface())) return CMETA_TRAIT_MISSING;
        out->self = r->factories.ptys.self; out->dispatch = r->factories.ptys.vtable; break;
    case GTY_PROCESS_SURFACE:
        if (!cmeta_interface_desc_equal(expected, gty_app_surface_factory_interface())) return CMETA_TRAIT_MISSING;
        out->self = r; out->dispatch = &gty_surface_vtable; break;
    case GTY_PROCESS_APP:
        if (!cmeta_interface_desc_equal(expected, gty_app_loop_interface())) return CMETA_TRAIT_MISSING;
        out->self = r; out->dispatch = &gty_loop_vtable; break;
    default: return CMETA_INVALID_ARGUMENT;
    }
    return CMETA_OK;
}

static void gty_process_release(void *context, void *object) {
    gty_app_components *r = context;
    (void)object;
    gty_app_surface_factory_close(&r->surface);
}

static cmeta_status gty_process_create(void *context, const cmeta_data_desc *config,
    const void *value, const salts_component_dependency *dependencies, size_t count,
    cmeta_object_ref *out) {
    gty_process_node *node = context;
    gty_app_components *r = node->runtime;
    const salts_component_dependency *dependency;
    cmeta_status status;
    if (config != NULL || value != NULL) return CMETA_INVALID_ARGUMENT;
    if (node->kind == GTY_PROCESS_SURFACE) {
        if (count != 3u) return CMETA_INVALID_ARGUMENT;
#define GTY_BIND_DEP(Type, destination) \
        if (salts_component_dependency_find(dependencies, count, Type##_interface(), &dependency) != SALTS_COMPONENT_OK) \
            return CMETA_TRAIT_MISSING; \
        status = Type##_borrow_from_object(dependency->provider_instance, dependency->provider_interfaces, destination); \
        if (status != CMETA_OK) return status
        GTY_BIND_DEP(gty_app_font_factory, &r->services.fonts);
        GTY_BIND_DEP(gty_app_render_factory, &r->services.renderers);
        GTY_BIND_DEP(gty_session_backend, &r->services.ptys);
    } else if (node->kind == GTY_PROCESS_APP) {
        if (count != 1u) return CMETA_INVALID_ARGUMENT;
        GTY_BIND_DEP(gty_app_surface_factory, &r->surface);
#undef GTY_BIND_DEP
    } else if (count != 0u) return CMETA_INVALID_ARGUMENT;
    status = cmeta_object_borrow(out, node, &gty_process_node__data_meta, NULL);
    if (status == CMETA_OK && node->kind == GTY_PROCESS_APP)
        status = cmeta_object_take(out, &r->app_lifetime);
    return status;
}

static cmeta_status gty_process_activate(void *context, const cmeta_object_ref *object) {
    gty_process_node *node = context;
    (void)object;
    return gty_app_surface_factory_open(&node->runtime->surface) == GTY_OK ? CMETA_OK : CMETA_CALLBACK_ERROR;
}
static void gty_process_deactivate(void *context, const cmeta_object_ref *object) {
    gty_process_release(((gty_process_node *)context)->runtime, object->object);
}

static gty_status gty_graph_status(salts_component_status status) {
    if (status == SALTS_COMPONENT_OK) return GTY_OK;
    if (status == SALTS_COMPONENT_INVALID_ARGUMENT) return GTY_INVALID_ARGUMENT;
    if (status == SALTS_COMPONENT_CAPACITY_EXCEEDED) return GTY_CAPACITY_EXCEEDED;
    if (status == SALTS_COMPONENT_INVALID_STATE) return GTY_INVALID_STATE;
    return GTY_DEPENDENCY_ERROR;
}

static void gty_app_components_discard(gty_app_components *runtime) {
    /* Failed start has already rolled back owned ObjectRefs. Only ACTIVE owns
     * a graph stop obligation; stopping FAILED is not a valid cleanup action. */
    switch (runtime->graph.state) {
    case SALTS_COMPONENT_CONTEXT_ACTIVE:
        if (salts_component_context_stop(&runtime->graph) != SALTS_COMPONENT_OK) abort();
        break;
    case SALTS_COMPONENT_CONTEXT_ZERO:
    case SALTS_COMPONENT_CONTEXT_READY:
    case SALTS_COMPONENT_CONTEXT_RESOLVED:
    case SALTS_COMPONENT_CONTEXT_FAILED:
    case SALTS_COMPONENT_CONTEXT_STOPPED: break;
    default: abort();
    }
    stl_allocator allocator=runtime->allocator;
    allocator.deallocate(allocator.context,runtime,sizeof(*runtime));
}

gty_status gty_app_components_start(stl_allocator allocator,const gty_app_component_host *host,
    const gty_app_services *factories, gty_app_components **out) {
    const cmeta_component_desc *metadata[GTY_PROCESS_COUNT] = {
        cmeta_component_meta(ClearTTYFontRegistry), cmeta_component_meta(ClearTTYRendererGl),
        cmeta_component_meta(ClearTTYPtyConPty), cmeta_component_meta(ClearTTYSurfaceHost),
        cmeta_component_meta(ClearTTYAppWin32)
    };
    gty_app_components *r;
    salts_component_status status;
    salts_component_service loop = {0};
    size_t index;
    if (!gty_allocator_valid(allocator) || out==NULL) return GTY_INVALID_ARGUMENT;
    if (*out!=NULL) return GTY_INVALID_STATE;
    if (host == NULL || host->open == NULL || host->close == NULL || host->run == NULL ||
        (factories != NULL && (!gty_app_font_factory_valid(&factories->fonts) ||
        !gty_app_render_factory_valid(&factories->renderers) || !gty_session_backend_valid(&factories->ptys))))
        return GTY_INVALID_ARGUMENT;
    void *storage=NULL; size_t bytes=0u;
    gty_status allocated=gty_array_allocate(allocator,1u,sizeof(*r),&storage,&bytes);
    if (allocated!=GTY_OK) return allocated;
    r=storage; r->allocator=allocator;
    r->host = *host;
    r->graph = (salts_component_context)SALTS_COMPONENT_CONTEXT_INIT;
    r->app_lifetime = (cmeta_object_lifecycle){sizeof(cmeta_object_lifecycle), r, NULL, NULL, gty_process_release};
    r->factories = factories != NULL ? *factories : (gty_app_services){
        gty_app_font_factory_bind(r, &gty_native_fonts_vtable),
        gty_app_render_factory_bind(r, &gty_native_renderers_vtable),
        gty_native_session_backend(r)};
    for (index = 0u; index < GTY_PROCESS_COUNT; ++index) {
        r->nodes[index] = (gty_process_node){(int)index, r};
        r->projections[index] = (cmeta_object_interface_provider){
            sizeof(cmeta_object_interface_provider), &r->nodes[index], gty_process_project};
        r->providers[index] = (salts_component_provider_binding){
            sizeof(salts_component_provider_binding), SALTS_COMPONENT_PROVIDER_BINDING_ABI_VERSION,
            metadata[index], &r->nodes[index], &r->projections[index], gty_process_create,
            index == GTY_PROCESS_APP ? gty_process_activate : NULL,
            index == GTY_PROCESS_APP ? gty_process_deactivate : NULL};
        r->deployments[index] = (salts_component_deployment){&r->providers[index], NULL, NULL};
    }
    status = salts_component_context_init(&r->graph, r->deployments, GTY_PROCESS_COUNT, NULL, 0u,
        r->instances, GTY_PROCESS_COUNT, r->dependencies, GTY_PROCESS_EDGES, r->order, GTY_PROCESS_COUNT);
    if (status == SALTS_COMPONENT_OK) status = salts_component_context_resolve(&r->graph);
    if (status == SALTS_COMPONENT_OK) status = salts_component_context_start(&r->graph);
    if (status == SALTS_COMPONENT_OK)
        status = salts_component_context_find_service(&r->graph, gty_app_loop_interface(), &loop);
    if (status != SALTS_COMPONENT_OK) {
        gty_status error = r->native_status != GTY_OK ? r->native_status : gty_graph_status(status);
        gty_app_components_discard(r);
        return error;
    }
    if (gty_app_loop_borrow_from_object(loop.object, loop.interfaces, &r->loop) != CMETA_OK) {
        gty_app_components_discard(r);
        return GTY_DEPENDENCY_ERROR;
    }
    *out = r;
    return GTY_OK;
}

int gty_app_components_run(gty_app_components *r) {
    int result;
    if (r == NULL || r->graph.state != SALTS_COMPONENT_CONTEXT_ACTIVE || !r->opened || r->running) return 1;
    r->running = true;
    result = gty_app_loop_run(&r->loop);
    r->running = false;
    return result;
}
void gty_app_components_close_surface(gty_app_components *r) {
    if (r != NULL && r->opened) gty_app_surface_factory_close(&r->surface);
}
gty_status gty_app_components_stop(gty_app_components *r) {
    salts_component_status status;
    if (r == NULL) return GTY_INVALID_ARGUMENT;
    if (r->running) return GTY_INVALID_STATE;
    if (r->graph.state == SALTS_COMPONENT_CONTEXT_STOPPED) return GTY_OK;
    status = salts_component_context_stop(&r->graph);
    if (status == SALTS_COMPONENT_OK) {
        r->loop = gty_app_loop_bind(NULL, NULL);
        r->services = (gty_app_services){0};
    }
    return gty_graph_status(status);
}
void gty_app_components_destroy(gty_app_components *r) {
    if (r == NULL) return;
    if (gty_app_components_stop(r) != GTY_OK) abort(); /* Never abandon a live graph borrow. */
    stl_allocator allocator=r->allocator;
    allocator.deallocate(allocator.context,r,sizeof(*r));
}
