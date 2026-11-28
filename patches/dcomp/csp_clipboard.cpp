// What Clip Studio copies reaches Linux programs at once: Wine up to 11.13 leaves the X11 request in a buffer.
// CSPENGUIN_CLIPBOARD_FIX=0 turns this off.
#include <windows.h>
#include <stdio.h>
#include "csp_windows.h"

static const UINT WM_SEND_OFF = WM_APP + 0x3c5;
static HWND g_manager;

static LRESULT CALLBACK on_message(int code, WPARAM removed, LPARAM lp)
{
    const MSG *m = (const MSG *)lp;
    POINT p;
    if (code == HC_ACTION && removed == PM_REMOVE && m->message == WM_SEND_OFF) GetCursorPos(&p);
    return CallNextHookEx(nullptr, code, removed, lp);
}

static LRESULT CALLBACK listener(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_CLIPBOARDUPDATE || m == WM_TIMER) {
        PostMessageW(g_manager, WM_SEND_OFF, 0, 0);
        if (m == WM_CLIPBOARDUPDATE) for (UINT i = 1; i <= 2; i++) SetTimer(w, i, 130 * i, nullptr);
        else KillTimer(w, wp);
    }
    return DefWindowProcW(w, m, wp, lp);
}

static DWORD WINAPI watch(void *)
{
    HMODULE self;
    WNDCLASSW c = {};
    MSG m;

    g_manager = FindWindowExW(HWND_MESSAGE, nullptr, L"__wine_clipboard_manager", nullptr);
    if (!g_manager) return 0;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&watch, &self);
    if (!SetWindowsHookExW(WH_GETMESSAGE, on_message, self, GetWindowThreadProcessId(g_manager, nullptr))) return 0;
    c.lpfnWndProc = listener;
    c.hInstance = self;
    c.lpszClassName = L"cspenguin_clipboard";
    RegisterClassW(&c);
    csp_log("clipboard: watching");
    if (!AddClipboardFormatListener(CreateWindowW(c.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, self, nullptr))) return 0;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    return 0;
}

void csp_clipboard_init(void)
{
    const char *(CDECL *version)(void) = (const char *(CDECL *)(void))(void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "wine_get_version");
    int major = 0, minor = 0;
    char v[8];
    if (GetEnvironmentVariableA("CSPENGUIN_CLIPBOARD_FIX", v, sizeof(v)) && v[0] == '0') return;
    if (!version || sscanf(version(), "%d.%d", &major, &minor) != 2 || major > 11 || (major == 11 && minor > 13)) return;
    CloseHandle(CreateThread(nullptr, 0, watch, nullptr, 0, nullptr));
}
