/* Compile the real renderer so its presentation draw can target a fixture-owned
 * RGBA8 attachment. No copied shader/math or product test hook. */
#include "../src/platform/win32/gl_renderer_win32.c"
#include <cleartty/terminal.h>
#include <tinytest.h>
#include "../src/platform/win32/backdrop_win32.h"
#include <dwmapi.h>

suite("WGL default-background transparency") {
    static HWND window;
    static ATOM window_class;
    static cleartty_gpu_budget budget;
    static cleartty_gl_renderer *renderer, *candidate;
    static cleartty_gl_renderer_config config;
    static cleartty_render_thread_backend backend;
    static bool entered;
    static cleartty_terminal terminal;
    static cleartty_render_state state;
    static GLuint target, texture;
    static uint8_t pixel[4];
    static HWND backplate;
    static ATOM backplate_class;
    static HDC desktop;
    static DPI_AWARENESS_CONTEXT previous_dpi;
    before_each() {
        previous_dpi=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); check_not_null(previous_dpi);
        check_equal(cleartty_gpu_budget_init(&budget,UINT64_C(1073741824)),CLEARTTY_OK);
        WNDCLASSW cls = {0}; cls.style = CS_OWNDC; cls.lpfnWndProc = DefWindowProcW;
        cls.hInstance = GetModuleHandleW(NULL); cls.lpszClassName = L"ClearTTY_Alpha_Test";
        window_class = RegisterClassW(&cls); check_not_equal(window_class,(ATOM)0u);
        window = CreateWindowExW(0,cls.lpszClassName,L"alpha test",WS_POPUP,0,0,64,64,NULL,NULL,cls.hInstance,NULL);
        check_not_null(window);
        static const uint8_t atlas[] = {255u};
        config = (cleartty_gl_renderer_config){.allocator=cleartty_heap_allocator(), .native_window=window,.gpu_budget=&budget,
            .rows=2u,.cols=2u,.cell_width=16u,.cell_height=16u,.atlas_width=1u,.atlas_height=1u,
            .atlas_pixels=atlas,.atlas_length=sizeof(atlas),.background_transparency=.5f,
            .show_cursor=true,.cursor_color=UINT32_C(0xff00ffff),.cursor_text_color=UINT32_C(0x000000ff)};
        check_equal(cleartty_gl_renderer_create(&config,&renderer),CLEARTTY_OK);
        backend = cleartty_gl_renderer_backend(renderer);
        check_equal(backend.thread_enter(renderer),CLEARTTY_OK); entered = true;
        check_equal(cleartty_terminal_init(cleartty_heap_allocator(),&terminal,2u,2u),CLEARTTY_OK);
        terminal.screen.cell_width = terminal.screen.cell_height = 16u;
        check_equal(cleartty_render_state_init(cleartty_heap_allocator(),&state,2u,2u),CLEARTTY_OK);
        size_t copied;
        check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible = false;
        for (size_t i=0u;i<4u;++i) state.cells[i].background=UINT32_C(0xffffffff);
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
        /* Exercise the exact native-output shader without depending on a
         * hidden window's front-buffer preservation. These GPU objects are
         * fixture-owned and released before the production context is closed. */
        renderer->gl.GenTextures(1,&texture); renderer->gl.BindTexture(GL_TEXTURE_2D,texture);
        renderer->gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
        renderer->gl.GenFramebuffers(1,&target); renderer->gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,target);
        renderer->gl.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
        check_equal(renderer->gl.CheckFramebufferStatus(GL_DRAW_FRAMEBUFFER),(GLenum)GL_FRAMEBUFFER_COMPLETE);
        check_equal(gl_check(renderer),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0xffffffff),0u),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
    }
    after_each() {
        if (desktop!=NULL) { check_equal(ReleaseDC(NULL,desktop),1); desktop=NULL; }
        if (entered) {
            if (target!=0u) renderer->gl.DeleteFramebuffers(1,&target);
            if (texture!=0u) renderer->gl.DeleteTextures(1,&texture);
            backend.thread_exit(renderer); entered = false;
        }
        target = texture = 0u;
        check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate = NULL;
        check_equal(cleartty_gl_renderer_destroy(renderer),CLEARTTY_OK); renderer = NULL;
        cleartty_render_state_destroy(&state); cleartty_terminal_destroy(&terminal);
        if (window!=NULL) { check_true(DestroyWindow(window)!=0); window=NULL; }
        if (backplate!=NULL) { check_true(DestroyWindow(backplate)!=0); backplate=NULL; }
        if (backplate_class!=0u) {
            check_true(UnregisterClassW(L"ClearTTY_Alpha_Backplate",GetModuleHandleW(NULL))!=0); backplate_class=0u;
        }
        if (window_class!=0u) {
            check_true(UnregisterClassW(L"ClearTTY_Alpha_Test",GetModuleHandleW(NULL))!=0); window_class=0u;
        }
        check_equal(cleartty_gpu_budget_destroy(&budget),CLEARTTY_OK);
        if (previous_dpi!=NULL) { check_not_null(SetThreadDpiAwarenessContext(previous_dpi)); previous_dpi=NULL; }
    }
    group("alpha raster and native-output pixels:") {
    it("replaces per-pane defaults once and converts linear premultiplication for the compositor") {
        state.cells[0].background=UINT32_C(0xff0000ff); state.cells[1].background=UINT32_C(0x00ff00ff);
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0x0000ffff),0u),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        check_equal(cleartty_gl_renderer_read_pixels(renderer,4u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_true(abs((int)pixel[0]-188)<=1); check_equal(pixel[2],(uint8_t)0u);
        check_true(abs((int)pixel[3]-128)<=1); /* Not doubled-alpha191. */
        check_equal(gl_composite_present(renderer,target),CLEARTTY_OK); renderer->gl.BindFramebuffer(GL_READ_FRAMEBUFFER,target);
        check_equal(cleartty_gl_renderer_read_pixels(renderer,4u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_true(abs((int)pixel[0]-128)<=1); check_equal(pixel[1],(uint8_t)0u); check_equal(pixel[2],(uint8_t)0u);
        check_true(abs((int)pixel[3]-128)<=1);
        check_equal(cleartty_gl_renderer_read_pixels(renderer,20u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_true(abs((int)pixel[1]-128)<=1); check_equal(pixel[0],(uint8_t)0u);
        check_equal(cleartty_gl_renderer_read_pixels(renderer,40u,40u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        check_true(abs((int)pixel[2]-128)<=1); check_equal(pixel[0],(uint8_t)0u);
    }
    it("retains opaque explicit inverse and selection-style backgrounds cursor and full-coverage text") {
        state.cells[0].background=UINT32_C(0x0000ffff); state.cells[0].attrs|=CLEARTTY_ATTR_BACKGROUND_SET;
        state.cells[1].foreground=UINT32_C(0xff0000ff); state.cells[1].attrs|=CLEARTTY_ATTR_INVERSE;
        state.cursor_visible=true; state.cursor_row=1u; state.cursor_col=1u; state.cursor_style=CLEARTTY_CURSOR_STEADY_BLOCK;
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
        cleartty_cell_text ink={.glyph_w=1u,.glyph_h=1u,.grid_y=1u,.color={0u,255u,0u,255u},.flags=CLEARTTY_CELL_SCALED,.padding={8u,8u}};
        check_equal(backend.upload_cells(renderer,&ink,1u),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0xffffffff),1u),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        check_equal(gl_composite_present(renderer,target),CLEARTTY_OK); renderer->gl.BindFramebuffer(GL_READ_FRAMEBUFFER,target);
        const uint32_t x[]={4u,20u,4u,20u}, y[]={58u,58u,42u,42u};
        const uint8_t expected[][4]={{0u,0u,255u,255u},{255u,0u,0u,255u},{0u,255u,0u,255u},{255u,0u,255u,255u}};
        for (size_t i=0u;i<4u;++i) {
            check_equal(cleartty_gl_renderer_read_pixels(renderer,x[i],y[i],1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            check_equal(pixel,expected[i],sizeof(pixel));
        }
    }
    it("keeps below-background images above the default baseline and under explicit backgrounds") {
        const char command[]="\x1b_Ga=T,i=1,p=1,C=1,c=2,r=1,z=-1073741825,f=32,s=1,v=1;AAD/gA==\x1b\\";
        check_equal(cleartty_terminal_feed(&terminal,(const uint8_t *)command,sizeof(command)-1u),CLEARTTY_OK);
        size_t copied; check_equal(cleartty_render_state_sync(&state,&terminal.screen,&copied),CLEARTTY_OK); state.cursor_visible=false;
        check_equal(state.images.count,(size_t)1u);
        uint32_t iw,ih;
        const uint8_t *image=cleartty_image_pixels_data(state.images.draws[0].pixels,&iw,&ih);
        check_not_null(image);
        info("image source=%ux%u RGBA=%u,%u,%u,%u z=%d rect=%g,%g,%g,%g uv=%g,%g,%g,%g clip=%g,%g,%g,%g",
            iw,ih,(unsigned)image[0],(unsigned)image[1],(unsigned)image[2],(unsigned)image[3],state.images.draws[0].z,
            (double)state.images.draws[0].x,(double)state.images.draws[0].y,(double)state.images.draws[0].width,(double)state.images.draws[0].height,
            (double)state.images.draws[0].u,(double)state.images.draws[0].v,(double)state.images.draws[0].uw,(double)state.images.draws[0].vh,
            (double)state.images.draws[0].clip_x,(double)state.images.draws[0].clip_y,(double)state.images.draws[0].clip_width,(double)state.images.draws[0].clip_height);
        state.cells[0].background=UINT32_C(0xffffffff);
        state.cells[1].background=UINT32_C(0x00ff00ff); state.cells[1].attrs|=CLEARTTY_ATTR_BACKGROUND_SET;
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0xffffffff),0u),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        check_equal(gl_composite_present(renderer,target),CLEARTTY_OK); renderer->gl.BindFramebuffer(GL_READ_FRAMEBUFFER,target);
        /* The square image is aspect-fitted at x=.5 cells in the2x1 placement.
         * Sample its first half, rather than the left letterbox margin. */
        check_equal(cleartty_gl_renderer_read_pixels(renderer,12u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        info("below image native RGBA=%u,%u,%u,%u attrs=%u",(unsigned)pixel[0],(unsigned)pixel[1],(unsigned)pixel[2],(unsigned)pixel[3],(unsigned)state.cells[0].attrs);
        check_true(abs((int)pixel[3]-192)<=1);
        check_true(abs((int)pixel[0]-117)<=2); check_true(abs((int)pixel[2]-192)<=1);
        check_equal(cleartty_gl_renderer_read_pixels(renderer,20u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
        const uint8_t green[]={0u,255u,0u,255u}; check_equal(pixel,green,sizeof(pixel));
    }
    it("updates fractions through candidates while retaining context programs and bounded GPU storage") {
        HGLRC context=wglGetCurrentContext(); GLuint program=renderer->present_program;
        uint64_t usage; check_equal(cleartty_gpu_budget_usage(&budget,&usage),CLEARTTY_OK);
        const float fractions[]={0.f,.25f,.75f,1.f,.5f};
        for (size_t i=0u;i<sizeof(fractions)/sizeof(*fractions);++i) {
            config.background_transparency=fractions[i];
            check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_OK);
            check_equal(backend.update(renderer,candidate,2u,2u),CLEARTTY_OK);
            check_equal(cleartty_gl_renderer_destroy(candidate),CLEARTTY_OK); candidate=NULL;
            check_true(wglGetCurrentContext()==context); check_equal(renderer->present_program,program);
            check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
            cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0xffffffff),0u),CLEARTTY_OK);
            check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
            check_equal(gl_composite_present(renderer,target),CLEARTTY_OK); renderer->gl.BindFramebuffer(GL_READ_FRAMEBUFFER,target);
            check_equal(cleartty_gl_renderer_read_pixels(renderer,4u,58u,1u,1u,pixel,sizeof(pixel)),CLEARTTY_OK);
            int expected=(int)lroundf(255.f*(1.f-fractions[i]));
            check_true(abs((int)pixel[3]-expected)<=1); check_true(abs((int)pixel[0]-expected)<=1);
            uint64_t after; check_equal(cleartty_gpu_budget_usage(&budget,&after),CLEARTTY_OK); check_equal(after,usage);
        }
    }
    it("rejects nonfinite and out-of-range fractions without candidate output or GPU-budget changes") {
        uint64_t before,after; check_equal(cleartty_gpu_budget_usage(&budget,&before),CLEARTTY_OK);
        const float invalid[]={NAN,INFINITY,-INFINITY,-.01f,1.01f};
        for (size_t i=0u;i<sizeof(invalid)/sizeof(*invalid);++i) {
            config.background_transparency=invalid[i];
            check_equal(cleartty_gl_renderer_create(&config,&candidate),CLEARTTY_INVALID_ARGUMENT); check_null(candidate);
        }
        check_equal(cleartty_gpu_budget_usage(&budget,&after),CLEARTTY_OK); check_equal(after,before);
    }
    it("validates the entire pass before a default-background prepass can change pixels") {
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0xffffffff),0u),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK);
        uint8_t previous[4]; check_equal(cleartty_gl_renderer_read_pixels(renderer,4u,58u,1u,1u,previous,sizeof(previous)),CLEARTTY_OK);
        for (size_t i=0u;i<4u;++i) state.cells[i].background=UINT32_C(0x000000ff);
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
        pass.steps[2].kind=(cleartty_step_kind)99; backend.frame.submit(renderer,&pass);
        check_equal(cleartty_gl_renderer_last_status(renderer),CLEARTTY_INVALID_DATA);
        /* Read directly: the renderer intentionally remains terminally failed. */
        renderer->gl.ReadPixels(4,58,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        check_equal(pixel,previous,sizeof(pixel));
    }
    }
    group("desktop alpha composition:") {
    it("composites translucent pixels over an owned white backplate without fading opaque ink") {
        WNDCLASSW cls={0}; cls.lpfnWndProc=DefWindowProcW; cls.hInstance=GetModuleHandleW(NULL);
        cls.hbrBackground=(HBRUSH)GetStockObject(WHITE_BRUSH); cls.lpszClassName=L"ClearTTY_Alpha_Backplate";
        backplate_class=RegisterClassW(&cls); check_not_equal(backplate_class,(ATOM)0u);
        RECT work; check_true(SystemParametersInfoW(SPI_GETWORKAREA,0u,&work,0u)!=0);
        check_true(work.right-work.left>=112 && work.bottom-work.top>=112);
        int x=work.left+16,y=work.top+16;
        backplate=CreateWindowExW(WS_EX_NOACTIVATE,cls.lpszClassName,L"private white backplate",WS_POPUP,
            x,y,96,96,NULL,NULL,cls.hInstance,NULL); check_not_null(backplate);
        /* An owned popup is kept above its owner by the window manager. This
         * establishes the actual test topology independently of first-show
         * activation/z-order changes, without touching any other process. */
        SetLastError(ERROR_SUCCESS);
        LONG_PTR previous_owner=SetWindowLongPtrW(window,GWLP_HWNDPARENT,(LONG_PTR)backplate);
        check_true(previous_owner!=0 || GetLastError()==ERROR_SUCCESS);
        check_true(GetWindow(window,GW_OWNER)==backplate);
        check_true(SetWindowPos(backplate,HWND_TOPMOST,x,y,96,96,SWP_NOACTIVATE|SWP_SHOWWINDOW)!=0);
        check_true(RedrawWindow(backplate,NULL,NULL,RDW_INVALIDATE|RDW_ERASE|RDW_UPDATENOW)!=0);
        check_equal(win32_backdrop_apply(window,WIN32_BACKDROP_OPAQUE,WIN32_BACKDROP_TRANSPARENT),CLEARTTY_OK);
        check_true(SetWindowPos(window,HWND_TOPMOST,x,y,64,64,SWP_NOACTIVATE|SWP_SHOWWINDOW)!=0);
        MSG message;
        while (PeekMessageW(&message,backplate,0u,0u,PM_REMOVE)) { (void)TranslateMessage(&message); (void)DispatchMessageW(&message); }
        while (PeekMessageW(&message,window,0u,0u,PM_REMOVE)) { (void)TranslateMessage(&message); (void)DispatchMessageW(&message); }
        for (size_t i=0u;i<4u;++i) state.cells[i].background=UINT32_C(0x808080ff);
        check_equal(backend.upload_snapshot(renderer,&state),CLEARTTY_OK);
        cleartty_cell_text ink={.glyph_w=1u,.glyph_h=1u,.color={0u,255u,0u,255u},.flags=CLEARTTY_CELL_SCALED,.padding={8u,8u}};
        check_equal(backend.upload_cells(renderer,&ink,1u),CLEARTTY_OK);
        cleartty_pass pass; check_equal(cleartty_frame_build(&pass,UINT32_C(0x808080ff),1u),CLEARTTY_OK);
        check_equal(cleartty_render_frame(&backend.frame,&pass),CLEARTTY_OK); check_true(SUCCEEDED(DwmFlush()));
        renderer->gl.BindFramebuffer(GL_READ_FRAMEBUFFER,0u);
        glReadBuffer(GL_FRONT); renderer->gl.ReadPixels(40,40,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        info("native front RGBA=%u,%u,%u,%u visible=%d hit=%d",(unsigned)pixel[0],(unsigned)pixel[1],(unsigned)pixel[2],(unsigned)pixel[3],
            IsWindowVisible(window),WindowFromPoint((POINT){x+40,y+40})==window);
        check_equal(gl_check(renderer),CLEARTTY_OK);
        RECT actual,behind;
        check_true(GetWindowRect(window,&actual)!=0); check_true(GetWindowRect(backplate,&behind)!=0);
        HWND hit=WindowFromPoint((POINT){x+40,y+40});
        DWORD hit_pid=0u; (void)GetWindowThreadProcessId(hit,&hit_pid);
        info("point process=%lu self=%lu",hit_pid,GetCurrentProcessId());
        info("native rect=%ld,%ld,%ld,%ld back=%ld,%ld,%ld,%ld hit_target=%d hit_back=%d above_back=%d exstyle=%lld",
            actual.left,actual.top,actual.right,actual.bottom,behind.left,behind.top,behind.right,behind.bottom,
            hit==window,hit==backplate,GetWindow(backplate,GW_HWNDPREV)==window,(long long)GetWindowLongPtrW(window,GWL_EXSTYLE));
        /* Sample only an established fixture-owned desktop scene. An occluding
         * foreground window makes this acceptance gate fail explicitly; its
         * pixels cannot become evidence about this renderer's composition. */
        check_true(WindowFromPoint((POINT){x+4,y+4})==window);
        check_true(WindowFromPoint((POINT){x+80,y+40})==backplate);
        desktop=GetDC(NULL); check_not_null(desktop);
        COLORREF white=GetPixel(desktop,x+80,y+40),gray=GetPixel(desktop,x+40,y+40),green=GetPixel(desktop,x+4,y+4);
        info("desktop white=%u,%u,%u gray=%u,%u,%u green=%u,%u,%u",
            (unsigned)GetRValue(white),(unsigned)GetGValue(white),(unsigned)GetBValue(white),
            (unsigned)GetRValue(gray),(unsigned)GetGValue(gray),(unsigned)GetBValue(gray),
            (unsigned)GetRValue(green),(unsigned)GetGValue(green),(unsigned)GetBValue(green));
        check_equal(white,RGB(255u,255u,255u));
        check_true(abs((int)GetRValue(gray)-191)<=3); check_true(abs((int)GetGValue(gray)-191)<=3);
        check_true(abs((int)GetBValue(gray)-191)<=3);
        check_equal(green,RGB(0u,255u,0u));
    }
    }
}
