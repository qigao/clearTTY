#include <cleartty/config_source.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <core/fmt.h>
#include <string.h>

typedef struct diagnostic_reader { stl_allocator allocator; const char *text; size_t calls; } diagnostic_reader;
static cleartty_status diagnostic_read(void *context,vstr parent,vstr name,size_t maximum,cleartty_config_file *out) {
    (void)parent; diagnostic_reader *reader=context; ++reader->calls;
    cleartty_config_file file={.path=vstr_from_cstr("C:/cfg/root.ini"),.text=vstr_from_cstr(reader->text),.device=1u,.object=1u};
    if (vstr_eq(name,vstr_from_cstr("day.ini"))) {
        file.path=vstr_from_cstr("C:/cfg/day.ini"); file.text=vstr_from_cstr("[app]\ncommand=bad\n"); file.object=2u;
    } else if (!vstr_eq(name,vstr_from_cstr("root.ini"))) return CLEARTTY_IO_ERROR;
    if (file.text.len>maximum) return CLEARTTY_CAPACITY_EXCEEDED;
    return cleartty_config_file_copy(reader->allocator,&file,out);
}

suite("independent immutable configuration diagnostics") {
    static allocation_probe source_memory,report_memory;
    static cleartty_config_diagnostic report,moved;
    static cleartty_config_source *source;
    static cleartty_config config;
    static diagnostic_reader reader;
    static tstr text,large;
    before_each() {
        source_memory=(allocation_probe){.limit=SIZE_MAX}; report_memory=(allocation_probe){.limit=SIZE_MAX};
        config=(cleartty_config){.generation=77}; reader=(diagnostic_reader){.allocator=allocation_probe_allocator(&source_memory)};
    }
    after_each() {
        cleartty_config_diagnostic_destroy(&report); cleartty_config_diagnostic_destroy(&moved); cleartty_config_source_destroy(source); source=NULL;
        tstr_free(text); text=NULL; tstr_free(large); large=NULL;
        check_equal(source_memory.used,(size_t)0u); check_equal(source_memory.live,(size_t)0u);
        check_equal(report_memory.used,(size_t)0u); check_equal(report_memory.live,(size_t)0u);
    }
    for (unsigned empty=0u;empty<2u;++empty) {
    it("copies raw bounded views and metadata through input descriptor and owner moves empty=%u",empty) {
        char path[]="C:/cfg/\xe4\xb8\xad.ini"; unsigned char token[]={'x',0,0xffu,'z'};
        cleartty_config_diagnostic input={.status=CLEARTTY_INVALID_DATA,.kind=CLEARTTY_CONFIG_ERROR_SYNTAX,.line=9u,
            .path=vstr_from_cstr(path),.token=vstr_from_buf((const char *)token,empty!=0u?0u:sizeof(token))};
        stl_allocator allocator=allocation_probe_allocator(&report_memory);
        check_equal(cleartty_config_diagnostic_copy(allocator,&input,&report),CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        check_equal(report_memory.used,input.path.len+input.token.len+2u); check_equal(report_memory.live,(size_t)2u);
        check_equal(report.path.data,path,input.path.len); check_equal(report.token.data,token,input.token.len);
        memset(path,'!',sizeof(path)); memset(token,'!',sizeof(token));
        check_equal(report.path.data,"C:/cfg/\xe4\xb8\xad.ini");
        const unsigned char expected[]={'x',0,0xffu,'z'}; check_equal(report.token.data,expected,input.token.len);
        check_equal(report.path.data[report.path.len],'\0'); check_equal(report.token.data[report.token.len],'\0');
        check_equal(report.status,CLEARTTY_INVALID_DATA); check_equal(report.kind,CLEARTTY_CONFIG_ERROR_SYNTAX); check_equal(report.line,(size_t)9u);
        moved=report; report=(cleartty_config_diagnostic){0}; cleartty_config_diagnostic_destroy(&report);
        check_equal(report_memory.live,(size_t)2u); cleartty_config_diagnostic_destroy(&moved); check_equal(report_memory.used,(size_t)0u);
        cleartty_config_diagnostic_destroy(&moved);
    }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("retires unpublished copies after each report allocation refusal capacity=%u",capacity) {
        cleartty_config_diagnostic input={.status=CLEARTTY_INVALID_DATA,.path=vstr_from_cstr("root.ini"),.token=vstr_from_cstr("field")};
        for (size_t point=1u;point<=2u;++point) {
            report_memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(cleartty_config_diagnostic_copy(allocation_probe_allocator(&report_memory),&input,&report),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_null(report.path.data); check_null(report.token.data); check_null(report.allocator.allocate); check_equal(report.status,CLEARTTY_OK);
            check_equal(report_memory.calls,point); check_equal(report_memory.used,(size_t)0u); check_equal(report_memory.live,(size_t)0u);
        }
    }
    }
    it("admits exact retained bytes including two empty views and rejects a short limit") {
        cleartty_config_diagnostic input={.status=CLEARTTY_INVALID_DATA}; report_memory.limit=2u;
        check_equal(cleartty_config_diagnostic_copy(allocation_probe_allocator(&report_memory),&input,&report),CLEARTTY_OK);
        check_equal(report_memory.used,(size_t)2u); check_equal(report_memory.peak,(size_t)2u); cleartty_config_diagnostic_destroy(&report);
        report_memory=(allocation_probe){.limit=1u};
        check_equal(cleartty_config_diagnostic_copy(allocation_probe_allocator(&report_memory),&input,&report),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(report_memory.used,(size_t)0u); check_null(report.path.data); check_null(report.token.data);
    }
    for (unsigned token=0u;token<2u;++token) {
    it("admits the exact public view bound and rejects excess before any read token=%u",token) {
        size_t maximum=token!=0u?CLEARTTY_CONFIG_MAX_SOURCE_BYTES:CLEARTTY_CONFIG_MAX_PATH_BYTES;
        large=tstr_new_len(NULL,maximum); check_not_null(large); memset(large,'x',maximum);
        cleartty_config_diagnostic input={.status=CLEARTTY_INVALID_DATA,.path=vstr_from_cstr("root.ini"),.token=vstr_from_cstr("field")};
        if (token!=0u) input.token=tstr_to_v(large); else input.path=tstr_to_v(large);
        check_equal(cleartty_config_diagnostic_copy(allocation_probe_allocator(&report_memory),&input,&report),CLEARTTY_OK);
        check_equal(report.path.len,input.path.len); check_equal(report.token.len,input.token.len); cleartty_config_diagnostic_destroy(&report);
        size_t calls=report_memory.calls;
        if (token!=0u) input.token=vstr_from_buf("x",maximum+1u); else input.path=vstr_from_buf("x",maximum+1u);
        check_equal(cleartty_config_diagnostic_copy(allocation_probe_allocator(&report_memory),&input,&report),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(report_memory.calls,calls);
    }
    }
    for (unsigned scenario=0u;scenario<5u;++scenario) {
    group("owned loader errors scenario=%u",scenario) {
        before_each() {
            const char *inputs[]={"[font]\nfamily=Fixture\n[bad]\nx=y\n","[font]\nfamily=Fixture\ninclude=missing.ini\n",NULL,
                "[font]\nfamily=Fixture\n[app]\ntheme=day.ini\n","[surface]\ncols=93\n"};
            if (scenario==2u) {
                large=tstr_new_len(NULL,CLEARTTY_CONFIG_MAX_LINE_BYTES+1u); check_not_null(large); memset(large,'x',tstr_len(large));
                text=tstr_format("[font]\nfamily=Fixture\n{}",large);
            } else text=tstr_dup(inputs[scenario]);
            check_not_null(text); reader.text=text;
        }
        it("keeps report storage after the source domain and all input bytes retire") {
            stl_allocator source_allocator=allocation_probe_allocator(&source_memory),report_allocator=allocation_probe_allocator(&report_memory);
            cleartty_status expected=scenario==1u?CLEARTTY_IO_ERROR:scenario==2u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_INVALID_DATA;
            check_equal(cleartty_config_load(source_allocator,report_allocator,vstr_from_cstr("root.ini"),1,diagnostic_read,&reader,&config,&source,&report),expected);
            check_null(source); check_equal(config.generation,77); check_equal(source_memory.used,(size_t)0u);
            check_equal(report_memory.calls,(size_t)2u); check_equal(report_memory.live,(size_t)2u);
            check_equal(report_memory.used,report.path.len+report.token.len+2u); check_equal(report.status,expected);
            source_memory=(allocation_probe){.limit=0u}; source_allocator=(stl_allocator){0}; report_allocator=(stl_allocator){0};
            check_null(source_allocator.allocate); check_null(report_allocator.allocate); reader=(diagnostic_reader){0};
            tstr_free(text); text=NULL; tstr_free(large); large=NULL;
            check_equal(report.path.data,scenario==3u?"C:/cfg/day.ini":"C:/cfg/root.ini");
            if (scenario==2u) check_equal(report.token.len,(size_t)CLEARTTY_CONFIG_MAX_LINE_BYTES+1u);
            else check_equal(report.token.data,scenario==0u?"bad":scenario==1u?"missing.ini":scenario==3u?"app":"font.file or font.family");
        }
        for (unsigned capacity=0u;capacity<2u;++capacity) {
        it("returns each reporting refusal without a different store or source publication capacity=%u",capacity) {
            for (size_t point=1u;point<=2u;++point) {
                report_memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
                cleartty_status failure=capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY;
                check_equal(cleartty_config_load(allocation_probe_allocator(&source_memory),allocation_probe_allocator(&report_memory),
                    vstr_from_cstr("root.ini"),1,diagnostic_read,&reader,&config,&source,&report),failure);
                check_null(source); check_equal(config.generation,77); check_equal(report.status,failure);
                check_null(report.path.data); check_null(report.token.data); check_null(report.allocator.allocate);
                check_equal(report_memory.calls,point); check_equal(report_memory.used,(size_t)0u); check_equal(source_memory.used,(size_t)0u);
                cleartty_config_diagnostic_destroy(&report);
            }
        }
        }
    }
    }
    it("reports a source allocation refusal in an independent owner and preserves reporting failure priority") {
        reader.text="[font]\nfamily=Fixture\n";
        source_memory.fail_at=2u; source_memory.failure=STL_OUT_OF_MEMORY;
        check_equal(cleartty_config_load(allocation_probe_allocator(&source_memory),allocation_probe_allocator(&report_memory),
            vstr_from_cstr("root.ini"),1,diagnostic_read,&reader,&config,&source,&report),CLEARTTY_OUT_OF_MEMORY);
        check_equal(source_memory.calls,(size_t)2u); check_equal(source_memory.used,(size_t)0u); check_equal(report.status,CLEARTTY_OUT_OF_MEMORY);
        check_equal(report.path.data,"root.ini"); cleartty_config_diagnostic_destroy(&report);
        source_memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=2u,.failure=STL_OUT_OF_MEMORY};
        report_memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=1u,.failure=STL_CAPACITY_EXCEEDED};
        check_equal(cleartty_config_load(allocation_probe_allocator(&source_memory),allocation_probe_allocator(&report_memory),
            vstr_from_cstr("root.ini"),1,diagnostic_read,&reader,&config,&source,&report),CLEARTTY_CAPACITY_EXCEEDED);
        check_equal(source_memory.calls,(size_t)2u); check_equal(report_memory.calls,(size_t)1u); check_equal(report.status,CLEARTTY_CAPACITY_EXCEEDED);
        check_null(source); check_null(report.path.data); check_null(report.token.data);
    }
    it("requires both explicit allocators and completely empty report destinations before work") {
        stl_allocator absent={0},allocator=allocation_probe_allocator(&report_memory);
        cleartty_config_diagnostic input={.status=CLEARTTY_INVALID_DATA},occupied={.line=99u};
        check_equal(cleartty_config_diagnostic_copy(absent,&input,&report),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_diagnostic_copy(allocator,NULL,&report),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_diagnostic_copy(allocator,&input,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_diagnostic_copy(allocator,&input,&occupied),CLEARTTY_INVALID_STATE); check_equal(occupied.line,(size_t)99u);
        stl_allocator source_allocator=allocation_probe_allocator(&source_memory);
        check_equal(cleartty_config_load(source_allocator,absent,vstr_from_cstr("root.ini"),1,diagnostic_read,&reader,&config,&source,&report),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_load(source_allocator,allocator,vstr_from_cstr("root.ini"),1,diagnostic_read,&reader,&config,&source,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(cleartty_config_load(source_allocator,allocator,vstr_from_cstr("root.ini"),1,diagnostic_read,&reader,&config,&source,&occupied),CLEARTTY_INVALID_STATE);
        check_equal(reader.calls,(size_t)0u); check_equal(report_memory.calls,(size_t)0u); check_equal(source_memory.calls,(size_t)0u);
    }
}
