#include <cleartty/gl_renderer.h>
#include <tinytest.h>
#include <windows.h>
#include "allocation_fixture.h"
#include "colr_font_fixture.h"

suite("selected renderer CPU ownership") {
    static HWND window;
    static cleartty_gpu_budget budget;
    static allocation_probe memory;
    static cleartty_gl_renderer *renderer;
    static cleartty_font *font;
    static hb_blob_t *blob;
    static cleartty_gl_renderer_config config;
    before_each() {
        WNDCLASSW cls={0}; cls.style=CS_OWNDC; cls.lpfnWndProc=DefWindowProcW;
        cls.hInstance=GetModuleHandleW(NULL); cls.lpszClassName=L"ClearTTY_CPU_Allocation";
        check_true(RegisterClassW(&cls)!=0 || GetLastError()==ERROR_CLASS_ALREADY_EXISTS);
        window=CreateWindowExW(0,cls.lpszClassName,L"CPU-only renderer",WS_POPUP,0,0,64,64,NULL,NULL,cls.hInstance,NULL);
        check_not_null(window); check_equal(cleartty_gpu_budget_init(&budget,UINT64_MAX),CLEARTTY_OK);
        memory=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        static const uint8_t atlas[4]={255u,128u,64u,0u};
        config=(cleartty_gl_renderer_config){.allocator=allocation_probe_allocator(&memory),.native_window=window,.gpu_budget=&budget,
            .rows=2u,.cols=3u,.cell_width=16u,.cell_height=16u,.atlas_width=2u,.atlas_height=2u,
            .atlas_pixels=atlas,.atlas_length=sizeof(atlas),.cursor_color=UINT32_C(0xffffffff),.cursor_text_color=UINT32_C(0x000000ff)};
    }
    after_each() {
        check_equal(cleartty_gl_renderer_destroy(renderer),CLEARTTY_OK); renderer=NULL;
        cleartty_font_destroy(font); font=NULL;
        if (blob!=NULL) hb_blob_destroy(blob); blob=NULL;
        check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
        uint64_t used=1u; check_equal(cleartty_gpu_budget_usage(&budget,&used),CLEARTTY_OK); check_equal(used,UINT64_C(0));
        check_equal(cleartty_gpu_budget_destroy(&budget),CLEARTTY_OK);
        if (window!=NULL) check_true(DestroyWindow(window)!=0); window=NULL;
    }
    it("rejects an absent allocator before publishing any CPU owner") {
        config.allocator=(stl_allocator){0};
        check_equal(cleartty_gl_renderer_create(&config,&renderer),CLEARTTY_INVALID_ARGUMENT);
        check_null(renderer); check_equal(memory.calls,(size_t)0u);
    }
    for (unsigned kind=0u;kind<4u;++kind) {
    it("charges every atlas paint and grid allocation and rolls back all refusal points kind=%u",kind) {
        size_t expected=3u,atlas_bytes=config.atlas_length; uint32_t paints=0u;
        if (kind!=0u) {
            blob=test_colr_font(kind==1u?TEST_COLR_SOLID:TEST_COLR_BLEND_FOREGROUND); check_not_null(blob);
            unsigned length; const char *bytes=hb_blob_get_data(blob,&length);
            const cleartty_font_options options={16u,128u,128u,8u,true};
            if (kind==3u) {
                cleartty_font_source sources[CLEARTTY_FONT_CHAIN_MAX]; const cleartty_font_axes axes={0};
                for (size_t i=0u;i<CLEARTTY_FONT_CHAIN_MAX;++i) sources[i]=(cleartty_font_source){vstr_from_buf(bytes,length),0u};
                check_equal(cleartty_font_create_chain(cleartty_heap_allocator(),sources,CLEARTTY_FONT_CHAIN_MAX,&options,1.f,&axes,0u,&font),CLEARTTY_OK);
            } else check_equal(cleartty_font_create(cleartty_heap_allocator(),vstr_from_buf(bytes,length),&options,&font),CLEARTTY_OK);
            config.font=font; size_t count; const cleartty_paint_instruction *program;
            check_equal(cleartty_font_get_atlas_count(font,&count),CLEARTTY_OK); check_true(count>0u);
            check_equal(cleartty_font_get_paints(font,&program,&paints),CLEARTTY_OK);
            if (kind>=2u) check_true(paints>0u);
            if (kind==3u) check_equal(count,(size_t)CLEARTTY_FONT_CHAIN_MAX);
            expected+=count-1u+(paints!=0u?1u:0u); atlas_bytes=0u;
            for (size_t i=0u;i<count;++i) { cleartty_font_atlas atlas; check_equal(cleartty_font_get_atlas_at(font,i,&atlas),CLEARTTY_OK); atlas_bytes+=atlas.length; }
        }
        check_equal(cleartty_gl_renderer_create(&config,&renderer),CLEARTTY_OK);
        check_equal(memory.calls,expected); check_equal(memory.live,expected);
        size_t retained=memory.used;
        check_equal(retained,memory.blocks[0].bytes+atlas_bytes+6u*4u*sizeof(uint32_t)+(size_t)paints*sizeof(cleartty_paint_instruction));
        check_equal(memory.peak,retained);
        check_equal(cleartty_gl_renderer_destroy(renderer),CLEARTTY_OK); renderer=NULL; check_equal(memory.used,(size_t)0u);
        for (unsigned capacity=0u;capacity<2u;++capacity) {
            for (size_t point=1u;point<=expected;++point) {
                memory=(allocation_probe){.limit=SIZE_MAX,.fail_at=point,.failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY};
                check_equal(cleartty_gl_renderer_create(&config,&renderer),capacity!=0u?CLEARTTY_CAPACITY_EXCEEDED:CLEARTTY_OUT_OF_MEMORY);
                check_null(renderer); check_equal(memory.calls,point); check_equal(memory.live,(size_t)0u); check_equal(memory.used,(size_t)0u);
            }
        }
        memory=(allocation_probe){.limit=retained-1u,.failure=STL_OUT_OF_MEMORY};
        check_equal(cleartty_gl_renderer_create(&config,&renderer),CLEARTTY_CAPACITY_EXCEEDED); check_null(renderer); check_equal(memory.used,(size_t)0u);
        memory=(allocation_probe){.limit=retained,.failure=STL_OUT_OF_MEMORY};
        check_equal(cleartty_gl_renderer_create(&config,&renderer),CLEARTTY_OK); check_equal(memory.used,retained);
        /* Construction copies the descriptor; its caller's value is not retained. */
        config.allocator=(stl_allocator){0};
        check_equal(cleartty_gl_renderer_destroy(renderer),CLEARTTY_OK); renderer=NULL; check_equal(memory.used,(size_t)0u);
    }
    }
}
