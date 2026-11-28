#include <cleartty/control.h>
#include "../common/allocation_internal.h"

struct gty_control_runtime {
    stl_allocator allocator;
    gty_renderer_config config;
    gty_render_backend backend;
    gty_render_service service;
    bool active;
};

static bool gty_service_begin_frame(void *self) {
    gty_control_runtime *runtime = self;
    return runtime->active && runtime->backend.begin_frame(runtime->backend.context);
}

static void gty_service_submit(void *self, const gty_pass *pass) {
    gty_control_runtime *runtime = self;
    if (runtime->active && pass != NULL) runtime->backend.submit(runtime->backend.context, pass);
}

static void gty_service_present(void *self) {
    gty_control_runtime *runtime = self;
    if (runtime->active) runtime->backend.present(runtime->backend.context);
}

CMETA_IMPLEMENTS(gty_render_service, gty_recording_service_impl, 0u,
    .begin_frame = gty_service_begin_frame,
    .submit = gty_service_submit,
    .present = gty_service_present);

gty_control_runtime *gty_control_create(stl_allocator allocator,gty_recording_backend *backend,
                                        const gty_renderer_config *config,
                                        gty_status *out_status) {
    if (out_status == NULL) return NULL;
    *out_status = GTY_INVALID_ARGUMENT;
    if (!gty_allocator_valid(allocator) || backend==NULL || config==NULL) return NULL;
    void *storage=NULL; size_t bytes=0u;
    *out_status=gty_array_allocate(allocator,1u,sizeof(gty_control_runtime),&storage,&bytes);
    if (*out_status!=GTY_OK) return NULL;
    gty_control_runtime *runtime=storage;
    runtime->allocator=allocator;
    runtime->config=*config;
    runtime->backend=gty_recording_backend_view(backend);
    runtime->active=true;
    runtime->service=gty_render_service_bind(runtime,&gty_recording_service_impl_vtable);
    return runtime;
}

gty_render_service *gty_control_render_service(gty_control_runtime *runtime) {
    return runtime == NULL ? NULL : &runtime->service;
}

gty_status gty_control_stop(gty_control_runtime *runtime) {
    if (runtime == NULL) return GTY_INVALID_ARGUMENT;
    runtime->active=false;
    runtime->service=gty_render_service_bind(NULL,NULL);
    return GTY_OK;
}

gty_status gty_control_destroy(gty_control_runtime *runtime) {
    if (runtime==NULL) return GTY_OK;
    gty_status status=gty_control_stop(runtime);
    if (status!=GTY_OK) return status;
    stl_allocator allocator=runtime->allocator;
    allocator.deallocate(allocator.context,runtime,sizeof(*runtime));
    return GTY_OK;
}
