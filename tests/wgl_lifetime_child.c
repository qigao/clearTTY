#include <windows.h>
#include <GL/gl.h>
#include <string.h>
#include <stdbool.h>
#include <bcrypt.h>
#include <commctrl.h>

typedef HGLRC (WINAPI *create_context_fn)(HDC, HGLRC, const int *);
typedef GLuint (APIENTRY *create_shader_fn)(GLenum);
typedef void (APIENTRY *shader_source_fn)(GLuint, GLsizei, const char *const *, const GLint *);
typedef void (APIENTRY *compile_shader_fn)(GLuint);
typedef void (APIENTRY *get_shader_fn)(GLuint, GLenum, GLint *);
typedef void (APIENTRY *delete_shader_fn)(GLuint);
typedef GLuint (APIENTRY *create_program_fn)(void);
typedef void (APIENTRY *attach_shader_fn)(GLuint, GLuint);
typedef void (APIENTRY *link_program_fn)(GLuint);
typedef void (APIENTRY *get_program_fn)(GLuint, GLenum, GLint *);
typedef void (APIENTRY *delete_program_fn)(GLuint);

/* Small explicit API subset, with no shared loader state. PROC is the Win32
 * extension boundary; the union keeps the ABI-sized function pointer carrier. */
#define WGL_LOAD(type, name, symbol) \
    union { PROC raw; type typed; } name##_address = {wglGetProcAddress(symbol)}; \
    type name = name##_address.typed

static int compile_baseline_program(void) {
    static const char *source = "#version 430\nlayout(local_size_x=1)in;void main(){}";
    WGL_LOAD(create_shader_fn, create_shader, "glCreateShader");
    WGL_LOAD(shader_source_fn, shader_source, "glShaderSource");
    WGL_LOAD(compile_shader_fn, compile_shader, "glCompileShader");
    WGL_LOAD(get_shader_fn, get_shader, "glGetShaderiv");
    WGL_LOAD(delete_shader_fn, delete_shader, "glDeleteShader");
    WGL_LOAD(create_program_fn, create_program, "glCreateProgram");
    WGL_LOAD(attach_shader_fn, attach_shader, "glAttachShader");
    WGL_LOAD(link_program_fn, link_program, "glLinkProgram");
    WGL_LOAD(get_program_fn, get_program, "glGetProgramiv");
    WGL_LOAD(delete_program_fn, delete_program, "glDeleteProgram");
    GLuint shader, program;
    GLint compiled = GL_FALSE, linked = GL_FALSE;
    if (create_shader == NULL || shader_source == NULL || compile_shader == NULL ||
        get_shader == NULL || delete_shader == NULL || create_program == NULL ||
        attach_shader == NULL || link_program == NULL || get_program == NULL || delete_program == NULL)
        return 23;
    shader = create_shader(0x91b9u); /* GL_COMPUTE_SHADER */
    if (shader == 0u) return 24;
    shader_source(shader, 1, &source, NULL);
    compile_shader(shader);
    get_shader(shader, 0x8b81u, &compiled); /* GL_COMPILE_STATUS */
    program = create_program();
    if (program != 0u && compiled) {
        attach_shader(program, shader);
        link_program(program);
        get_program(program, 0x8b82u, &linked); /* GL_LINK_STATUS */
    }
    if (program != 0u) delete_program(program);
    delete_shader(shader);
    return compiled && linked ? 0 : 25;
}

/* Deliberately independent of ClearTTY/Salts/font/GL loaders. The native CTest
 * fixture uses this baseline to distinguish process/driver teardown faults
 * from the terminal's thread, parser and renderer resource lifetimes. */
static DWORD WINAPI wgl_lifetime(void *argument) {
    static const wchar_t class_name[] = L"ClearTTYWglLifetimeBaseline";
    WNDCLASSW window_class = {0};
    PIXELFORMATDESCRIPTOR format = {0};
    HWND window = NULL;
    HDC dc = NULL;
    HGLRC context = NULL;
    int pixel_format;
    int result = 0;
    window_class.lpfnWndProc = DefWindowProcW;
    window_class.hInstance = GetModuleHandleW(NULL);
    window_class.lpszClassName = class_name;
    if (RegisterClassW(&window_class) == 0u) return 2;
    window = CreateWindowExW(0u, class_name, L"WGL lifetime baseline", WS_OVERLAPPEDWINDOW,
        0, 0, 64, 64, NULL, NULL, window_class.hInstance, NULL);
    if (window == NULL) { result = 3; goto cleanup; }
    dc = GetDC(window);
    if (dc == NULL) { result = 4; goto cleanup; }
    format.nSize = sizeof(format);
    format.nVersion = 1u;
    format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    format.iPixelType = PFD_TYPE_RGBA;
    format.cColorBits = 32u;
    format.cAlphaBits = 8u;
    format.iLayerType = PFD_MAIN_PLANE;
    pixel_format = ChoosePixelFormat(dc, &format);
    if (pixel_format == 0 || !SetPixelFormat(dc, pixel_format, &format)) { result = 5; goto cleanup; }
    context = wglCreateContext(dc);
    if (context == NULL) { result = 6; goto cleanup; }
    if (!wglMakeCurrent(dc, context)) { result = 7; goto cleanup; }
    if (argument != NULL) {
        static const int attributes[] = {0x2091, 4, 0x2092, 3, 0x9126, 1, 0};
        WGL_LOAD(create_context_fn, create_context, "wglCreateContextAttribsARB");
        HGLRC modern;
        if (create_context == NULL) { result = 19; goto cleanup; }
        modern = create_context(dc, NULL, attributes);
        if (modern == NULL) { result = 20; goto cleanup; }
        if (!wglMakeCurrent(NULL, NULL) || !wglDeleteContext(context)) {
            (void)wglDeleteContext(modern); result = 21; goto cleanup;
        }
        context = modern;
        if (!wglMakeCurrent(dc, context)) { result = 22; goto cleanup; }
        result = compile_baseline_program();
        if (result != 0) goto cleanup;
    }
    glClearColor(0.f, 0.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFinish();
    if (glGetError() != GL_NO_ERROR) { result = 8; goto cleanup; }
    if (!SwapBuffers(dc)) result = 9;
cleanup:
    if (context != NULL) {
        if (!wglMakeCurrent(NULL, NULL) && result == 0) result = 10;
        if (!wglDeleteContext(context) && result == 0) result = 11;
    }
    if (dc != NULL && ReleaseDC(window, dc) == 0 && result == 0) result = 12;
    if (window != NULL && !DestroyWindow(window) && result == 0) result = 13;
    if (!UnregisterClassW(class_name, window_class.hInstance) && result == 0) result = 14;
    return (DWORD)result;
}

static DWORD WINAPI recreate_on_worker(void *argument) {
    unsigned repetition;
    for (repetition = 0u; repetition < 3u; ++repetition) {
        DWORD result = wgl_lifetime(argument);
        if (result != 0u) return result;
    }
    return 0u;
}

int main(int argc, char **argv) {
    bool worker, modern = false, recreate = false;
    unsigned repetition, repetitions = 1u;
    HWND tab_owner = NULL;
    if (argc == 1) return (int)wgl_lifetime(NULL);
    worker = argc == 2 && strcmp(argv[1], "--worker") == 0;
    if (argc == 2 && strcmp(argv[1], "--tab-worker") == 0) {
        INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_TAB_CLASSES};
        if (!InitCommonControlsEx(&controls)) return 26;
        tab_owner = CreateWindowExW(0u, L"STATIC", L"Native tab baseline", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
            0, 0, 64, 64, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (tab_owner == NULL) return 27;
        if (CreateWindowExW(0u, WC_TABCONTROLW, L"Tabs", WS_CHILD | TCS_BOTTOM | TCS_FOCUSNEVER,
            0, 0, 1, 1, tab_owner, NULL, GetModuleHandleW(NULL), NULL) == NULL) {
            (void)DestroyWindow(tab_owner); return 28;
        }
        worker = modern = true;
    }
    if (argc == 2 && strcmp(argv[1], "--modern-worker") == 0) worker = modern = true;
    if (argc == 2 && strcmp(argv[1], "--restart-worker") == 0) {
        worker = modern = true;
        repetitions = 3u;
    }
    if (argc == 2 && strcmp(argv[1], "--recreate-worker") == 0) worker = modern = recreate = true;
    if (argc == 2 && strcmp(argv[1], "--rng-worker") == 0) {
        UCHAR byte;
        if (BCryptGenRandom(NULL, &byte, sizeof(byte), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return 18;
        worker = true;
    }
    if (worker) {
        for (repetition = 0u; repetition < repetitions; ++repetition) {
            HANDLE thread = CreateThread(NULL, 0u, recreate ? recreate_on_worker : wgl_lifetime,
                modern ? &modern : NULL, 0u, NULL);
            DWORD result = 15u;
            if (thread == NULL) { if (tab_owner != NULL) (void)DestroyWindow(tab_owner); return 16; }
            if (WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0)
                (void)GetExitCodeThread(thread, &result);
            (void)CloseHandle(thread);
            if (result != 0u) { if (tab_owner != NULL) (void)DestroyWindow(tab_owner); return (int)result; }
        }
        if (tab_owner != NULL && !DestroyWindow(tab_owner)) return 29;
        return 0;
    }
    return 17;
}
