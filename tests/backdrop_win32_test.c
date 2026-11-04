#include "../src/platform/win32/backdrop_win32.h"
#include <dwmapi.h>
#include <tinytest.h>

typedef struct backdrop_thread_request { HWND window; gty_status status; } backdrop_thread_request;
static DWORD WINAPI backdrop_foreign_query(void *context) {
    backdrop_thread_request *request = context;
    request->status = gty_win32_backdrop_check(request->window,GTY_WIN32_BACKDROP_TRANSPARENT);
    return 0u;
}
suite("private Win32 backdrop admission and native ownership") {
    static HWND window, child, layered;
    static ATOM window_class;
    static HANDLE thread;
    static backdrop_thread_request request;
    before_each() {
        WNDCLASSW cls = {0};
        cls.style = CS_OWNDC;
        cls.lpfnWndProc = DefWindowProcW;
        cls.hInstance = GetModuleHandleW(NULL);
        cls.lpszClassName = L"ClearTTY_Backdrop_Test";
        window_class = RegisterClassW(&cls); check_not_equal(window_class,(ATOM)0u);
        window = CreateWindowExW(0,cls.lpszClassName,L"backdrop admission",WS_OVERLAPPEDWINDOW,
            0,0,96,96,NULL,NULL,cls.hInstance,NULL); check_not_null(window);
    }
    after_each() {
        if (thread != NULL) {
            check_equal(WaitForSingleObject(thread,3000u),(DWORD)WAIT_OBJECT_0);
            check_true(CloseHandle(thread) != 0); thread = NULL;
        }
        if (child != NULL) { check_true(DestroyWindow(child) != 0); child = NULL; }
        if (layered != NULL) { check_true(DestroyWindow(layered) != 0); layered = NULL; }
        if (window != NULL) { check_true(DestroyWindow(window) != 0); window = NULL; }
        if (window_class != 0u) {
            check_true(UnregisterClassW(L"ClearTTY_Backdrop_Test",GetModuleHandleW(NULL)) != 0); window_class = 0u;
        }
    }
    it("rejects invalid modes HWNDs child windows and layered surfaces before mutation") {
        LONG_PTR style = GetWindowLongPtrW(window,GWL_STYLE);
        check_equal(gty_win32_backdrop_check(window,GTY_WIN32_BACKDROP_OPAQUE),GTY_OK);
        check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_OPAQUE,GTY_WIN32_BACKDROP_OPAQUE),GTY_OK);
        check_equal(gty_win32_backdrop_check(NULL,GTY_WIN32_BACKDROP_OPAQUE),GTY_INVALID_ARGUMENT);
        check_equal(gty_win32_backdrop_check(window,(gty_win32_backdrop)-1),GTY_INVALID_ARGUMENT);
        check_equal(gty_win32_backdrop_apply(window,(gty_win32_backdrop)3,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_INVALID_ARGUMENT);
        check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_OPAQUE,(gty_win32_backdrop)3),GTY_INVALID_ARGUMENT);
        child = CreateWindowExW(0,L"STATIC",L"child",WS_CHILD,0,0,10,10,window,NULL,GetModuleHandleW(NULL),NULL);
        check_not_null(child);
        check_equal(gty_win32_backdrop_check(child,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_INVALID_ARGUMENT);
        layered = CreateWindowExW(WS_EX_LAYERED,L"STATIC",L"layered",WS_POPUP,0,0,10,10,NULL,NULL,GetModuleHandleW(NULL),NULL);
        check_not_null(layered);
        check_equal(gty_win32_backdrop_check(layered,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_INVALID_STATE);
        check_equal(GetWindowLongPtrW(window,GWL_STYLE),style);
    }
    it("requires the HWND's GUI owner thread and joins the foreign reader before destruction") {
        request = (backdrop_thread_request){window,GTY_OK};
        thread = CreateThread(NULL,0u,backdrop_foreign_query,&request,0u,NULL); check_not_null(thread);
        check_equal(WaitForSingleObject(thread,3000u),(DWORD)WAIT_OBJECT_0);
        check_equal(request.status,GTY_INVALID_STATE);
        check_equal(gty_win32_backdrop_check(window,GTY_WIN32_BACKDROP_OPAQUE),GTY_OK);
    }
    it("enables reapplications of framebuffer transparency and explicitly returns to opaque") {
        BOOL composition;
        check_true(SUCCEEDED(DwmIsCompositionEnabled(&composition)));
        if (!composition) {
            check_equal(gty_win32_backdrop_check(window,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_DEPENDENCY_ERROR);
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_OPAQUE,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_DEPENDENCY_ERROR);
        } else {
            check_equal(gty_win32_backdrop_check(window,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_OK);
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_OPAQUE,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_OK);
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_TRANSPARENT,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_OK);
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_TRANSPARENT,GTY_WIN32_BACKDROP_OPAQUE),GTY_OK);
        }
        check_equal(GetWindowLongPtrW(window,GWL_EXSTYLE) & WS_EX_LAYERED,(LONG_PTR)0);
    }
    it("sets the explicit Acrylic attribute when supported and refuses unavailable native capability") {
        DWORD value;
        BOOL composition;
        check_true(SUCCEEDED(DwmIsCompositionEnabled(&composition)));
        HRESULT capability = DwmGetWindowAttribute(window,DWMWA_SYSTEMBACKDROP_TYPE,&value,sizeof(value));
        if (!composition || FAILED(capability)) {
            check_equal(gty_win32_backdrop_check(window,GTY_WIN32_BACKDROP_ACRYLIC),GTY_DEPENDENCY_ERROR);
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_OPAQUE,GTY_WIN32_BACKDROP_ACRYLIC),GTY_DEPENDENCY_ERROR);
        } else {
            check_equal(gty_win32_backdrop_check(window,GTY_WIN32_BACKDROP_ACRYLIC),GTY_OK);
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_OPAQUE,GTY_WIN32_BACKDROP_ACRYLIC),GTY_OK);
            check_true(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_SYSTEMBACKDROP_TYPE,&value,sizeof(value))));
            check_equal(value,(DWORD)DWMSBT_TRANSIENTWINDOW);
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_ACRYLIC,GTY_WIN32_BACKDROP_ACRYLIC),GTY_OK);
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_ACRYLIC,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_OK);
            check_true(SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_SYSTEMBACKDROP_TYPE,&value,sizeof(value))));
            check_equal(value,(DWORD)DWMSBT_NONE);
        }
    }
    it("releases temporary GDI regions across repeated transitions without changing window style") {
        BOOL composition;
        check_true(SUCCEEDED(DwmIsCompositionEnabled(&composition)));
        if (!composition) {
            check_equal(gty_win32_backdrop_check(window,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_DEPENDENCY_ERROR);
        } else {
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_OPAQUE,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_OK);
            check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_TRANSPARENT,GTY_WIN32_BACKDROP_OPAQUE),GTY_OK);
            DWORD gdi = GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS); check_greater(gdi,(DWORD)0u);
            LONG_PTR style = GetWindowLongPtrW(window,GWL_STYLE);
            for (unsigned i = 0u; i < 32u; ++i) {
                check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_OPAQUE,GTY_WIN32_BACKDROP_TRANSPARENT),GTY_OK);
                check_equal(gty_win32_backdrop_apply(window,GTY_WIN32_BACKDROP_TRANSPARENT,GTY_WIN32_BACKDROP_OPAQUE),GTY_OK);
            }
            check_equal(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS),gdi);
            check_equal(GetWindowLongPtrW(window,GWL_STYLE),style);
        }
    }
}
