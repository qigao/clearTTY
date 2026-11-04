#include <dwmapi.h>
/* Reentry is sent only to the fixture-owned HWND. No global keyboard/input or
 * desktop compositing assertions; native composition has a separate gate. */
typedef struct startup_appearance_probe {
    gty_app *app;
    unsigned action,menus;
    bool fired,guarded;
    RECT latest;
} startup_appearance_probe;
static startup_appearance_probe appearance_probe;
static LRESULT CALLBACK startup_appearance_reentry(HWND window,UINT message,WPARAM wparam,
    LPARAM lparam,UINT_PTR id,DWORD_PTR context) {
    startup_appearance_probe *p = (startup_appearance_probe *)context;
    if (message == WM_NCDESTROY) (void)RemoveWindowSubclass(window,startup_appearance_reentry,id);
    if (message == WM_SYSCOMMAND && (wparam&0xfff0u) == SC_KEYMENU) { ++p->menus; return 0; }
    if (message == WM_STYLECHANGED && wparam == (WPARAM)GWL_STYLE && !p->fired) {
        p->fired = true; p->guarded = p->app->applying_appearance;
        if (p->action == 1u) {
            RECT rect = p->latest;
            (void)SendMessageW(window,WM_DPICHANGED,MAKEWPARAM(96,96),(LPARAM)&rect);
            (void)SendMessageW(window,WM_DPICHANGED,MAKEWPARAM(120,120),(LPARAM)&rect);
            rect = (RECT){0}; /* The application must have copied, not borrowed. */
            (void)SendMessageW(window,WM_SIZE,SIZE_RESTORED,MAKELPARAM(1,1));
        } else if (p->action == 2u) (void)SendMessageW(window,WM_CLOSE,0u,0);
    }
    return DefSubclassProc(window,message,wparam,lparam);
}
#define GTY_APPEARANCE_HEAD "[font]\nfile=\"" CLEARTTY_PRIMARY_FONT_PATH "\"\nsize_pt=12\n" \
    "[surface]\nrows=4\ncols=40\nscrollback_lines=32\nresize_wait_ms=3000\n" \
    "[limits]\nwindows_max=8\nsessions_max=64\ntabs_max=8\nruntime_threads_max=1024\npanes_per_tab_max=16\ngpu_storage_bytes_max=1073741824\n"
#define GTY_APPEARANCE_OPAQUE GTY_APPEARANCE_HEAD "[window]\nopacity=1\nblur=false\ndecorations=true\n"
#define GTY_APPEARANCE_CLEAR GTY_APPEARANCE_HEAD "[window]\nopacity=0.65\nblur=false\ndecorations=false\n"
#define GTY_APPEARANCE_BLUR GTY_APPEARANCE_HEAD "[window]\nopacity=0.65\nblur=true\ndecorations=false\n"
