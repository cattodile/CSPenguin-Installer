// 3D layers: the canvas of before no longer covers the 3D view, and moving parts does not wait for Xwayland's 17 ms clock.
// CSPENGUIN_3D_FIX=0 turns this off.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "csp_windows.h"

static BOOL (WINAPI *o_SwapBuffers)(HDC);

/* Windows that lie on the whole of h, and on what it is in */
static void uncover(HWND h)
{
    RECT all, r, both;
    HWND root = GetAncestor(h, GA_ROOT);
    GetWindowRect(h, &all);
    for (; h && h != root; h = GetAncestor(h, GA_PARENT))
        for (HWND above = GetWindow(h, GW_HWNDPREV); above; above = GetWindow(above, GW_HWNDPREV)) {
            LONG ex = GetWindowLongW(above, GWL_EXSTYLE);
            if ((ex & WS_EX_TRANSPARENT) || !(GetWindowLongW(above, GWL_STYLE) & WS_VISIBLE)) continue;
            if (!GetWindowRect(above, &r) || !IntersectRect(&both, &r, &all) || !EqualRect(&both, &all)) continue;
            SetWindowLongW(above, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
            // only now Wine works out anew what it may copy
            SetWindowPos(above, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_NOREDRAW);
            csp_log("3D view: %p no longer covered by %p", h, above);
        }
}

/* Do not wait for the screen: that wait is on a clock of 17 ms, see above */
static void no_wait(HWND h)
{
    static HWND done;                                       // Wine keeps the setting for each window
    static BOOL (WINAPI *interval)(int);
    if (h == done) return;
    if (!interval) {
        HMODULE gl = GetModuleHandleW(L"opengl32.dll");
        auto get = gl ? (PROC (WINAPI *)(LPCSTR))GetProcAddress(gl, "wglGetProcAddress") : nullptr;
        if (get) interval = (decltype(interval))get("wglSwapIntervalEXT");
    }
    if (interval && interval(0)) done = h;
}

static BOOL WINAPI my_SwapBuffers(HDC dc)
{
    HWND h = WindowFromDC(dc);
    if (h && IsWindowVisible(h)) {
        uncover(h);
        no_wait(h);
    }
    return o_SwapBuffers(dc);
}

void csp_3d_init()
{
    WCHAR env[8];
    if (GetEnvironmentVariableW(L"CSPENGUIN_3D_FIX", env, ARRAYSIZE(env)) && env[0] == L'0') return;
    csp_log("hook SwapBuffers: %s", csp_hook("gdi32.dll", "SwapBuffers", (void *)my_SwapBuffers, (void **)&o_SwapBuffers) ? "ok" : "not imported");
}
