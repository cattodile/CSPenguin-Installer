// Web pages (store, home, notices, login) that went black when Clip Studio painted around them: Wine now leaves out their
// area. CSPENGUIN_WEB_FIX=0 turns this off.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "csp_windows.h"

#define CSP_PAGE L"CSPenguinPage"                             // on the window around a page: its own window procedure

static LRESULT CALLBACK around_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    auto own = (WNDPROC)GetPropW(h, CSP_PAGE);
    if (msg == WM_ERASEBKGND || msg == WM_PAINT) {
        HWND page = FindWindowExW(h, nullptr, L"Chrome_WidgetWin_0", nullptr);
        if (page && IsWindowVisible(page)) {
            if (msg == WM_PAINT) ValidateRect(h, nullptr);
            return msg == WM_ERASEBKGND;
        }
    }
    if (msg == WM_NCDESTROY) {
        RemovePropW(h, CSP_PAGE);
        SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)own);
    }
    return CallWindowProcW(own, h, msg, wp, lp);
}

static void CALLBACK on_window(HWINEVENTHOOK, DWORD, HWND h, LONG object, LONG, DWORD, DWORD)
{
    WCHAR cls[32];
    DWORD pid = 0;
    if (object != OBJID_WINDOW || !GetClassNameW(h, cls, ARRAYSIZE(cls)) || wcscmp(cls, L"Chrome_WidgetWin_0")) return;
    HWND around = GetAncestor(h, GA_PARENT);
    if (!around || around == GetDesktopWindow() || !GetWindowThreadProcessId(around, &pid) || pid != GetCurrentProcessId()) return;

    SetWindowLongW(h, GWL_EXSTYLE, GetWindowLongW(h, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
    if (!GetPropW(around, CSP_PAGE)) {
        SetPropW(around, CSP_PAGE, (HANDLE)GetWindowLongPtrW(around, GWLP_WNDPROC));
        SetWindowLongPtrW(around, GWLP_WNDPROC, (LONG_PTR)around_proc);
    }
    PIXELFORMATDESCRIPTOR pfd = {sizeof(pfd), 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL, PFD_TYPE_RGBA, 32};
    HDC dc = GetDC(around);
    int format = ChoosePixelFormat(dc, &pfd);
    BOOL ok = format && SetPixelFormat(dc, format, &pfd);
    ReleaseDC(around, dc);
    csp_log("page %p in %p: format %d %s", h, around, format, ok ? "set" : "refused");
}

/* Called on the thread that has the main window: the news come with its messages */
void csp_web_init()
{
    static HWINEVENTHOOK hook;
    WCHAR env[8];
    if (hook || (GetEnvironmentVariableW(L"CSPENGUIN_WEB_FIX", env, ARRAYSIZE(env)) && env[0] == L'0')) return;
    hook = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_CREATE, nullptr, on_window, GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
    csp_log("hook for web pages: %s", hook ? "ok" : "failed");
}
