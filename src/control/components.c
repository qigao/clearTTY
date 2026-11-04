#include <cleartty/control.h>
#include "config_meta.h"
#include "../common/allocation_internal.h"

#include <cmeta/object_interface.h>
#include <salts/component.h>

#include <stdlib.h>

cmeta_component_configured(ClearTTYRecordingRenderer,
    &gty_renderer_config__data_meta,
    cmeta_provides(gty_render_service));

typedef struct gty_renderer_provider_state {
    gty_recording_backend *recording;
    gty_render_backend backend;
    int token;
    bool active;
} gty_renderer_provider_state;

struct gty_control_runtime {
    stl_allocator allocator;
    gty_renderer_config config;
    gty_renderer_provider_state provider_state;
    cmeta_object_interface_provider interfaces;
    salts_component_provider_binding provider;
    salts_component_deployment deployment;
    salts_component_instance instance;
    size_t activation_order[1];
    salts_component_context context;
    gty_render_service service;
};

static bool gty_service_begin_frame(void *self) {
    gty_renderer_provider_state *state = (gty_renderer_provider_state *)self;
    return state->active && state->backend.begin_frame(state->backend.context);
}

static void gty_service_submit(void *self, const gty_pass *pass) {
    gty_renderer_provider_state *state = (gty_renderer_provider_state *)self;
    if (state->active && pass != NULL) state->backend.submit(state->backend.context, pass);
}

static void gty_service_present(void *self) {
    gty_renderer_provider_state *state = (gty_renderer_provider_state *)self;
    if (state->active) state->backend.present(state->backend.context);
}

CMETA_IMPLEMENTS(gty_render_service, gty_recording_service_impl, 0u,
    .begin_frame = gty_service_begin_frame,
    .submit = gty_service_submit,
    .present = gty_service_present);

CMETA_OBJECT_INTERFACE_ADAPTER(gty_render_service);

static cmeta_status gty_project_interface(void *context,
    const cmeta_object_ref *object, const cmeta_interface_desc *expected,
    cmeta_interface_projection *out) {
    (void)object;
    if (context == NULL || out == NULL ||
        !cmeta_interface_desc_equal(expected, gty_render_service_interface()))
        return CMETA_TRAIT_MISSING;
    out->size = sizeof(*out);
    out->interface = gty_render_service_interface();
    out->self = context;
    out->dispatch = &gty_recording_service_impl_vtable;
    return CMETA_OK;
}

static cmeta_status gty_renderer_create(void *provider_context,
    const cmeta_data_desc *config_data, const void *config_value,
    const salts_component_dependency *dependencies, size_t dependency_count,
    cmeta_object_ref *out_instance) {
    gty_renderer_provider_state *state = (gty_renderer_provider_state *)provider_context;
    (void)dependencies;
    if (state == NULL || out_instance == NULL || dependency_count != 0u ||
        config_value == NULL || !cmeta_data_desc_equal(config_data, gty_renderer_config_data()))
        return CMETA_INVALID_ARGUMENT;
    return cmeta_object_borrow(out_instance, &state->token, &cmeta_data_int, NULL);
}

static cmeta_status gty_renderer_activate(void *provider_context,
                                          const cmeta_object_ref *instance) {
    gty_renderer_provider_state *state = (gty_renderer_provider_state *)provider_context;
    if (state == NULL || !cmeta_object_ref_valid(instance) || state->recording == NULL)
        return CMETA_INVALID_ARGUMENT;
    state->active = true;
    return CMETA_OK;
}

static void gty_renderer_deactivate(void *provider_context,
                                    const cmeta_object_ref *instance) {
    gty_renderer_provider_state *state = (gty_renderer_provider_state *)provider_context;
    (void)instance;
    if (state != NULL) state->active = false;
}

static gty_status gty_component_status(salts_component_status status) {
    if (status == SALTS_COMPONENT_OK) return GTY_OK;
    if (status == SALTS_COMPONENT_INVALID_ARGUMENT) return GTY_INVALID_ARGUMENT;
    if (status == SALTS_COMPONENT_CAPACITY_EXCEEDED) return GTY_CAPACITY_EXCEEDED;
    if (status == SALTS_COMPONENT_INVALID_STATE) return GTY_INVALID_STATE;
    return GTY_DEPENDENCY_ERROR;
}

/* Failed start already rolls back instances. ACTIVE alone owns stop before
 * unpublished root cleanup; no service view has escaped constructor yet. */
static void gty_control_discard(gty_control_runtime *runtime) {
    if (runtime->context.state==SALTS_COMPONENT_CONTEXT_ACTIVE &&
        salts_component_context_stop(&runtime->context)!=SALTS_COMPONENT_OK) abort();
    stl_allocator allocator=runtime->allocator;
    allocator.deallocate(allocator.context,runtime,sizeof(*runtime));
}

gty_control_runtime *gty_control_create(stl_allocator allocator,gty_recording_backend *backend,
                                        const gty_renderer_config *config,
                                        gty_status *out_status) {
    gty_control_runtime *runtime;
    salts_component_service service = {0};
    salts_component_status status;
    cmeta_status bind_status;
    if (out_status == NULL) return NULL;
    *out_status = GTY_INVALID_ARGUMENT;
    if (!gty_allocator_valid(allocator) || backend==NULL || config==NULL) return NULL;
    void *storage=NULL; size_t bytes=0u;
    *out_status=gty_array_allocate(allocator,1u,sizeof(*runtime),&storage,&bytes);
    if (*out_status!=GTY_OK) return NULL;
    runtime=storage; runtime->allocator=allocator;
    runtime->config = *config;
    runtime->provider_state.recording = backend;
    runtime->provider_state.backend = gty_recording_backend_view(backend);
    runtime->provider_state.token = 1;
    runtime->interfaces = (cmeta_object_interface_provider){
        sizeof(cmeta_object_interface_provider), &runtime->provider_state, gty_project_interface
    };
    runtime->provider = (salts_component_provider_binding){
        sizeof(salts_component_provider_binding), SALTS_COMPONENT_PROVIDER_BINDING_ABI_VERSION,
        cmeta_component_meta(ClearTTYRecordingRenderer), &runtime->provider_state,
        &runtime->interfaces, gty_renderer_create, gty_renderer_activate, gty_renderer_deactivate
    };
    runtime->deployment = (salts_component_deployment){
        &runtime->provider, gty_renderer_config_data(), &runtime->config
    };
    runtime->context = (salts_component_context)SALTS_COMPONENT_CONTEXT_INIT;
    status = salts_component_context_init(&runtime->context, &runtime->deployment, 1u,
        NULL, 0u, &runtime->instance, 1u, NULL, 0u, runtime->activation_order, 1u);
    if (status == SALTS_COMPONENT_OK) status = salts_component_context_resolve(&runtime->context);
    if (status == SALTS_COMPONENT_OK) status = salts_component_context_start(&runtime->context);
    if (status == SALTS_COMPONENT_OK)
        status = salts_component_context_find_service(&runtime->context,
            gty_render_service_interface(), &service);
    if (status != SALTS_COMPONENT_OK) {
        *out_status = gty_component_status(status);
        gty_control_discard(runtime);
        return NULL;
    }
    bind_status = gty_render_service_borrow_from_object(service.object, service.interfaces,
                                                         &runtime->service);
    if (bind_status != CMETA_OK) {
        gty_control_discard(runtime);
        *out_status = GTY_DEPENDENCY_ERROR;
        return NULL;
    }
    *out_status = GTY_OK;
    return runtime;
}

gty_render_service *gty_control_render_service(gty_control_runtime *runtime) {
    return runtime == NULL ? NULL : &runtime->service;
}

gty_status gty_control_stop(gty_control_runtime *runtime) {
    salts_component_status status;
    if (runtime == NULL) return GTY_INVALID_ARGUMENT;
    if (runtime->context.state == SALTS_COMPONENT_CONTEXT_STOPPED) return GTY_OK;
    status = salts_component_context_stop(&runtime->context);
    if (status == SALTS_COMPONENT_OK) runtime->service = gty_render_service_bind(NULL, NULL);
    return gty_component_status(status);
}

gty_status gty_control_destroy(gty_control_runtime *runtime) {
    if (runtime==NULL) return GTY_OK;
    gty_status status=gty_control_stop(runtime);
    if (status!=GTY_OK) return status;
    stl_allocator allocator=runtime->allocator;
    allocator.deallocate(allocator.context,runtime,sizeof(*runtime));
    return GTY_OK;
}
