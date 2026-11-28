#include <cleartty/config_source.h>
#include "allocation_fixture.h"
#include <tinytest.h>
#include <core/fmt.h>
#include <string.h>

typedef struct config_storage_input {
    stl_allocator allocator;
    const char *root;
    size_t reads;
    bool disabled;
} config_storage_input;
static gty_status storage_read(void *context,vstr parent,vstr name,size_t maximum,gty_config_file *out) {
    (void)parent; config_storage_input *input=context; ++input->reads;
    if (input->disabled) return GTY_IO_ERROR;
    const char *names[]={"root.ini","child.ini","day.ini","night.ini"};
    const char *paths[]={"C:/cfg/root.ini","C:/cfg/child.ini","C:/cfg/day.ini","C:/cfg/night.ini"};
    const char *texts[]={input->root,
        "[font]\nfamily=Fixture\n[app]\ncommand=child\n[profile.work]\ncommand=child\ndirectory=C:/child\ntitle=Child\n"
        "[hint.links]\nsource=hyperlink\naction=copy\ntarget=0\nalphabet=asdf\nmatches=4\n",
        "[colors]\nbackground=\"#eeeeee\"\nforeground=\"#010101\"\n",
        "[colors]\nbackground=\"#111111\"\nforeground=\"#fefefe\"\n"};
    for (size_t i=0u;i<4u;++i) if (vstr_eq(name,vstr_from_cstr(names[i]))) {
        gty_config_file file={.path=vstr_from_cstr(paths[i]),.text=vstr_from_cstr(texts[i]),.device=1u,.object=i+1u};
        if (file.text.len>maximum) return GTY_CAPACITY_EXCEEDED;
        return gty_config_file_copy(input->allocator,&file,out);
    }
    return GTY_IO_ERROR;
}
static gty_status storage_copy(unsigned replay,stl_allocator allocator,const gty_config_source *source,
    gty_config *config,gty_config_source **out) {
    if (replay==0u) return gty_config_source_clone(allocator,source,9,config,out);
    gty_config_file files[GTY_CONFIG_MAX_FILES]; size_t count=gty_config_source_file_count(source);
    for (size_t i=0u;i<count;++i) {
        const gty_config_file *file; gty_status status=gty_config_source_file_at(source,i,&file);
        if (status!=GTY_OK) return status;
        files[i]=*file; /* Borrow only, no destruction of the input records. */
    }
    return gty_config_source_replay(allocator,files,count,9,config,out);
}

suite("selected configuration source storage") {
    static allocation_probe memory,destination;
    static config_storage_input input;
    static gty_config config,copy;
    static gty_config_source *source,*child;
    static gty_config_diagnostic diagnostic;
    static tstr root;
    before_each() {
        memory=(allocation_probe){.limit=SIZE_MAX}; destination=(allocation_probe){.limit=SIZE_MAX};
        input=(config_storage_input){.allocator=allocation_probe_allocator(&memory)};
        config=(gty_config){.generation=77}; copy=config;
    }
    after_each() {
        gty_config_source_destroy(child); child=NULL; gty_config_source_destroy(source); source=NULL;
        gty_config_diagnostic_destroy(&diagnostic); tstr_free(root); root=NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        check_equal(destination.used,(size_t)0u); check_equal(destination.live,(size_t)0u);
    }
    for (unsigned themes=0u;themes<3u;++themes) {
    group("composed sources themes=%u",themes) {
        before_each() {
            const char *selection=themes==0u?"":themes==1u?"theme=day.ini\n":"theme_light=day.ini\ntheme_dark=night.ini\n";
            root=tstr_format("[font]\nfamily=Original\n[app]\ninclude=child.ini\ncommand=cmd.exe /d\ndefault_profile=work\n{}"
                "[profile.work]\ncommand=cmd.exe /d\ndirectory=C:/final\ntitle=Final\n[hint.links]\nalphabet=jkl\n"
                "[hint.paths]\nsource=regex\npattern=([a-z]+):([0-9]+)\naction=copy\ntarget=0\nalphabet=asdf\nmatches=4\n"
                "work=65536\ntext_bytes=4096\nstorage_bytes=1048576\n"
                "[colors]\nforeground=\"#abcdef\"\n",selection);
            check_not_null(root); input.root=root;
        }
        it("retains immutable winning values after input and descriptor retirement") {
            stl_allocator allocator=allocation_probe_allocator(&memory);
            check_equal(gty_config_load(allocator,gty_heap_allocator(),vstr_from_cstr("root.ini"),1,storage_read,&input,&config,&source,&diagnostic),GTY_OK);
            allocator=(stl_allocator){0}; check_null(allocator.allocate);
            input=(config_storage_input){.disabled=true}; tstr_free(root); root=NULL;
            check_true(vstr_eq(config.font.family,vstr_from_cstr("Fixture"))); check_true(vstr_eq(config.app.command,vstr_from_cstr("cmd.exe /d")));
            check_equal(config.app.command.data[config.app.command.len],'\0');
            const gty_profile_config *profile; const gty_hint_rule *rule;
            check_equal(gty_config_profile_at(source,0u,&profile),GTY_OK); check_equal(profile->title.data,"Final");
            check_equal(profile->directory.data,"C:/final"); check_equal(profile->directory_origin,"C:/cfg/root.ini");
            check_equal(gty_config_hint_at(source,0u,&rule),GTY_OK); check_equal(rule->config.alphabet.data,"jkl");
            check_equal(rule->config.id.data,"links"); check_equal(rule->action,GTY_HINT_COPY);
            check_equal(gty_config_source_file_count(source),(size_t)(themes==0u?2u:themes==1u?3u:4u));
            if (themes==2u) {
                gty_colors_config colors; gty_palette_config palette;
                check_equal(gty_config_source_theme(source,false,&colors,&palette),GTY_OK); check_equal(colors.background,UINT32_C(0xeeeeeeff));
                check_equal(colors.foreground,UINT32_C(0xabcdefff));
                check_equal(gty_config_source_theme(source,true,&colors,&palette),GTY_OK); check_equal(colors.background,UINT32_C(0x111111ff));
            }
            check_greater(memory.peak,memory.used); check_greater(memory.live,(size_t)12u);
        }
        for (unsigned capacity=0u;capacity<2u;++capacity) {
        it("cleans all header lexer field include and theme allocations on refusal capacity=%u",capacity) {
            stl_allocator allocator=allocation_probe_allocator(&memory);
            check_equal(gty_config_load(allocator,gty_heap_allocator(),vstr_from_cstr("root.ini"),1,storage_read,&input,&config,&source,&diagnostic),GTY_OK);
            size_t points=memory.calls; check_greater(points,(size_t)20u);
            gty_config_source_destroy(source); source=NULL;
            for (size_t point=1u;point<=points;++point) {
                memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
                config=(gty_config){.generation=77};
                gty_status failure=capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY;
                check_equal(gty_config_load(allocator,gty_heap_allocator(),vstr_from_cstr("root.ini"),1,storage_read,&input,&config,&source,&diagnostic),failure);
                check_null(source); check_equal(config.generation,77); check_equal(diagnostic.status,failure);
                check_equal(memory.calls,point); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
                gty_config_diagnostic_destroy(&diagnostic);
            }
        }
        }
        it("admits the exact complete construction peak and rejects one byte less") {
            stl_allocator allocator=allocation_probe_allocator(&memory);
            check_equal(gty_config_load(allocator,gty_heap_allocator(),vstr_from_cstr("root.ini"),1,storage_read,&input,&config,&source,&diagnostic),GTY_OK);
            size_t peak=memory.peak; gty_config_source_destroy(source); source=NULL;
            memory=(allocation_probe){.limit=peak};
            check_equal(gty_config_load(allocator,gty_heap_allocator(),vstr_from_cstr("root.ini"),1,storage_read,&input,&config,&source,&diagnostic),GTY_OK);
            check_equal(memory.peak,peak); gty_config_source_destroy(source); source=NULL;
            memory=(allocation_probe){.limit=peak-1u}; config=(gty_config){.generation=77};
            check_equal(gty_config_load(allocator,gty_heap_allocator(),vstr_from_cstr("root.ini"),1,storage_read,&input,&config,&source,&diagnostic),GTY_CAPACITY_EXCEEDED);
            check_null(source); check_equal(config.generation,77); check_equal(memory.used,(size_t)0u);
        }
        for (unsigned replay=0u;replay<2u;++replay) {
        it("owns the complete destination independently after source retirement replay=%u",replay) {
            stl_allocator allocator=allocation_probe_allocator(&memory),other=allocation_probe_allocator(&destination);
            check_equal(gty_config_load(allocator,gty_heap_allocator(),vstr_from_cstr("root.ini"),1,storage_read,&input,&config,&source,&diagnostic),GTY_OK);
            input.disabled=true; size_t reads=input.reads;
            check_equal(storage_copy(replay,other,source,&copy,&child),GTY_OK); check_equal(input.reads,reads);
            check_true(copy.font.family.data!=config.font.family.data);
            gty_config_source_destroy(source); source=NULL; check_equal(memory.used,(size_t)0u);
            allocator=(stl_allocator){0}; other=(stl_allocator){0}; check_null(allocator.allocate); check_null(other.allocate);
            tstr_free(root); root=NULL; input=(config_storage_input){.disabled=true};
            check_equal(copy.generation,9); check_equal(copy.font.family.data,"Fixture");
            const gty_profile_config *profile; const gty_hint_rule *rule;
            check_equal(gty_config_profile_at(child,0u,&profile),GTY_OK); check_equal(profile->command.data,"cmd.exe /d");
            check_equal(gty_config_hint_at(child,0u,&rule),GTY_OK); check_equal(rule->config.alphabet.data,"jkl");
        }
        for (unsigned capacity=0u;capacity<2u;++capacity) {
        it("preserves the committed source at every destination refusal replay=%u capacity=%u",replay,capacity) {
            stl_allocator allocator=allocation_probe_allocator(&memory),other=allocation_probe_allocator(&destination);
            check_equal(gty_config_load(allocator,gty_heap_allocator(),vstr_from_cstr("root.ini"),1,storage_read,&input,&config,&source,&diagnostic),GTY_OK);
            size_t retained=memory.used; check_equal(storage_copy(replay,other,source,&copy,&child),GTY_OK);
            size_t points=destination.calls; gty_config_source_destroy(child); child=NULL;
            for (size_t point=1u;point<=points;++point) {
                destination=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
                copy=(gty_config){.generation=77};
                check_equal(storage_copy(replay,other,source,&copy,&child),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
                check_null(child); check_equal(copy.generation,77); check_equal(destination.calls,point);
                check_equal(destination.used,(size_t)0u); check_equal(destination.live,(size_t)0u); check_equal(memory.used,retained);
                check_equal(config.font.family.data,"Fixture");
            }
        }
        }
        }
    }
    }
    it("rejects a missing allocator before IO or output mutation") {
        stl_allocator absent={0};
        check_equal(gty_config_load(absent,gty_heap_allocator(),vstr_from_cstr("root.ini"),1,storage_read,&input,&config,&source,&diagnostic),GTY_INVALID_ARGUMENT);
        check_equal(input.reads,(size_t)0u); check_equal(memory.calls,(size_t)0u); check_equal(config.generation,77); check_null(source);
    }
}
