#include <cleartty/control.h>
#include "../common/allocation_internal.h"

struct cleartty_control_runtime {
    stl_allocator allocator;
    cleartty_renderer_config config;
    cleartty_render_backend backend;
    cleartty_render_service service;
    bool active;
};

static bool service_begin_frame(void *self) {
    cleartty_control_runtime *runtime = self;
    return runtime->active && runtime->backend.begin_frame(runtime->backend.context);
}

static void service_submit(void *self, const cleartty_pass *pass) {
    cleartty_control_runtime *runtime = self;
    if (runtime->active && pass != NULL) runtime->backend.submit(runtime->backend.context, pass);
}

static void service_present(void *self) {
    cleartty_control_runtime *runtime = self;
    if (runtime->active) runtime->backend.present(runtime->backend.context);
}

CMETA_IMPLEMENTS(cleartty_render_service, recording_service_impl, 0u,
    .begin_frame = service_begin_frame,
    .submit = service_submit,
    .present = service_present);

cleartty_control_runtime *cleartty_control_create(stl_allocator allocator,cleartty_recording_backend *backend,
                                        const cleartty_renderer_config *config,
                                        cleartty_status *out_status) {
    if (out_status == NULL) return NULL;
    *out_status = CLEARTTY_INVALID_ARGUMENT;
    if (!allocator_valid(allocator) || backend==NULL || config==NULL) return NULL;
    void *storage=NULL; size_t bytes=0u;
    *out_status=array_allocate(allocator,1u,sizeof(cleartty_control_runtime),&storage,&bytes);
    if (*out_status!=CLEARTTY_OK) return NULL;
    cleartty_control_runtime *runtime=storage;
    runtime->allocator=allocator;
    runtime->config=*config;
    runtime->backend=cleartty_recording_backend_view(backend);
    runtime->active=true;
    runtime->service=recording_service_impl_as_cleartty_render_service(runtime);
    return runtime;
}

cleartty_render_service *cleartty_control_render_service(cleartty_control_runtime *runtime) {
    return runtime == NULL ? NULL : &runtime->service;
}

cleartty_status cleartty_control_stop(cleartty_control_runtime *runtime) {
    if (runtime == NULL) return CLEARTTY_INVALID_ARGUMENT;
    runtime->active=false;
    runtime->service=cleartty_render_service_bind(NULL,NULL);
    return CLEARTTY_OK;
}

cleartty_status cleartty_control_destroy(cleartty_control_runtime *runtime) {
    if (runtime==NULL) return CLEARTTY_OK;
    cleartty_status status=cleartty_control_stop(runtime);
    if (status!=CLEARTTY_OK) return status;
    stl_allocator allocator=runtime->allocator;
    allocator.deallocate(allocator.context,runtime,sizeof(*runtime));
    return CLEARTTY_OK;
}
