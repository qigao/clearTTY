#include <tinytest.h>
#include "allocation_fixture.h"
#include "raster_fixture.h"
#include <jerror.h>

typedef struct jpeg_allocator_fixture {
    allocation_probe memory;
    struct jpeg_decompress_struct image;
    struct jpeg_error_mgr error;
    jmp_buf *jump;
    int message;
    stl_status admission;
    tstr input;
} jpeg_allocator_fixture;
static void jpeg_allocator_error(j_common_ptr image) {
    jpeg_allocator_fixture *f=image->client_data;
    f->message=image->err->msg_code; longjmp(*f->jump,1);
}
static void *jpeg_probe_allocate(void *context,size_t bytes) {
    jpeg_allocator_fixture *f=context; void *storage=NULL;
    stl_allocator allocator=allocation_probe_allocator(&f->memory);
    f->admission=allocator.allocate(allocator.context,bytes,&storage);
    return f->admission==STL_OK ? storage : NULL;
}
static void jpeg_probe_deallocate(void *context,void *storage,size_t bytes) {
    jpeg_allocator_fixture *f=context;
    stl_allocator allocator=allocation_probe_allocator(&f->memory);
    allocator.deallocate(allocator.context,storage,bytes);
}

suite("JPEG instance allocator contract") {
    static jpeg_allocator_fixture f;
    static jmp_buf jump;
    before_each() {
        f=(jpeg_allocator_fixture){.memory={.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}};
        f.jump=&jump;
        f.image.err=jpeg_std_error(&f.error); f.error.error_exit=jpeg_allocator_error;
        f.image.client_data=&f;
    }
    after_each() {
        jpeg_destroy_decompress(&f.image); tstr_free(f.input); f.input=NULL;
        check_equal(f.memory.used,(size_t)0u); check_equal(f.memory.live,(size_t)0u);
    }
    it("copies callbacks and keeps client_data independent while all real pools remain selected") {
        f.input=test_raster_jpeg(0u); check_not_null(f.input);
        struct jpeg_instance_allocator allocator={&f,jpeg_probe_allocate,jpeg_probe_deallocate};
        if (setjmp(*f.jump)) check_true(false);
        jpeg_CreateDecompressWithAllocator(&f.image,JPEG_LIB_VERSION,sizeof(f.image),&allocator);
        check_true(f.image.client_data==&f); check_greater(f.memory.live,(size_t)0u);
        size_t constructor_calls=f.memory.calls;
        allocator=(struct jpeg_instance_allocator){0};
        jpeg_mem_src(&f.image,(const unsigned char *)f.input,(unsigned long)tstr_len(f.input));
        check_equal(jpeg_read_header(&f.image,TRUE),JPEG_HEADER_OK);
        f.image.out_color_space=JCS_EXT_RGBA;
        check_true(jpeg_start_decompress(&f.image)!=0);
        check_equal(f.image.output_width,(JDIMENSION)2u); check_equal(f.image.output_height,(JDIMENSION)2u);
        while (f.image.output_scanline<f.image.output_height) {
            JSAMPLE row[8]={0}; JSAMPROW pointer=row;
            check_equal(jpeg_read_scanlines(&f.image,&pointer,1u),(JDIMENSION)1u);
            const uint8_t expected[]={128u,128u,128u,255u,128u,128u,128u,255u};
            check_equal(row,expected,sizeof(expected));
        }
        check_true(jpeg_finish_decompress(&f.image)!=0);
        check_greater(f.memory.calls,constructor_calls);
        check_null(allocator.allocate); check_equal(f.message,0);
        jpeg_destroy_decompress(&f.image); check_equal(f.memory.used,(size_t)0u);
    }
    for (unsigned missing=0u;missing<3u;++missing) {
    it("rejects a missing descriptor or callback before allocation missing=%u",missing) {
        struct jpeg_instance_allocator allocator={&f,jpeg_probe_allocate,jpeg_probe_deallocate};
        if (missing==1u) allocator.allocate=NULL;
        if (missing==2u) allocator.deallocate=NULL;
        if (setjmp(*f.jump)==0) {
            jpeg_CreateDecompressWithAllocator(&f.image,JPEG_LIB_VERSION,sizeof(f.image),missing==0u?NULL:&allocator);
            check_true(false);
        }
        check_equal(f.message,JERR_BAD_ALLOCATOR); check_equal(f.memory.calls,(size_t)0u);
        check_null(f.image.mem);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    for (size_t point=1u;point<=2u;++point) {
    it("does not retry manager or first-pool refusal with smaller storage capacity=%u point=%zu",capacity,point) {
        struct jpeg_instance_allocator allocator={&f,jpeg_probe_allocate,jpeg_probe_deallocate};
        f.memory.fail_at=point; f.memory.failure=capacity?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        if (setjmp(*f.jump)==0) {
            jpeg_CreateDecompressWithAllocator(&f.image,JPEG_LIB_VERSION,sizeof(f.image),&allocator);
            check_true(false);
        }
        check_equal(f.message,JERR_OUT_OF_MEMORY); check_equal(f.memory.calls,point);
        check_equal(f.admission,f.memory.failure);
        check_equal(f.memory.live,point-1u);
        jpeg_destroy_decompress(&f.image); check_equal(f.memory.used,(size_t)0u);
    }
    }
    }
}
