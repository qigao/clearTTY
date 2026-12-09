#include <cleartty/config_source.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <string.h>

static cleartty_config_file source_view(bool child) {
    return (cleartty_config_file){.path=vstr_from_cstr(child?"C:/cfg/child.ini":"C:/cfg/root.ini"),
        .text=vstr_from_cstr(child?"[font]\nsize_pt=12\n":"include=child.ini\n[font]\nfamily=Fixture\n[surface]\ncols=93\n"),
        .device=7u,.object=child?2u:1u,.object_high=9u};
}
static cleartty_status selected_read(void *context,vstr parent,vstr name,size_t maximum,cleartty_config_file *out) {
    (void)parent; const stl_allocator *allocator=context;
    bool child=vstr_eq(name,vstr_from_cstr("child.ini"))!=0;
    if (!child && !vstr_eq(name,vstr_from_cstr("root.ini"))) return CLEARTTY_IO_ERROR;
    cleartty_config_file input=source_view(child);
    if (input.text.len>maximum) return CLEARTTY_CAPACITY_EXCEEDED;
    return cleartty_config_file_copy(*allocator,&input,out);
}
static cleartty_status copy_source(unsigned replay,stl_allocator allocator,const cleartty_config_source *parent,
    cleartty_config *config,cleartty_config_source **out) {
    if (replay==0u) return cleartty_config_source_clone(allocator,parent,9,config,out);
    cleartty_config_file files[2];
    for (size_t i=0u;i<2u;++i) {
        const cleartty_config_file *file; cleartty_status status=cleartty_config_source_file_at(parent,i,&file);
        if (status!=CLEARTTY_OK) return status;
        files[i]=*file; /* Borrowed records, never destroyed by this input. */
    }
    return cleartty_config_source_replay(allocator,files,2u,9,config,out);
}

suite("immutable configuration file allocator ownership") {
    static allocation_probe original_memory,copy_memory;
    static cleartty_config_file file,moved;
    static cleartty_config_source *parent,*child;
    static cleartty_config original,copy;
    static cleartty_config_diagnostic diagnostic;
    before_each() {
        original_memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        copy_memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        copy=(cleartty_config){.generation=77};
    }
    after_each() {
        cleartty_config_file_destroy(&file); cleartty_config_file_destroy(&moved);
        cleartty_config_source_destroy(child); child=NULL; cleartty_config_source_destroy(parent); parent=NULL;
        cleartty_config_diagnostic_destroy(&diagnostic);
        check_equal(original_memory.used,(size_t)0u); check_equal(original_memory.live,(size_t)0u);
        check_equal(copy_memory.used,(size_t)0u); check_equal(copy_memory.live,(size_t)0u);
    }
    for (unsigned empty=0u;empty<2u;++empty) {
    it("owns exact immutable copies after inputs and local descriptor retire empty=%u",empty) {
        char path[]="C:/cfg/root.ini",text[]="[font]\nfamily=Fixture\n";
        cleartty_config_file input={.path=vstr_from_cstr(path),.text=vstr_from_buf(text,empty!=0u?0u:sizeof(text)-1u),.device=7u,.object=8u,.object_high=9u};
        stl_allocator allocator=allocation_probe_allocator(&original_memory);
        check_equal(cleartty_config_file_copy(allocator,&input,&file),CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        check_equal(original_memory.used,input.path.len+input.text.len+2u); check_equal(original_memory.live,(size_t)2u);
        memset(path,'!',sizeof(path)); memset(text,'!',sizeof(text));
        check_equal(file.path.data,"C:/cfg/root.ini"); check_equal(file.text.data,empty!=0u?"":"[font]\nfamily=Fixture\n");
        check_equal(file.path.data[file.path.len],'\0'); check_equal(file.text.data[file.text.len],'\0');
        check_equal(file.device,UINT64_C(7)); check_equal(file.object,UINT64_C(8)); check_equal(file.object_high,UINT64_C(9));
        moved=file; file=(cleartty_config_file){0}; cleartty_config_file_destroy(&file);
        check_equal(original_memory.live,(size_t)2u); check_true(moved.allocator.context==&original_memory);
        cleartty_config_file_destroy(&moved); check_equal(original_memory.used,(size_t)0u); cleartty_config_file_destroy(&moved);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("cleans each unpublished copy and preserves allocation refusal capacity=%u",capacity) {
        cleartty_config_file input=source_view(false);
        for (size_t point=1u;point<=2u;++point) {
            original_memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_config_file_copy(allocation_probe_allocator(&original_memory),&input,&file),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_null(file.path.data); check_null(file.text.data); check_null(file.allocator.allocate);
            check_equal(original_memory.calls,point); check_equal(original_memory.used,(size_t)0u); check_equal(original_memory.live,(size_t)0u);
        }
    }
    it("rolls back each load file allocation and preserves prior config capacity=%u",capacity) {
        stl_allocator allocator=allocation_probe_allocator(&original_memory);
        for (size_t point=1u;point<=4u;++point) {
            original_memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,selected_read,&allocator,&copy,&parent,&diagnostic),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_null(parent); check_equal(copy.generation,77); check_equal(original_memory.calls,point);
            check_equal(original_memory.used,(size_t)0u); check_equal(original_memory.live,(size_t)0u);
            cleartty_config_diagnostic_destroy(&diagnostic);
        }
    }
    }
    it("admits exact total file payload and rejects one byte less") {
        cleartty_config_file input=source_view(false); size_t bytes=input.path.len+input.text.len+2u;
        original_memory.limit=bytes;
        check_equal(cleartty_config_file_copy(allocation_probe_allocator(&original_memory),&input,&file),CLEARTTY_OK);
        check_equal(original_memory.peak,bytes); cleartty_config_file_destroy(&file);
        original_memory=(allocation_probe){.limit=bytes-1u};
        check_equal(cleartty_config_file_copy(allocation_probe_allocator(&original_memory),&input,&file),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(file.path.data); check_null(file.text.data); check_equal(original_memory.used,(size_t)0u);
    }
    for (unsigned replay=0u;replay<2u;++replay) {
    it("copies an independent destination domain before retiring the complete original source replay=%u",replay) {
        stl_allocator original_allocator=allocation_probe_allocator(&original_memory),allocator=allocation_probe_allocator(&copy_memory);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,selected_read,&original_allocator,&original,&parent,&diagnostic),CLEARTTY_OK);
        check_equal(original_memory.calls,(size_t)4u); check_equal(original_memory.live,(size_t)4u);
        check_equal(copy_source(replay,allocator,parent,&copy,&child),CLEARTTY_OK);
        allocator=(stl_allocator){0}; original_allocator=(stl_allocator){0}; check_null(allocator.allocate); check_null(original_allocator.allocate);
        check_greater(copy_memory.calls,(size_t)4u); check_greater(copy_memory.live,(size_t)4u);
        cleartty_config_source_destroy(parent); parent=NULL; check_equal(original_memory.used,(size_t)0u);
        original_memory=(allocation_probe){.limit=0u};
        check_equal(copy.generation,9); check_equal(copy.surface.cols,93); check_true(vstr_eq(copy.font.family,vstr_from_cstr("Fixture")));
        const cleartty_config_file *record; check_equal(cleartty_config_source_file_at(child,1u,&record),CLEARTTY_OK);
        check_equal(record->path.data,"C:/cfg/child.ini"); check_true(record->allocator.context==&copy_memory);
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("cleans every refused destination copy without changing its source replay=%u capacity=%u",replay,capacity) {
        stl_allocator original_allocator=allocation_probe_allocator(&original_memory),allocator=allocation_probe_allocator(&copy_memory);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,selected_read,&original_allocator,&original,&parent,&diagnostic),CLEARTTY_OK);
        size_t retained=original_memory.used;
        check_equal(copy_source(replay,allocator,parent,&copy,&child),CLEARTTY_OK);
        size_t points=copy_memory.calls; check_greater(points,(size_t)4u);
        cleartty_config_source_destroy(child); child=NULL; copy.generation=77;
        for (size_t point=1u;point<=points;++point) {
            copy_memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(copy_source(replay,allocator,parent,&copy,&child),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_null(child); check_equal(copy.generation,77); check_equal(copy_memory.calls,point);
            check_equal(copy_memory.used,(size_t)0u); check_equal(copy_memory.live,(size_t)0u); check_equal(original_memory.used,retained);
        }
    }
    }
    it("admits exact destination peak and rejects one byte less replay=%u",replay) {
        stl_allocator original_allocator=allocation_probe_allocator(&original_memory),allocator=allocation_probe_allocator(&copy_memory);
        check_equal(cleartty_config_load(cleartty_heap_allocator(),cleartty_heap_allocator(),vstr_from_cstr("root.ini"),1,selected_read,&original_allocator,&original,&parent,&diagnostic),CLEARTTY_OK);
        check_equal(copy_source(replay,allocator,parent,&copy,&child),CLEARTTY_OK); size_t peak=copy_memory.peak;
        cleartty_config_source_destroy(child); child=NULL; copy_memory=(allocation_probe){.limit=peak};
        check_equal(copy_source(replay,allocator,parent,&copy,&child),CLEARTTY_OK); check_equal(copy_memory.peak,peak);
        cleartty_config_source_destroy(child); child=NULL; copy_memory=(allocation_probe){.limit=peak-1u}; copy.generation=77;
        check_equal(copy_source(replay,allocator,parent,&copy,&child),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(child); check_equal(copy.generation,77); check_equal(copy_memory.used,(size_t)0u);
    }
    }
    it("requires explicit allocation and rejects occupied results before copying") {
        cleartty_config_file input=source_view(false); stl_allocator absent={0},allocator=allocation_probe_allocator(&original_memory);
        check_equal(cleartty_config_file_copy(absent,&input,&file),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_file_copy(allocator,NULL,&file),CLEARTTY_INVALID_ARGUMENT); check_equal(cleartty_config_file_copy(allocator,&input,NULL),CLEARTTY_INVALID_ARGUMENT);
        cleartty_config_file occupied={.device=91u};
        check_equal(cleartty_config_file_copy(allocator,&input,&occupied),CLEARTTY_INVALID_STATE); check_equal(occupied.device,UINT64_C(91));
        input.path=vstr_from_buf("x",(size_t)CLEARTTY_CONFIG_MAX_PATH_BYTES+1u);
        check_equal(cleartty_config_file_copy(allocator,&input,&file),CLEARTTY_CAPACITY_EXCEEDED); check_equal(original_memory.calls,(size_t)0u);
        check_equal(cleartty_config_source_replay(absent,&input,1u,1,&copy,&child),CLEARTTY_INVALID_ARGUMENT);
    }
}
