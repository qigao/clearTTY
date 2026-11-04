#include <cleartty/gl_renderer.h>
#include <cleartty/terminal.h>
#include <tinytest.h>
#include <windows.h>
#include <glad/glad.h>
#include <string.h>
#include "allocation_fixture.h"

static HWND budget_window(void) {
    WNDCLASSW cls = {0};
    cls.style = CS_OWNDC; cls.lpfnWndProc = DefWindowProcW;
    cls.hInstance = GetModuleHandleW(NULL); cls.lpszClassName = L"ClearTTY_GPU_Budget";
    if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return NULL;
    return CreateWindowExW(0,cls.lpszClassName,L"GPU budget fixture",WS_POPUP,
        0,0,64,64,NULL,NULL,cls.hInstance,NULL);
}
static gty_gl_renderer_config budget_config(HWND window, gty_gpu_budget *budget, bool rgba) {
    static const uint8_t atlas[16] = {255u,255u,255u,255u};
    gty_gl_renderer_config config = {.allocator=gty_heap_allocator(), .native_window=window,.gpu_budget=budget,
        .rows=2u,.cols=2u,.cell_width=16u,.cell_height=16u,
        .atlas_width=2u,.atlas_height=2u,.atlas_pixels=atlas,
        .atlas_length=rgba ? 16u : 4u,.atlas_format=rgba ? GTY_ATLAS_RGBA8 : GTY_ATLAS_R8,
        .cursor_color=UINT32_C(0xffffffff),.cursor_text_color=UINT32_C(0x000000ff)};
    return config;
}
static uint64_t budget_base(bool rgba) {
    return 4u*sizeof(gty_cell_text)+4u*16u+sizeof(gty_paint_instruction)+(rgba ? 16u : 4u);
}
suite("WGL process GPU storage admission") {
    static HWND windows[2];
    static HDC dc[2];
    static HGLRC contexts[2];
    static bool entered[2];
    static gty_gl_renderer *renderers[2], *candidate;
    static gty_render_thread_backend backends[2];
    static gty_gpu_budget budget, other;
    static gty_terminal terminal;
    static gty_render_state state;
    static allocation_probe cpu[2];
    before_each() {
        for (size_t i=0u;i<2u;++i) cpu[i]=(allocation_probe){.limit=SIZE_MAX,.failure=STL_OUT_OF_MEMORY};
        windows[0] = budget_window(); check_not_null(windows[0]);
        windows[1] = budget_window(); check_not_null(windows[1]);
    }
    after_each() {
        for (size_t i = 0u; i < 2u; ++i) {
            if (entered[i]) {
                check_true(wglMakeCurrent(dc[i],contexts[i]) != 0);
                backends[i].thread_exit(renderers[i]);
            }
            entered[i] = false; dc[i] = NULL; contexts[i] = NULL;
            check_equal(gty_gl_renderer_destroy(renderers[i]),GTY_OK); renderers[i] = NULL;
        }
        check_equal(gty_gl_renderer_destroy(candidate),GTY_OK); candidate = NULL;
        for (size_t i=0u;i<2u;++i) { check_equal(cpu[i].used,(size_t)0u); check_equal(cpu[i].live,(size_t)0u); }
        gty_render_state_destroy(&state); gty_terminal_destroy(&terminal);
        if (budget.limit != 0u) {
            uint64_t used = 1u; check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK);
            check_equal(used,UINT64_C(0)); check_equal(gty_gpu_budget_destroy(&budget),GTY_OK);
        }
        if (other.limit != 0u) check_equal(gty_gpu_budget_destroy(&other),GTY_OK);
        for (size_t i = 0u; i < 2u; ++i) {
            if (windows[i] != NULL) check_true(DestroyWindow(windows[i]) != 0);
            windows[i] = NULL;
        }
    }
    for (unsigned capacity=0u;capacity<2u;++capacity) {
    it("preserves selected CPU failure through context-entry cleanup capacity=%u",capacity) {
        check_equal(gty_gpu_budget_init(&budget,UINT64_MAX),GTY_OK);
        gty_gl_renderer_config config=budget_config(windows[0],&budget,false); config.allocator=allocation_probe_allocator(&cpu[0]);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0]=gty_gl_renderer_backend(renderers[0]);
        size_t retained=cpu[0].used; cpu[0].fail_at=cpu[0].calls+1u;
        cpu[0].failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        gty_status expected=capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY;
        check_equal(backends[0].thread_enter(renderers[0]),expected);
        check_equal(gty_gl_renderer_last_status(renderers[0]),expected); check_true(wglGetCurrentContext()==NULL);
        check_equal(cpu[0].used,retained);
        uint64_t used=1u; check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK); check_equal(used,UINT64_C(0));
    }
    it("refuses CPU resize before GPU submission and retains the old owner capacity=%u",capacity) {
        check_equal(gty_gpu_budget_init(&budget,UINT64_MAX),GTY_OK);
        gty_gl_renderer_config config=budget_config(windows[0],&budget,false); config.allocator=allocation_probe_allocator(&cpu[0]);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK); backends[0]=gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0]=true;
        dc[0]=wglGetCurrentDC(); contexts[0]=wglGetCurrentContext();
        uint64_t before; check_equal(gty_gpu_budget_usage(&budget,&before),GTY_OK); size_t retained=cpu[0].used;
        cpu[0].fail_at=cpu[0].calls+1u; cpu[0].failure=capacity!=0u?STL_CAPACITY_EXCEEDED:STL_OUT_OF_MEMORY;
        check_equal(backends[0].resize(renderers[0],3u,3u),capacity!=0u?GTY_CAPACITY_EXCEEDED:GTY_OUT_OF_MEMORY);
        check_equal(gty_gl_renderer_last_status(renderers[0]),GTY_OK); check_equal(cpu[0].used,retained);
        uint64_t after; check_equal(gty_gpu_budget_usage(&budget,&after),GTY_OK); check_equal(after,before);
        check_equal(backends[0].resize(renderers[0],2u,2u),GTY_OK);
    }
    }
    for (unsigned resize=0u;resize<2u;++resize) {
    it("moves candidate CPU storage while retaining each metadata allocator resize=%u",resize) {
        check_equal(gty_gpu_budget_init(&budget,UINT64_MAX),GTY_OK);
        gty_gl_renderer_config config=budget_config(windows[0],&budget,false); config.allocator=allocation_probe_allocator(&cpu[0]);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK); backends[0]=gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0]=true;
        dc[0]=wglGetCurrentDC(); contexts[0]=wglGetCurrentContext();
        size_t metadata=cpu[0].blocks[0].bytes, old_calls=cpu[0].calls;
        config=budget_config(windows[0],&budget,true); config.allocator=allocation_probe_allocator(&cpu[1]);
        if (resize!=0u) config.rows=3u;
        check_equal(gty_gl_renderer_create(&config,&candidate),GTY_OK);
        check_equal(backends[0].update(renderers[0],candidate,config.cols,config.rows),GTY_OK);
        check_equal(cpu[0].used,metadata); check_equal(cpu[0].live,(size_t)1u);
        check_equal(gty_gl_renderer_destroy(candidate),GTY_OK); candidate=NULL;
        check_equal(cpu[1].live,(size_t)2u);
        cpu[0].fail_at=old_calls+1u;
        size_t new_calls=cpu[1].calls;
        check_equal(backends[0].resize(renderers[0],3u,3u),GTY_OK);
        check_equal(cpu[0].calls,old_calls); check_equal(cpu[1].calls,new_calls+1u);
        check_equal(gty_gl_renderer_last_status(renderers[0]),GTY_OK);
    }
    }
    it("requires an active explicit budget for CPU candidate creation") {
        gty_gl_renderer_config config = budget_config(windows[0],NULL,false);
        check_equal(gty_gl_renderer_create(&config,&candidate),GTY_INVALID_ARGUMENT);
        config.gpu_budget = &budget;
        check_equal(gty_gl_renderer_create(&config,&candidate),GTY_INVALID_STATE);
        check_equal(gty_gpu_budget_init(&budget,budget_base(false)),GTY_OK);
        check_equal(gty_gl_renderer_create(&config,&candidate),GTY_OK);
        uint64_t used = 1u; check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK);
        check_equal(used,UINT64_C(0));
    }
    for (unsigned rgba = 0u; rgba < 2u; ++rgba) {
    for (unsigned exact = 0u; exact < 2u; ++exact) {
    it("charges all initial buffers and R8/RGBA atlas rgba=%u exact=%u",rgba,exact) {
        uint64_t bytes = budget_base(rgba != 0u), used;
        check_equal(gty_gpu_budget_init(&budget,bytes-(exact == 0u ? 1u : 0u)),GTY_OK);
        gty_gl_renderer_config config = budget_config(windows[0],&budget,rgba != 0u);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0] = gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),exact != 0u ? GTY_OK : GTY_CAPACITY_EXCEEDED);
        entered[0] = wglGetCurrentContext() != NULL;
        dc[0] = wglGetCurrentDC(); contexts[0] = wglGetCurrentContext();
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK);
        check_equal(used,exact != 0u ? bytes : UINT64_C(0));
        check_equal(gty_gl_renderer_last_status(renderers[0]),exact != 0u ? GTY_OK : GTY_CAPACITY_EXCEEDED);
    }
    }
    }
    for (unsigned exact = 0u; exact < 2u; ++exact) {
    it("shares capacity across two independent WGL contexts exact=%u",exact) {
        uint64_t base = budget_base(false), used;
        check_equal(gty_gpu_budget_init(&budget,2u*base-(exact == 0u ? 1u : 0u)),GTY_OK);
        for (size_t i = 0u; i < 2u; ++i) {
            gty_gl_renderer_config config = budget_config(windows[i],&budget,false);
            check_equal(gty_gl_renderer_create(&config,&renderers[i]),GTY_OK);
            backends[i] = gty_gl_renderer_backend(renderers[i]);
            check_equal(backends[i].thread_enter(renderers[i]),i == 1u && exact == 0u ? GTY_CAPACITY_EXCEEDED : GTY_OK);
            entered[i] = wglGetCurrentContext() != NULL;
            dc[i] = wglGetCurrentDC(); contexts[i] = wglGetCurrentContext();
            if (entered[i]) check_true(wglMakeCurrent(NULL,NULL) != 0);
        }
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK);
        check_equal(used,exact != 0u ? 2u*base : base);
    }
    }
    for (unsigned exact = 0u; exact < 2u; ++exact) {
    it("charges the old and new grid storage peak exact=%u",exact) {
        uint64_t base = budget_base(false), used;
        uint64_t peak = base+6u*sizeof(gty_cell_text);
        check_equal(gty_gpu_budget_init(&budget,peak-(exact == 0u ? 1u : 0u)),GTY_OK);
        gty_gl_renderer_config config = budget_config(windows[0],&budget,false);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0] = gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0] = true;
        dc[0] = wglGetCurrentDC(); contexts[0] = wglGetCurrentContext();
        check_equal(backends[0].resize(renderers[0],3u,2u),exact != 0u ? GTY_OK : GTY_CAPACITY_EXCEEDED);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK);
        check_equal(used,exact != 0u ? base+2u*(sizeof(gty_cell_text)+16u) : base);
        check_equal(gty_gl_renderer_last_status(renderers[0]),exact != 0u ? GTY_OK : GTY_CAPACITY_EXCEEDED);
    }
    }
    it("retains a submitted reservation after a GL error until teardown") {
        uint64_t base = budget_base(false), used;
        check_equal(gty_gpu_budget_init(&budget,base*4u),GTY_OK);
        gty_gl_renderer_config config = budget_config(windows[0],&budget,false);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0] = gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0] = true;
        dc[0] = wglGetCurrentDC(); contexts[0] = wglGetCurrentContext();
        glBindBuffer((GLenum)0xffffffffu,0u);
        check_equal(backends[0].resize(renderers[0],3u,2u),GTY_DEPENDENCY_ERROR);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK);
        check_equal(used,base+6u*sizeof(gty_cell_text));
    }
    for (unsigned exact = 0u; exact < 2u; ++exact) {
    it("charges RGBA frame targets before allocation exact=%u",exact) {
        uint64_t base = budget_base(false), used;
        check_equal(gty_gpu_budget_init(&budget,base+64u*64u*4u-(exact == 0u ? 1u : 0u)),GTY_OK);
        gty_gl_renderer_config config = budget_config(windows[0],&budget,false);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0] = gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0] = true;
        dc[0] = wglGetCurrentDC(); contexts[0] = wglGetCurrentContext();
        check_equal(backends[0].frame.begin_frame(renderers[0]),exact != 0u);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK);
        check_equal(used,exact != 0u ? base+64u*64u*4u : base);
        check_equal(gty_gl_renderer_last_status(renderers[0]),exact != 0u ? GTY_OK : GTY_CAPACITY_EXCEEDED);
    }
    }
    for (unsigned exact = 0u; exact < 2u; ++exact) {
    it("charges old plus replacement frame storage exact=%u",exact) {
        uint64_t base = budget_base(false), used;
        check_equal(gty_gpu_budget_init(&budget,base+64u*64u*4u+32u*32u*4u-(exact == 0u ? 1u : 0u)),GTY_OK);
        gty_gl_renderer_config config = budget_config(windows[0],&budget,false);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0] = gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0] = true;
        dc[0] = wglGetCurrentDC(); contexts[0] = wglGetCurrentContext();
        check_true(backends[0].frame.begin_frame(renderers[0]));
        check_true(SetWindowPos(windows[0],NULL,0,0,32,32,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE) != 0);
        check_equal(backends[0].frame.begin_frame(renderers[0]),exact != 0u);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK);
        check_equal(used,exact != 0u ? base+32u*32u*4u : base+64u*64u*4u);
    }
    }
    it("rejects an RGBA atlas replacement before spending its extra channels") {
        uint64_t base = budget_base(false), used;
        check_equal(gty_gpu_budget_init(&budget,base+15u),GTY_OK);
        gty_gl_renderer_config config = budget_config(windows[0],&budget,false);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0] = gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0] = true;
        dc[0] = wglGetCurrentDC(); contexts[0] = wglGetCurrentContext();
        config = budget_config(windows[0],&budget,true);
        check_equal(gty_gl_renderer_create(&config,&candidate),GTY_OK);
        check_equal(backends[0].update(renderers[0],candidate,2u,2u),GTY_CAPACITY_EXCEEDED);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK); check_equal(used,base);
    }
    it("rejects updates across budgets before changing live storage") {
        uint64_t base = budget_base(false), used;
        check_equal(gty_gpu_budget_init(&budget,base*4u),GTY_OK);
        check_equal(gty_gpu_budget_init(&other,base*4u),GTY_OK);
        gty_gl_renderer_config config = budget_config(windows[0],&budget,false);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0] = gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0] = true;
        dc[0] = wglGetCurrentDC(); contexts[0] = wglGetCurrentContext();
        config.gpu_budget = &other;
        check_equal(gty_gl_renderer_create(&config,&candidate),GTY_OK);
        check_equal(backends[0].update(renderers[0],candidate,2u,2u),GTY_INVALID_ARGUMENT);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK); check_equal(used,base);
        check_equal(gty_gpu_budget_usage(&other,&used),GTY_OK); check_equal(used,UINT64_C(0));
        check_equal(gty_gl_renderer_last_status(renderers[0]),GTY_OK);
    }
    for (unsigned exact = 0u; exact < 2u; ++exact) {
    it("charges same-size atlas and paint replacement peaks exact=%u",exact) {
        uint64_t base = budget_base(false), used;
        check_equal(gty_gpu_budget_init(&budget,base+sizeof(gty_paint_instruction)-(exact == 0u ? 1u : 0u)),GTY_OK);
        gty_gl_renderer_config config = budget_config(windows[0],&budget,false);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0] = gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0] = true;
        dc[0] = wglGetCurrentDC(); contexts[0] = wglGetCurrentContext();
        check_equal(gty_gl_renderer_create(&config,&candidate),GTY_OK);
        check_equal(backends[0].update(renderers[0],candidate,2u,2u),exact != 0u ? GTY_OK : GTY_CAPACITY_EXCEEDED);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK); check_equal(used,base);
    }
    }
    for (unsigned exact = 0u; exact < 2u; ++exact) {
    it("charges Kitty pixel textures and releases removed cache entries exact=%u",exact) {
        uint64_t base = budget_base(false), used; size_t copied;
        check_equal(gty_gpu_budget_init(&budget,base+4u-(exact == 0u ? 1u : 0u)),GTY_OK);
        gty_gl_renderer_config config = budget_config(windows[0],&budget,false);
        check_equal(gty_gl_renderer_create(&config,&renderers[0]),GTY_OK);
        backends[0] = gty_gl_renderer_backend(renderers[0]);
        check_equal(backends[0].thread_enter(renderers[0]),GTY_OK); entered[0] = true;
        dc[0] = wglGetCurrentDC(); contexts[0] = wglGetCurrentContext();
        check_equal(gty_terminal_init(gty_heap_allocator(),&terminal,2u,2u),GTY_OK);
        terminal.screen.cell_width = terminal.screen.cell_height = 16u;
        check_equal(gty_render_state_init(gty_heap_allocator(),&state,2u,2u),GTY_OK);
        const char command[] = "\x1b_Ga=T,i=1,C=1,q=2,f=32,s=1,v=1;/wAA/w==\x1b\\";
        check_equal(gty_terminal_feed(&terminal,(const uint8_t *)command,strlen(command)),GTY_OK);
        check_equal(gty_render_state_sync(&state,&terminal.screen,&copied),GTY_OK);
        check_equal(state.images.count,(size_t)1u);
        check_equal(backends[0].upload_snapshot(renderers[0],&state),exact != 0u ? GTY_OK : GTY_CAPACITY_EXCEEDED);
        check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK);
        check_equal(used,exact != 0u ? base+4u : base);
        if (exact != 0u) {
            gty_image_draw_clear(&state.images);
            check_equal(backends[0].upload_snapshot(renderers[0],&state),GTY_OK);
            check_equal(gty_gpu_budget_usage(&budget,&used),GTY_OK); check_equal(used,base);
        }
    }
    }
}
