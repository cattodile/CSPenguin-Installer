// Windows and palettes under an X11 window manager: owners, monitor, maximised size.
// CSPENGUIN_WINDOW_FIX=0 turns this off, CSPENGUIN_LOG=1 writes what it does to C:\dcomp-csp.log.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cwchar>

#include "csp_windows.h"

/* All window classes of a program begin with an id of its own. Paint and the launcher share the window code. */
static const struct { const WCHAR *exe, *classes; } PROGRAMS[] = {
    {L"CLIPStudioPaint.exe", L"742DEA58-ED6B-4402-BC11-20DFC6D08040"},
    {L"CLIPStudio.exe",      L"5704E805-3428-4095-8D0D-77ED48B10F70"},
};
static const WCHAR *g_prefix;

static HWND g_main;                 // the main window
static HWND g_level[8];             // the level windows, in the order they were made
static int  g_levels;
static WNDPROC g_proc;              // the window procedure the three main classes share
static ATOM g_atom[16];             // all of its window classes
static int  g_atoms;

static HWND  (WINAPI *o_CreateWindowExW)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static HWND  (WINAPI *o_SetParent)(HWND, HWND);
static int   (WINAPI *o_SetWindowRgn)(HWND, HRGN, BOOL);
static ATOM  (WINAPI *o_RegisterClassExW)(const WNDCLASSEXW *);
static BOOL  (WINAPI *o_SetWindowPlacement)(HWND, const WINDOWPLACEMENT *);
static BOOL  (WINAPI *o_MoveWindow)(HWND, int, int, int, int, BOOL);
static BOOL  (WINAPI *o_ShowWindow)(HWND, int);

static bool is_level(HWND h)
{
    for (int i = 0; i < g_levels; i++) if (g_level[i] == h) return true;
    return false;
}

static bool own_class(LPCWSTR name)
{
    if (!IS_INTRESOURCE(name)) return !wcsncmp(name, g_prefix, wcslen(g_prefix));
    for (int i = 0; i < g_atoms; i++) if (g_atom[i] == (ATOM)(ULONG_PTR)name) return true;
    return false;
}

static RECT work_area(HMONITOR m)
{
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(m, &mi);
    return mi.rcWork;
}

/* The window the user is working in: dialogs belong on its monitor */
static HWND working_window()
{
    HWND h = GetActiveWindow();
    while (h && !(GetWindowLongW(h, GWL_STYLE) & WS_CAPTION)) h = GetWindow(h, GW_OWNER);   // a menu is on its way out
    return h && IsWindowVisible(h) && !IsIconic(h) ? h : g_main;
}

/* A dialog has a title but cannot be minimised; palettes and canvas windows can, and stay where the user put them */
static bool is_dialog(DWORD style)
{
    return (style & WS_CAPTION) == WS_CAPTION && !(style & (WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CHILD));
}

/* If `r` is on another monitor than the user, centre it over the window being worked in. */
static bool bring_near(RECT *r)
{
    HWND at = working_window();
    if (!at) return false;
    HMONITOR want = MonitorFromWindow(at, MONITOR_DEFAULTTONEAREST);
    if (MonitorFromRect(r, MONITOR_DEFAULTTONEAREST) == want) return false;
    RECT a, w = work_area(want);
    GetWindowRect(at, &a);
    IntersectRect(&a, &a, &w);
    if (IsRectEmpty(&a)) a = w;
    int cx = r->right - r->left, cy = r->bottom - r->top;
    int x = (a.left + a.right - cx) / 2, y = (a.top + a.bottom - cy) / 2;
    x = std::max<int>(w.left, std::min<int>(x, w.right - cx));
    y = std::max<int>(w.top, std::min<int>(y, w.bottom - cy));
    SetRect(r, x, y, x + cx, y + cy);
    return true;
}

static void CALLBACK redraw_once(HWND h, UINT, UINT_PTR id, DWORD)
{
    KillTimer(h, id);
    RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
}

static LRESULT CALLBACK window_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    // No frame: all of the window is the program's, whatever size the window manager gives it. (Were the two not equal,
    // Wine would ask for a title bar.)
    if (msg == WM_NCCALCSIZE && wp && IsZoomed(h)) return 0;

    // A canvas pulled out of the main window stays black until something makes it draw itself
    if (msg == WM_SHOWWINDOW && wp && h != g_main && (GetWindowLongW(h, GWL_STYLE) & WS_MAXIMIZEBOX))
        SetTimer(h, (UINT_PTR)redraw_once, 200, redraw_once);

    if (h != g_main && (msg == WM_SHOWWINDOW || msg == WM_DESTROY) && (GetWindowLongW(h, GWL_STYLE) & WS_MAXIMIZEBOX))
        csp_tablet_window(h, msg == WM_SHOWWINDOW && wp);
    lp = csp_tablet_message(msg, lp);

    LRESULT ret = CallWindowProcW(g_proc, h, msg, wp, lp);
    if (msg == WM_GETMINMAXINFO && (GetWindowLongW(h, GWL_STYLE) & WS_MAXIMIZEBOX)) {
        // Maximised is the work area, which is where the window manager puts it, not that and a frame around it
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        RECT w = work_area(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST));
        mm->ptMaxPosition.x = w.left;                       // Wine takes this for a place on the desktop
        mm->ptMaxPosition.y = w.top;
        mm->ptMaxSize.x = w.right - w.left;
        mm->ptMaxSize.y = w.bottom - w.top;
    }
    return ret;
}

static ATOM WINAPI my_RegisterClassExW(const WNDCLASSEXW *wc)
{
    if (!wc || !wc->lpszClassName || IS_INTRESOURCE(wc->lpszClassName) || !own_class(wc->lpszClassName)) return o_RegisterClassExW(wc);
    WNDCLASSEXW c = *wc;
    if (!g_proc) g_proc = wc->lpfnWndProc;                  // the first one is the main window's
    if (g_proc == wc->lpfnWndProc) c.lpfnWndProc = window_proc;
    ATOM a = o_RegisterClassExW(&c);
    if (a && g_atoms < (int)ARRAYSIZE(g_atom)) g_atom[g_atoms++] = a;
    csp_log("class %ls: %x", wc->lpszClassName, a);
    return a;
}

static HWND WINAPI my_CreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR name, DWORD style, int x, int y, int cx, int cy,
                                      HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    if (!g_proc || !cls || (style & WS_CHILD) || !own_class(cls))
        return o_CreateWindowExW(ex, cls, name, style, x, y, cx, cy, parent, menu, inst, param);

    if (g_main && (ex & WS_EX_LAYERED) && (style & ~WS_VISIBLE) == WS_POPUP && g_levels < (int)ARRAYSIZE(g_level)
        && (parent == g_main || is_level(parent))) {
        HWND h = o_CreateWindowExW(ex, cls, name, WS_POPUP, x, y, cx, cy, parent, menu, inst, param);
        if (h) g_level[g_levels++] = h;
        csp_log("level %d is %p, owner %p", g_levels, h, parent);
        return h;
    }

    HWND owner = parent && is_level(parent) ? g_main : parent;
    HWND h = o_CreateWindowExW(ex, cls, name, style, x, y, cx, cy, owner, menu, inst, param);
    if (h && !parent && !g_main) g_main = h, csp_web_init();
    csp_log("window %p style %08lx ex %08lx %d,%d %dx%d owner %p -> %p%s", h, style, ex, x, y, cx, cy, parent, owner,
            h == g_main ? " (main)" : "");
    return h;
}

static HWND WINAPI my_SetParent(HWND h, HWND parent)
{
    if (!is_level(h)) return o_SetParent(h, parent);
    csp_log("level %p now below %p", h, parent);
    return (HWND)SetWindowLongPtrW(h, GWLP_HWNDPARENT, (LONG_PTR)parent);
}

static int WINAPI my_SetWindowRgn(HWND h, HRGN rgn, BOOL redraw)
{
    RECT box;
    if (GetPropA(h, CSP_SHAPED)) {                          // has a better shape already, and gets a new one with its picture
        if (rgn) DeleteObject(rgn);
        return TRUE;
    }
    if (rgn && (IsZoomed(h) || GetRgnBox(rgn, &box) == SIMPLEREGION)) {
        // A plain rectangle can only take something away, by mistake
        DeleteObject(rgn);
        rgn = nullptr;
        if (GetWindowRgnBox(h, &box) == ERROR) return TRUE;
    }
    return o_SetWindowRgn(h, rgn, redraw);
}

/* A window gets its remembered place with one of these two, before it is shown */
static bool is_new_dialog(HWND h)
{
    return h != g_main && !IsWindowVisible(h) && is_dialog(GetWindowLongW(h, GWL_STYLE)) && GetWindow(h, GW_OWNER);
}

static BOOL WINAPI my_MoveWindow(HWND h, int x, int y, int cx, int cy, BOOL paint)
{
    RECT r = {x, y, x + cx, y + cy};
    if (is_new_dialog(h) && bring_near(&r)) {
        csp_log("dialog %p from %d,%d to %ld,%ld", h, x, y, r.left, r.top);
        x = r.left, y = r.top;
    }
    return o_MoveWindow(h, x, y, cx, cy, paint);
}

static BOOL WINAPI my_SetWindowPlacement(HWND h, const WINDOWPLACEMENT *wp)
{
    WINDOWPLACEMENT p;
    if (wp && is_new_dialog(h)) {
        p = *wp;
        if (bring_near(&p.rcNormalPosition)) {
            csp_log("dialog %p placed at %ld,%ld", h, p.rcNormalPosition.left, p.rcNormalPosition.top);
            wp = &p;
        }
    }
    return o_SetWindowPlacement(h, wp);
}

/* Wine (11.4, X11DRV_WindowPosChanged) loses a request to maximise that comes before the window manager has confirmed the
 * window, and takes the answer for the user's wish to have it small. The program does just that while it loads. */
static BOOL WINAPI my_ShowWindow(HWND h, int cmd)
{
    if (cmd == SW_SHOWMAXIMIZED && IsWindowVisible(h) && !IsZoomed(h)) {
        MSG m;
        for (int i = 0; i < 30; i++) {
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE);   // makes Wine read what has come in
            if (GetPropW(h, L"__wine_x11_focus_time")) break;   // it sets this once the window is confirmed
            Sleep(10);
        }
    }
    return o_ShowWindow(h, cmd);
}

/* Replaces one function in the main program's import table */
bool csp_hook(const char *dll, const char *name, void *mine, void **orig)
{
    BYTE *base = (BYTE *)GetModuleHandleW(nullptr);
    auto *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    auto &dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    for (auto *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); d->Name; d++) {
        if (_stricmp((char *)(base + d->Name), dll) || !d->OriginalFirstThunk) continue;
        auto *names = (IMAGE_THUNK_DATA *)(base + d->OriginalFirstThunk);
        auto *funcs = (IMAGE_THUNK_DATA *)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, funcs++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            if (strcmp(((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name, name)) continue;
            DWORD old;
            if (!VirtualProtect(&funcs->u1.Function, sizeof(void *), PAGE_READWRITE, &old)) return false;
            *orig = (void *)funcs->u1.Function;
            funcs->u1.Function = (ULONG_PTR)mine;
            VirtualProtect(&funcs->u1.Function, sizeof(void *), old, &old);
            return true;
        }
    }
    return false;
}

void csp_windows_init()
{
    WCHAR exe[MAX_PATH], env[8];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const WCHAR *file = wcsrchr(exe, L'\\');
    for (auto &p : PROGRAMS) if (file && !_wcsicmp(file + 1, p.exe)) g_prefix = p.classes;
    if (!g_prefix) return;
    csp_dialogs_init();
    csp_video_init();
    csp_start_init(g_prefix);
    csp_clipboard_init();
    if (g_prefix == PROGRAMS[0].classes) csp_tablet_init(), csp_3d_init();
    if (GetEnvironmentVariableW(L"CSPENGUIN_WINDOW_FIX", env, ARRAYSIZE(env)) && env[0] == L'0') return;

    static const struct { const char *name; void *mine; void **orig; } hooks[] = {
        {"RegisterClassExW",   (void *)my_RegisterClassExW,   (void **)&o_RegisterClassExW},
        {"CreateWindowExW",    (void *)my_CreateWindowExW,    (void **)&o_CreateWindowExW},
        {"SetParent",          (void *)my_SetParent,          (void **)&o_SetParent},
        {"SetWindowRgn",       (void *)my_SetWindowRgn,       (void **)&o_SetWindowRgn},
        {"SetWindowPlacement", (void *)my_SetWindowPlacement, (void **)&o_SetWindowPlacement},
        {"MoveWindow",         (void *)my_MoveWindow,         (void **)&o_MoveWindow},
        {"ShowWindow",         (void *)my_ShowWindow,         (void **)&o_ShowWindow},
    };
    for (auto &h : hooks) csp_log("hook %s: %s", h.name, csp_hook("user32.dll", h.name, h.mine, h.orig) ? "ok" : "not imported");
}
