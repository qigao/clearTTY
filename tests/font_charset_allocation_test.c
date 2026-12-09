#include <cleartty/font_discovery.h>
#include "../src/font/legacy_internal.h"
#include "pcf_font_fixture.h"
#include "winfont_fixture.h"
#include "bdf_font_fixture.h"
#include "allocation_fixture.h"
#include "font_compression_fixture.h"
#include <tinytest.h>
#include <file/fs.h>
#include <core/fmt.h>
#include <windows.h>

static hb_blob_t *charset_font_blob(unsigned kind) {
    return kind==0u?test_pcf_font_charset(0u,false,false,TEST_PCF_REGULAR,"GBK","0",0xd6d0u,0x7eu):
        kind==1u?test_fnt_font(false,TEST_FNT_REGULAR):kind==2u?test_fon_font(false,TEST_FON_REGULAR):
        kind==3u?test_bdf_font(TEST_BDF_REGULAR):test_bdf_depth_font(4u,3u,1u,TEST_BDF_DEPTH_GOOD);
}
static vstr charset_font_bytes(hb_blob_t *blob) {
    unsigned length; const char *data=hb_blob_get_data(blob,&length); return vstr_from_buf(data,length);
}
static cleartty_status charset_font_operation(unsigned discovery,stl_allocator allocator,vstr input,
    const char *path,cleartty_font **font,cleartty_font_asset *asset) {
    if (discovery!=0u) return cleartty_font_asset_file_sized(allocator,path,400u,16u,asset);
    const cleartty_font_options options={16u,256u,256u,8u,true};
    const cleartty_font_source source={input,0u}; const cleartty_font_axes axes={0};
    return cleartty_font_create_configured(allocator,source,&options,1.f,&axes,400u,font);
}
static void charset_font_file(hb_blob_t *blob,char path[1024],bool *created) {
    check_true(fmt(path,1024,CLEARTTY_TEST_DUMP_DIR "/charset-owner-{}-{}.bin",GetCurrentProcessId(),GetTickCount64())>0);
    unsigned length; char *data=hb_blob_get_data_writable(blob,&length); check_not_null(data);
    fs_buf_t buffer=fs_buf_init(data,length);
    check_equal(fs_write_file(path,&buffer),0); *created=true;
}

suite("compressed font constructor and discovery storage") {
    static allocation_probe memory;
    static hb_blob_t *blob;
    static tstr encoded;
    static cleartty_font *font;
    static cleartty_font_asset asset;
    static char path[1024];
    static bool created;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        cleartty_font_destroy(font); font=NULL; cleartty_font_asset_destroy(&asset);
        if (created) { check_equal(fs_unlink(path),0); created=false; }
        tstr_free(encoded); encoded=NULL; hb_blob_destroy(blob); blob=NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    for (unsigned kind=0u;kind<2u;++kind) for (unsigned codec=0u;codec<3u;++codec) for (unsigned discovery=0u;discovery<2u;++discovery) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates every compressed construction allocation refusal kind=%u codec=%u discovery=%u capacity=%u",kind,codec,discovery,capacity) {
        blob=charset_font_blob(kind==0u?0u:4u); check_not_null(blob);
        vstr input=charset_font_bytes(blob);
        encoded=codec==0u?test_font_gzip(input,0u):codec==1u?test_font_bzip2(input,9u):test_font_lzw(input,16u,true,0u);
        check_not_null(encoded);
        int length=fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/transport-owner-{}-{}.bin",GetCurrentProcessId(),GetTickCount64());
        check_true(length>0 && (size_t)length<sizeof(path));
        fs_buf_t buffer=fs_buf_init(encoded,tstr_len(encoded));
        check_equal(fs_write_file(path,&buffer),0); created=true;
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(charset_font_operation(discovery,allocator,tstr_to_v(encoded),path,&font,&asset),CLEARTTY_OK);
        size_t calls=memory.calls; check_true(calls>1u);
        cleartty_font_destroy(font); font=NULL; cleartty_font_asset_destroy(&asset);
        check_equal(memory.used,(size_t)0u);
        for (size_t point=1u;point<=calls;++point) {
            memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            info("Codec %u route %u refuses allocation %zu of %zu",codec,discovery,point,calls);
            check_equal(charset_font_operation(discovery,allocator,tstr_to_v(encoded),path,&font,&asset),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_null(font); check_null(asset.bytes.data); check_equal(asset.face_index,0u); check_equal(asset.weight,0u);
            check_equal(memory.calls,point); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        }
    }
    }
    it("admits exact compressed selected peak and rejects one byte less kind=%u codec=%u discovery=%u",kind,codec,discovery) {
        blob=charset_font_blob(kind==0u?0u:4u); check_not_null(blob);
        vstr input=charset_font_bytes(blob);
        encoded=codec==0u?test_font_gzip(input,0u):codec==1u?test_font_bzip2(input,9u):test_font_lzw(input,16u,true,0u);
        check_not_null(encoded);
        int length=fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/transport-peak-{}-{}.bin",GetCurrentProcessId(),GetTickCount64());
        check_true(length>0 && (size_t)length<sizeof(path));
        fs_buf_t buffer=fs_buf_init(encoded,tstr_len(encoded));
        check_equal(fs_write_file(path,&buffer),0); created=true;
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(charset_font_operation(discovery,allocator,tstr_to_v(encoded),path,&font,&asset),CLEARTTY_OK);
        size_t peak=memory.peak;
        cleartty_font_destroy(font); font=NULL; cleartty_font_asset_destroy(&asset); check_equal(memory.used,(size_t)0u);
        memory=(allocation_probe){.limit=peak,.failure=STL_OUT_OF_MEMORY};
        check_equal(charset_font_operation(discovery,allocator,tstr_to_v(encoded),path,&font,&asset),CLEARTTY_OK);
        check_equal(memory.peak,peak);
        cleartty_font_destroy(font); font=NULL; cleartty_font_asset_destroy(&asset); check_equal(memory.used,(size_t)0u);
        memory=(allocation_probe){.limit=peak-1u,.failure=STL_OUT_OF_MEMORY};
        check_equal(charset_font_operation(discovery,allocator,tstr_to_v(encoded),path,&font,&asset),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(font); check_null(asset.bytes.data); check_equal(memory.used,(size_t)0u);
    }
    if (discovery!=0u) {
    it("retains only decoded selected content after retiring compressed file and input kind=%u codec=%u",kind,codec) {
        blob=charset_font_blob(kind==0u?0u:4u); check_not_null(blob); vstr input=charset_font_bytes(blob);
        encoded=codec==0u?test_font_gzip(input,0u):codec==1u?test_font_bzip2(input,9u):test_font_lzw(input,16u,true,0u);
        check_not_null(encoded);
        int length=fmt(path,sizeof(path),CLEARTTY_TEST_DUMP_DIR "/asset-transport-{}-{}.bin",GetCurrentProcessId(),GetTickCount64());
        check_true(length>0 && (size_t)length<sizeof(path));
        fs_buf_t buffer=fs_buf_init(encoded,tstr_len(encoded)); check_equal(fs_write_file(path,&buffer),0); created=true;
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(charset_font_operation(1u,allocator,tstr_to_v(encoded),path,&font,&asset),CLEARTTY_OK);
        allocator=(stl_allocator){0}; check_null(allocator.allocate);
        check_equal(asset.bytes.len,input.len); check_equal(asset.bytes.data,input.data,input.len);
        check_equal(memory.used,input.len+1u); check_equal(memory.live,(size_t)1u);
        check_equal(fs_unlink(path),0); created=false;
        tstr_free(encoded); encoded=NULL; hb_blob_destroy(blob); blob=NULL;
        check_equal(charset_font_operation(0u,cleartty_heap_allocator(),asset.bytes,path,&font,&asset),CLEARTTY_OK);
        cleartty_font_asset_destroy(&asset); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        bool present=false; check_equal(cleartty_font_has_codepoint(font,kind==0u?0x4e2du:0x4e00u,&present),CLEARTTY_OK); check_true(present);
    }
    }
    }
}

suite("legacy charset constructor and discovery admission") {
    static allocation_probe memory;
    static hb_blob_t *blob;
    static cleartty_font *font;
    static cleartty_font_asset asset;
    static char path[1024];
    static bool created;
    before_each() { memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY}; }
    after_each() {
        cleartty_font_destroy(font); font=NULL; cleartty_font_asset_destroy(&asset);
        if (created) { check_equal(fs_unlink(path),0); created=false; }
        hb_blob_destroy(blob); blob=NULL;
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
    }
    for (unsigned kind=0u;kind<4u;++kind) {
    for (unsigned discovery=0u;discovery<2u;++discovery) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("propagates every selected legacy allocation refusal kind=%u discovery=%u capacity=%u",kind,discovery,capacity) {
        blob=charset_font_blob(kind); check_not_null(blob); charset_font_file(blob,path,&created);
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(charset_font_operation(discovery,allocator,charset_font_bytes(blob),path,&font,&asset),CLEARTTY_OK);
        size_t calls=memory.calls; check_true(calls>1u);
        cleartty_font_destroy(font); font=NULL; cleartty_font_asset_destroy(&asset); check_equal(memory.used,(size_t)0u);
        for (size_t point=1u;point<=calls;++point) {
            memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            check_equal(charset_font_operation(discovery,allocator,charset_font_bytes(blob),path,&font,&asset),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_null(font); check_null(asset.bytes.data); check_equal(memory.calls,point);
            check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        }
    }
    }
    it("admits exact legacy selected peak and rejects one byte less kind=%u discovery=%u",kind,discovery) {
        blob=charset_font_blob(kind); check_not_null(blob); charset_font_file(blob,path,&created);
        stl_allocator allocator=allocation_probe_allocator(&memory);
        check_equal(charset_font_operation(discovery,allocator,charset_font_bytes(blob),path,&font,&asset),CLEARTTY_OK);
        size_t peak=memory.peak;
        cleartty_font_destroy(font); font=NULL; cleartty_font_asset_destroy(&asset); check_equal(memory.used,(size_t)0u);
        memory=(allocation_probe){.limit=peak,.failure=STL_OUT_OF_MEMORY};
        check_equal(charset_font_operation(discovery,allocator,charset_font_bytes(blob),path,&font,&asset),CLEARTTY_OK); check_equal(memory.peak,peak);
        cleartty_font_destroy(font); font=NULL; cleartty_font_asset_destroy(&asset); check_equal(memory.used,(size_t)0u);
        memory=(allocation_probe){.limit=peak-1u,.failure=STL_OUT_OF_MEMORY};
        check_equal(charset_font_operation(discovery,allocator,charset_font_bytes(blob),path,&font,&asset),CLEARTTY_CAPACITY_EXCEEDED);
        check_null(font); check_null(asset.bytes.data); check_equal(memory.used,(size_t)0u);
    }
    if (discovery!=0u) {
    it("retains exact raw asset bytes after removing its file and source blob kind=%u",kind) {
        blob=charset_font_blob(kind); check_not_null(blob); charset_font_file(blob,path,&created);
        check_equal(charset_font_operation(1u,allocation_probe_allocator(&memory),charset_font_bytes(blob),path,&font,&asset),CLEARTTY_OK);
        vstr input=charset_font_bytes(blob); check_equal(asset.bytes.len,input.len); check_equal(asset.bytes.data,input.data,input.len);
        check_equal(memory.used,input.len+1u); check_equal(memory.live,(size_t)1u);
        check_equal(fs_unlink(path),0); created=false; hb_blob_destroy(blob); blob=NULL;
        check_equal(charset_font_operation(0u,cleartty_heap_allocator(),asset.bytes,path,&font,&asset),CLEARTTY_OK);
        cleartty_font_asset_destroy(&asset); check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        bool present=false; check_equal(cleartty_font_has_codepoint(font,kind==0u?0x4e2du:'M',&present),CLEARTTY_OK); check_true(present);
    }
    }
    }
    }
    for (unsigned container=0u;container<2u;++container) {
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("keeps FNT/FON directory output atomic across sequential decoder refusals container=%u capacity=%u",container,capacity) {
        blob=charset_font_blob(container+1u); check_not_null(blob);
        fnt_container directory={0};
        check_equal(font_collect_winfont(allocation_probe_allocator(&memory),charset_font_bytes(blob),&directory),CLEARTTY_OK);
        size_t calls=memory.calls; check_equal(calls,container!=0u?(size_t)2u:(size_t)1u);
        check_equal(memory.used,(size_t)0u); check_equal(memory.live,(size_t)0u);
        for (size_t point=1u;point<=calls;++point) {
            memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
            directory.count=91u;
            check_equal(font_collect_winfont(allocation_probe_allocator(&memory),charset_font_bytes(blob),&directory),
                capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
            check_equal(directory.count,91u); check_equal(memory.calls,point); check_equal(memory.used,(size_t)0u);
        }
    }
    }
    }
    it("requires explicit preflight allocation policy even for a non-FNT input") {
        stl_allocator absent={0}; fnt_container directory={.count=91u}; vstr empty={0};
        check_equal(font_collect_winfont(absent,empty,&directory),CLEARTTY_INVALID_ARGUMENT); check_equal(directory.count,91u);
        check_equal(font_preflight_winfont(absent,empty),CLEARTTY_INVALID_ARGUMENT);
        check_equal(font_collect_winfont(allocation_probe_allocator(&memory),empty,NULL),CLEARTTY_INVALID_ARGUMENT);
        check_equal(memory.calls,(size_t)0u);
    }
}
