#include <cleartty/control.h>
#include <tinytest.h>
#include "allocation_fixture.h"

suite("linked recording service control plane") {
    static gty_recording_backend recording;
    static gty_renderer_config config;
    static gty_control_runtime *runtime;
    static allocation_probe memory;
    before_each() {
        gty_recording_backend_init(&recording);
        config=(gty_renderer_config){.damage_driven=true,.min_contrast=1.0f,.atlas_size=2048};
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
    }
    after_each() {
        check_equal(gty_control_destroy(runtime),GTY_OK); runtime=NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("binds, dispatches and stops the recording renderer") {
        gty_status status;
        runtime=gty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_equal(status,GTY_OK); check_not_null(runtime);
        gty_render_service *service=gty_control_render_service(runtime); check_not_null(service); check_true(gty_render_service_valid(service));
        gty_pass pass; check_equal(gty_frame_build(&pass,UINT32_C(0x000000ff),3u),GTY_OK);
        check_true(gty_render_service_begin_frame(service)); gty_render_service_submit(service,&pass); gty_render_service_present(service);
        check_equal(recording.frames_presented,(size_t)1u); check_equal(gty_control_stop(runtime),GTY_OK);
        check_false(gty_render_service_valid(service)); check_equal(memory.live,(size_t)1u);
    }
    it("copies the selected root descriptor and keeps it alive until final destruction after stop") {
        stl_allocator allocator=allocation_probe_allocator(&memory); gty_status status;
        runtime=gty_control_create(allocator,&recording,&config,&status); check_equal(status,GTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        size_t bytes=memory.used; check_greater(bytes,(size_t)0u); check_equal(memory.calls,(size_t)1u); check_equal(memory.live,(size_t)1u);
        check_equal(gty_control_stop(runtime),GTY_OK); check_equal(gty_control_stop(runtime),GTY_OK);
        check_equal(memory.used,bytes); check_equal(memory.live,(size_t)1u);
        check_equal(gty_control_destroy(runtime),GTY_OK); runtime=NULL; check_equal(memory.used,(size_t)0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates selected root admission errors before any service is published capacity=%u",capacity) {
        memory.fail_at=1u; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY; gty_status status=GTY_OK;
        runtime=gty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_null(runtime); check_equal(status,capacity?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_equal(memory.calls,(size_t)1u); check_equal(recording.frames_presented,(size_t)0u);
    }
    }
    for (unsigned fits=0u;fits<2u;++fits) {
    it("admits the exact root extent and refuses one byte less fits=%u",fits) {
        gty_status status; runtime=gty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_equal(status,GTY_OK); size_t bytes=memory.used;
        check_equal(gty_control_destroy(runtime),GTY_OK); runtime=NULL; check_equal(memory.used,(size_t)0u);
        memory.limit=bytes-(fits?0u:1u);
        runtime=gty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_equal(status,fits?GTY_OK:GTY_CAPACITY_EXCEEDED);
        if (fits) check_equal(memory.used,bytes); else check_null(runtime);
    }
    }
    it("requires complete explicit allocation before creating service state") {
        stl_allocator invalid[]={{0},{&memory,allocation_probe_allocate,NULL},{&memory,NULL,allocation_probe_deallocate}};
        for (size_t i=0u;i<sizeof(invalid)/sizeof(*invalid);++i) {
            gty_status status=GTY_OK; runtime=gty_control_create(invalid[i],&recording,&config,&status);
            check_null(runtime); check_equal(status,GTY_INVALID_ARGUMENT);
        }
        check_equal(memory.calls,(size_t)0u);
    }
    it("rejects absent arguments without allocation and permits empty destruction") {
        stl_allocator allocator=allocation_probe_allocator(&memory); gty_status status=GTY_OK;
        runtime=gty_control_create(allocator,NULL,&config,&status); check_null(runtime); check_equal(status,GTY_INVALID_ARGUMENT);
        runtime=gty_control_create(allocator,&recording,NULL,&status); check_null(runtime); check_equal(status,GTY_INVALID_ARGUMENT);
        runtime=gty_control_create(allocator,&recording,&config,NULL); check_null(runtime);
        check_equal(gty_control_destroy(NULL),GTY_OK); check_equal(gty_control_stop(NULL),GTY_INVALID_ARGUMENT);
        check_null(gty_control_render_service(NULL)); check_equal(memory.calls,(size_t)0u);
    }
    it("destroys an active root after stopping its borrowed service") {
        gty_status status; runtime=gty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_equal(status,GTY_OK); check_true(gty_render_service_valid(gty_control_render_service(runtime)));
        check_equal(gty_control_destroy(runtime),GTY_OK); runtime=NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
}
