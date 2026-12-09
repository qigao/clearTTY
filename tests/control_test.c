#include <cleartty/control.h>
#include <tinytest.h>
#include "allocation_fixture.h"

suite("linked recording service control plane") {
    static cleartty_recording_backend recording;
    static cleartty_renderer_config config;
    static cleartty_control_runtime *runtime;
    static allocation_probe memory;
    before_each() {
        cleartty_recording_backend_init(&recording);
        config=(cleartty_renderer_config){.damage_driven=true,.min_contrast=1.0f,.atlas_size=2048};
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
    }
    after_each() {
        check_equal(cleartty_control_destroy(runtime),CLEARTTY_OK); runtime=NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    it("binds, dispatches and stops the recording renderer") {
        cleartty_status status;
        runtime=cleartty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_equal(status,CLEARTTY_OK); check_not_null(runtime);
        cleartty_render_service *service=cleartty_control_render_service(runtime); check_not_null(service); check_true(cleartty_render_service_valid(service));
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0x000000ff),3u),CLEARTTY_OK);
        check_true(cleartty_render_service_begin_frame(service)); cleartty_render_service_submit(service,&pass); cleartty_render_service_present(service);
        check_equal(recording.frames_presented,(size_t)1u); check_equal(cleartty_control_stop(runtime),CLEARTTY_OK);
        check_false(cleartty_render_service_valid(service)); check_equal(memory.live,(size_t)1u);
    }
    it("copies the selected root descriptor and keeps it alive until final destruction after stop") {
        stl_allocator allocator=allocation_probe_allocator(&memory); cleartty_status status;
        runtime=cleartty_control_create(allocator,&recording,&config,&status); check_equal(status,CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        size_t bytes=memory.used; check_greater(bytes,(size_t)0u); check_equal(memory.calls,(size_t)1u); check_equal(memory.live,(size_t)1u);
        check_equal(cleartty_control_stop(runtime),CLEARTTY_OK); check_equal(cleartty_control_stop(runtime),CLEARTTY_OK);
        check_equal(memory.used,bytes); check_equal(memory.live,(size_t)1u);
        check_equal(cleartty_control_destroy(runtime),CLEARTTY_OK); runtime=NULL; check_equal(memory.used,(size_t)0u);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates selected root admission errors before any service is published capacity=%u",capacity) {
        memory.fail_at=1u; memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY; cleartty_status status=CLEARTTY_OK;
        runtime=cleartty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_null(runtime); check_equal(status,capacity?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
        check_equal(memory.calls,(size_t)1u); check_equal(recording.frames_presented,(size_t)0u);
    }
    }
    for (unsigned fits=0u;fits<2u;++fits) {
    it("admits the exact root extent and refuses one byte less fits=%u",fits) {
        cleartty_status status; runtime=cleartty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_equal(status,CLEARTTY_OK); size_t bytes=memory.used;
        check_equal(cleartty_control_destroy(runtime),CLEARTTY_OK); runtime=NULL; check_equal(memory.used,(size_t)0u);
        memory.limit=bytes-(fits?0u:1u);
        runtime=cleartty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_equal(status,fits?CLEARTTY_OK:CLEARTTY_CAPACITY_EXCEEDED);
        if (fits) check_equal(memory.used,bytes); else check_null(runtime);
    }
    }
    it("requires complete explicit allocation before creating service state") {
        stl_allocator invalid[]={{0},{&memory,allocation_probe_allocate,NULL},{&memory,NULL,allocation_probe_deallocate}};
        for (size_t i=0u;i<sizeof(invalid)/sizeof(*invalid);++i) {
            cleartty_status status=CLEARTTY_OK; runtime=cleartty_control_create(invalid[i],&recording,&config,&status);
            check_null(runtime); check_equal(status,CLEARTTY_INVALID_ARGUMENT);
        }
        check_equal(memory.calls,(size_t)0u);
    }
    it("rejects absent arguments without allocation and permits empty destruction") {
        stl_allocator allocator=allocation_probe_allocator(&memory); cleartty_status status=CLEARTTY_OK;
        runtime=cleartty_control_create(allocator,NULL,&config,&status); check_null(runtime); check_equal(status,CLEARTTY_INVALID_ARGUMENT);
        runtime=cleartty_control_create(allocator,&recording,NULL,&status); check_null(runtime); check_equal(status,CLEARTTY_INVALID_ARGUMENT);
        runtime=cleartty_control_create(allocator,&recording,&config,NULL); check_null(runtime);
        check_equal(cleartty_control_destroy(NULL),CLEARTTY_OK); check_equal(cleartty_control_stop(NULL),CLEARTTY_INVALID_ARGUMENT);
        check_null(cleartty_control_render_service(NULL)); check_equal(memory.calls,(size_t)0u);
    }
    it("destroys an active root after stopping its borrowed service") {
        cleartty_status status; runtime=cleartty_control_create(allocation_probe_allocator(&memory),&recording,&config,&status);
        check_equal(status,CLEARTTY_OK); check_true(cleartty_render_service_valid(cleartty_control_render_service(runtime)));
        check_equal(cleartty_control_destroy(runtime),CLEARTTY_OK); runtime=NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
}
