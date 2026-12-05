// Starting quickly (font files are held open), and starting at all while an earlier Clip Studio is still closing.
// CSPENGUIN_START_FIX=0 turns this off.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dwrite.h>
#include <tlhelp32.h>
#include <string>
#include <vector>

#include "csp_windows.h"

static HRESULT (WINAPI *o_DWriteCreateFactory)(DWRITE_FACTORY_TYPE, REFIID, IUnknown **);
static HANDLE (WINAPI *o_CreateMutexW)(SECURITY_ATTRIBUTES *, BOOL, LPCWSTR);
static void (WINAPI *o_Sleep)(DWORD);
static const WCHAR *g_name;                                 // of the mutex, and of the main window's class
static DWORD g_no_wait;                                     // thread that found a running copy with a window

static void hold_fonts(IDWriteFactory *factory)
{
    static std::vector<IDWriteFontFileStream *> held;       // until the program ends: they are only mapped, not read
    HKEY key;
    if (!held.empty() || RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_READ, &key)) return;
    DWORD begin = GetTickCount();
    WCHAR name[512], path[1024], windows[MAX_PATH];
    GetWindowsDirectoryW(windows, MAX_PATH);
    std::wstring fonts = std::wstring(windows) + L"\\fonts\\";
    for (DWORD i = 0;; i++) {
        DWORD n = ARRAYSIZE(name), size = sizeof(path) - sizeof(WCHAR), type;
        LONG r = RegEnumValueW(key, i, name, &n, nullptr, &type, (BYTE *)path, &size);
        if (r == ERROR_MORE_DATA) continue;
        if (r) break;
        if (type != REG_SZ) continue;
        path[size / sizeof(WCHAR)] = 0;
        std::wstring file = wcschr(path, L'\\') ? path : fonts + path;
        IDWriteFontFile *ref = nullptr;
        IDWriteFontFileLoader *loader = nullptr;
        IDWriteFontFileStream *stream = nullptr;
        const void *id;
        UINT32 len;
        if (FAILED(factory->CreateFontFileReference(file.c_str(), nullptr, &ref))) continue;
        if (SUCCEEDED(ref->GetReferenceKey(&id, &len)) && SUCCEEDED(ref->GetLoader(&loader))) {
            if (SUCCEEDED(loader->CreateStreamFromKey(id, len, &stream)) && stream) held.push_back(stream);
            loader->Release();
        }
        ref->Release();
    }
    RegCloseKey(key);
    csp_log("%u fonts held after %lu ms", (unsigned)held.size(), GetTickCount() - begin);
}

static HRESULT WINAPI my_DWriteCreateFactory(DWRITE_FACTORY_TYPE type, REFIID iid, IUnknown **out)
{
    HRESULT hr = o_DWriteCreateFactory(type, iid, out);
    IDWriteFactory *factory = nullptr;
    if (SUCCEEDED(hr) && SUCCEEDED((*out)->QueryInterface(__uuidof(IDWriteFactory), (void **)&factory))) {
        hold_fonts(factory);
        factory->Release();
    }
    return hr;
}

/* The copy that was started first, 0 if there is none */
static DWORD first_copy()
{
    WCHAR exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const WCHAR *file = wcsrchr(exe, L'\\') + 1;
    DWORD found = 0;
    ULONGLONG earliest = ~0ull;
    PROCESSENTRY32W e = {sizeof(e)};
    HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    for (BOOL more = Process32FirstW(all, &e); more; more = Process32NextW(all, &e)) {
        if (e.th32ProcessID == GetCurrentProcessId() || lstrcmpiW(e.szExeFile, file)) continue;
        ULARGE_INTEGER born;
        FILETIME created, t[3];
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
        if (!p) continue;
        if (GetProcessTimes(p, &created, &t[0], &t[1], &t[2])) {
            born.LowPart = created.dwLowDateTime;
            born.HighPart = created.dwHighDateTime;
            if (born.QuadPart < earliest) earliest = born.QuadPart, found = e.th32ProcessID;
        }
        CloseHandle(p);
    }
    CloseHandle(all);
    return found;
}

static bool has_window(DWORD pid)
{
    struct { DWORD pid; bool found; } look = {pid, false};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto *l = (decltype(look) *)lp;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        l->found = pid == l->pid && IsWindowVisible(h);
        return !l->found;
    }, (LPARAM)&look);
    return look.found;
}

/* Whether to end the other copy: only the user can know if it hangs. Closed again by the caller when that one has ended. */
static const WCHAR TITLE[] = L"Clip Studio is still closing";
static volatile LONG g_end_it;

static DWORD WINAPI question(void *)
{
    if (MessageBoxW(nullptr, L"The Clip Studio that was open before has not ended yet. It may still be saving.\n\n"
                    L"This one opens by itself as soon as the other has ended.\n\nEnd the other one now, without waiting?",
                    TITLE, MB_OKCANCEL | MB_DEFBUTTON2 | MB_ICONINFORMATION | MB_SETFOREGROUND) == IDOK) g_end_it = 1;
    return 0;
}

static HANDLE WINAPI my_CreateMutexW(SECURITY_ATTRIBUTES *sa, BOOL owner, LPCWSTR name)
{
    HANDLE m = o_CreateMutexW(sa, owner, name);
    if (!name || lstrcmpiW(name, g_name) || (m && GetLastError() != ERROR_ALREADY_EXISTS)) return m;
    DWORD begin = GetTickCount(), result = ERROR_ALREADY_EXISTS;
    HANDLE asking = nullptr;
    csp_log("another copy is there: process %lu", first_copy());
    for (;;) {
        DWORD pid = first_copy(), waited = GetTickCount() - begin;
        if (pid && has_window(pid)) {                       // it is running, or starting
            g_no_wait = GetCurrentThreadId();
            csp_log("it has a window (%lu ms)", waited);
            break;
        }
        if (waited > 10000 && !asking) asking = CreateThread(nullptr, 0, question, nullptr, 0, nullptr);
        if (pid && InterlockedExchange(&g_end_it, 0)) {
            HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
            csp_log("process %lu ended by the user", pid);
            if (p) {
                TerminateProcess(p, 1);
                CloseHandle(p);
            }
        }
        if (m) CloseHandle(m);
        o_Sleep(50);
        m = o_CreateMutexW(sa, owner, name);
        if (m && (result = GetLastError()) != ERROR_ALREADY_EXISTS) {
            csp_log("it has ended after %lu ms", GetTickCount() - begin);
            result = 0;
            break;
        }
    }
    if (asking) {
        for (int i = 0; i < 20 && WaitForSingleObject(asking, 50) == WAIT_TIMEOUT; i++)
            if (HWND box = FindWindowW(nullptr, TITLE)) PostMessageW(box, WM_COMMAND, IDCANCEL, 0);
        CloseHandle(asking);
    }
    SetLastError(result);
    return m;
}

static void WINAPI my_Sleep(DWORD ms)
{
    if (g_no_wait == GetCurrentThreadId() && (ms == 2000 || ms == 4000 || ms == 8000)) return;
    o_Sleep(ms);
}

void csp_start_init(const WCHAR *name)
{
    char v[8];
    if (GetEnvironmentVariableA("CSPENGUIN_START_FIX", v, sizeof(v)) && v[0] == '0') return;
    g_name = name;
    struct { const char *dll, *name; void *mine, **orig; } hooks[] = {
        {"dwrite.dll",   "DWriteCreateFactory", (void *)my_DWriteCreateFactory, (void **)&o_DWriteCreateFactory},
        {"kernel32.dll", "Sleep",               (void *)my_Sleep,               (void **)&o_Sleep},
        {"kernel32.dll", "CreateMutexW",        (void *)my_CreateMutexW,        (void **)&o_CreateMutexW},
    };
    for (auto &h : hooks) csp_log("hook %s: %s", h.name, csp_hook(h.dll, h.name, h.mine, h.orig) ? "ok" : "not imported");
}
