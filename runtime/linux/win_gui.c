/* The window part of the Win32 subset (Linux port): the one game window is an SDL_Window that display.c creates and
 * whose event loop feeds the key table and the focus flag below. What the runtime asks of "windows" (is ours in the
 * foreground, minimised, its client size, its title, the state of a virtual key) is answered from that window. */
#define _GNU_SOURCE
#include "windows.h"
#include <SDL3/SDL.h>

static SDL_Window *volatile g_win;
static volatile int g_focused;
static volatile uint8_t g_vk[256];           /* 1 = down: from the window's key events */
static volatile uint8_t g_vk_synth[256];     /* keybd_event (test aids): held until released by keybd_event */

void win_gui_set_window(HWND w) { g_win = (SDL_Window *)w; g_focused = w != NULL; }
void win_gui_focus(int focused) {
    g_focused = focused;
    if (!focused) memset((void *)g_vk, 0, sizeof g_vk);          /* keys held while the focus leaves never see their release */
}

/* SDL scancode -> Win32 virtual key (US layout positions, like the Win32 codes the runtime's key tables use) */
static int vk_of_scancode(int sc) {
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return 'A' + (sc - SDL_SCANCODE_A);
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return '1' + (sc - SDL_SCANCODE_1);
    if (sc == SDL_SCANCODE_0) return '0';
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return VK_F1 + (sc - SDL_SCANCODE_F1);
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) return VK_NUMPAD1 + (sc - SDL_SCANCODE_KP_1);
    switch (sc) {
    case SDL_SCANCODE_KP_0: return VK_NUMPAD0;
    case SDL_SCANCODE_KP_PERIOD: return VK_DECIMAL;
    case SDL_SCANCODE_KP_PLUS: return VK_ADD;
    case SDL_SCANCODE_KP_MINUS: return VK_SUBTRACT;
    case SDL_SCANCODE_KP_MULTIPLY: return VK_MULTIPLY;
    case SDL_SCANCODE_KP_DIVIDE: return VK_DIVIDE;
    case SDL_SCANCODE_KP_ENTER: return VK_RETURN;
    case SDL_SCANCODE_RETURN: return VK_RETURN;
    case SDL_SCANCODE_ESCAPE: return VK_ESCAPE;
    case SDL_SCANCODE_BACKSPACE: return VK_BACK;
    case SDL_SCANCODE_TAB: return VK_TAB;
    case SDL_SCANCODE_SPACE: return VK_SPACE;
    case SDL_SCANCODE_LEFT: return VK_LEFT;
    case SDL_SCANCODE_RIGHT: return VK_RIGHT;
    case SDL_SCANCODE_UP: return VK_UP;
    case SDL_SCANCODE_DOWN: return VK_DOWN;
    case SDL_SCANCODE_INSERT: return VK_INSERT;
    case SDL_SCANCODE_DELETE: return VK_DELETE;
    case SDL_SCANCODE_HOME: return VK_HOME;
    case SDL_SCANCODE_END: return VK_END;
    case SDL_SCANCODE_PAGEUP: return VK_PRIOR;
    case SDL_SCANCODE_PAGEDOWN: return VK_NEXT;
    case SDL_SCANCODE_PAUSE: return VK_PAUSE;
    case SDL_SCANCODE_CAPSLOCK: return VK_CAPITAL;
    case SDL_SCANCODE_PRINTSCREEN: return VK_SNAPSHOT;
    case SDL_SCANCODE_LSHIFT: return VK_LSHIFT;
    case SDL_SCANCODE_RSHIFT: return VK_RSHIFT;
    case SDL_SCANCODE_LCTRL: return VK_LCONTROL;
    case SDL_SCANCODE_RCTRL: return VK_RCONTROL;
    case SDL_SCANCODE_LALT: return VK_LMENU;
    case SDL_SCANCODE_RALT: return VK_RMENU;
    case SDL_SCANCODE_LGUI: return VK_LWIN;
    case SDL_SCANCODE_RGUI: return VK_RWIN;
    case SDL_SCANCODE_SEMICOLON: return VK_OEM_1;
    case SDL_SCANCODE_EQUALS: return VK_OEM_PLUS;
    case SDL_SCANCODE_COMMA: return VK_OEM_COMMA;
    case SDL_SCANCODE_MINUS: return VK_OEM_MINUS;
    case SDL_SCANCODE_PERIOD: return VK_OEM_PERIOD;
    case SDL_SCANCODE_SLASH: return VK_OEM_2;
    case SDL_SCANCODE_GRAVE: return VK_OEM_3;
    case SDL_SCANCODE_LEFTBRACKET: return VK_OEM_4;
    case SDL_SCANCODE_BACKSLASH: return VK_OEM_5;
    case SDL_SCANCODE_RIGHTBRACKET: return VK_OEM_6;
    case SDL_SCANCODE_APOSTROPHE: return VK_OEM_7;
    }
    return 0;
}
void win_gui_key(int sdl_scancode, int down) {
    int vk = vk_of_scancode(sdl_scancode);
    if (!vk) return;
    g_vk[vk] = (uint8_t)down;
    /* the generic codes follow either side */
    if (vk == VK_LSHIFT || vk == VK_RSHIFT) g_vk[VK_SHIFT] = g_vk[VK_LSHIFT] | g_vk[VK_RSHIFT];
    if (vk == VK_LCONTROL || vk == VK_RCONTROL) g_vk[VK_CONTROL] = g_vk[VK_LCONTROL] | g_vk[VK_RCONTROL];
    if (vk == VK_LMENU || vk == VK_RMENU) g_vk[VK_MENU] = g_vk[VK_LMENU] | g_vk[VK_RMENU];
}
SHORT GetAsyncKeyState(int vk) { return (vk >= 0 && vk < 256 && (g_vk[vk] || g_vk_synth[vk])) ? (SHORT)0x8000 : 0; }
SHORT GetKeyState(int vk) { return GetAsyncKeyState(vk); }
void keybd_event(BYTE vk, BYTE scan, DWORD flags, ULONG_PTR extra) { (void)scan; (void)extra; g_vk_synth[vk] = !(flags & KEYEVENTF_KEYUP); }

BOOL GetClientRect(HWND w, LPRECT r) {
    int cw = 0, ch = 0;
    memset(r, 0, sizeof *r);
    if (!w || !SDL_GetWindowSizeInPixels((SDL_Window *)w, &cw, &ch)) return FALSE;
    r->right = cw; r->bottom = ch;
    return TRUE;
}
BOOL SetWindowTextA(HWND w, LPCSTR text) { return w && SDL_SetWindowTitle((SDL_Window *)w, text ? text : ""); }
int GetWindowTextA(HWND w, LPSTR text, int n) {
    const char *t = w ? SDL_GetWindowTitle((SDL_Window *)w) : NULL;
    if (!t || n <= 0) { if (n > 0) text[0] = 0; return 0; }
    snprintf(text, (size_t)n, "%s", t);
    return (int)strlen(text);
}
BOOL IsIconic(HWND w) { return w && (SDL_GetWindowFlags((SDL_Window *)w) & SDL_WINDOW_MINIMIZED) != 0; }
BOOL IsWindowVisible(HWND w) { return w && !(SDL_GetWindowFlags((SDL_Window *)w) & SDL_WINDOW_HIDDEN); }
HWND GetForegroundWindow(void) { return g_win && g_focused ? (HWND)g_win : NULL; }
BOOL SetForegroundWindow(HWND w) { return w && SDL_RaiseWindow((SDL_Window *)w); }
DWORD GetWindowThreadProcessId(HWND w, LPDWORD pid) {
    if (!w) return 0;
    if (pid) *pid = GetCurrentProcessId();
    return GetCurrentThreadId();
}
HWND GetWindow(HWND w, UINT cmd) { (void)w; (void)cmd; return NULL; }
BOOL EnumWindows(WNDENUMPROC fn, LPARAM l) { if (g_win) fn((HWND)g_win, l); return TRUE; }
BOOL ShowWindow(HWND w, int cmd) {
    SDL_Window *s = (SDL_Window *)w;
    if (!s) return FALSE;
    switch (cmd) {
    case SW_HIDE: SDL_HideWindow(s); break;
    case SW_MINIMIZE: case SW_SHOWMINIMIZED: case SW_SHOWMINNOACTIVE: SDL_MinimizeWindow(s); break;
    case SW_SHOWMAXIMIZED: SDL_MaximizeWindow(s); break;
    case SW_RESTORE: SDL_RestoreWindow(s); SDL_ShowWindow(s); break;
    default: SDL_ShowWindow(s); if (IsIconic(w)) SDL_RestoreWindow(s); break;
    }
    return TRUE;
}

/* ---------------------------------------------------------------- OpenGL (WGL names over SDL_GL) */
HWND CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style, int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    (void)ex; (void)cls; (void)name; (void)style; (void)x; (void)y; (void)w; (void)h; (void)parent; (void)menu; (void)inst; (void)param;
    return NULL;
}
HDC GetDC(HWND w) { return (HDC)w; }
int ReleaseDC(HWND w, HDC dc) { (void)w; (void)dc; return 1; }
int ChoosePixelFormat(HDC dc, const PIXELFORMATDESCRIPTOR *pfd) { (void)pfd; return dc ? 1 : 0; }
BOOL SetPixelFormat(HDC dc, int format, const PIXELFORMATDESCRIPTOR *pfd) { (void)format; (void)pfd; return dc != NULL; }
HGLRC wglCreateContext(HDC dc) { return dc ? (HGLRC)SDL_GL_CreateContext((SDL_Window *)dc) : NULL; }
BOOL wglMakeCurrent(HDC dc, HGLRC rc) { return SDL_GL_MakeCurrent((SDL_Window *)dc, (SDL_GLContext)rc); }
BOOL wglDeleteContext(HGLRC rc) { return SDL_GL_DestroyContext((SDL_GLContext)rc); }
static BOOL WINAPI swap_interval_ext(int n) { return SDL_GL_SetSwapInterval(n); }
PROC wglGetProcAddress(LPCSTR name) {
    if (!strcmp(name, "wglSwapIntervalEXT")) return (PROC)swap_interval_ext;
    return (PROC)SDL_GL_GetProcAddress(name);
}
BOOL SwapBuffers(HDC dc) { return dc && SDL_GL_SwapWindow((SDL_Window *)dc); }
