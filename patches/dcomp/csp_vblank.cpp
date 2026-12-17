// IDXGIOutput::WaitForVBlank for Paint's timer thread: DXVK reads the clock in a loop, this waits for the same rhythm asleep.
// CSPENGUIN_VBLANK_FIX=0 turns this off.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dxgi1_2.h>

#include "csp_windows.h"

static LONG (WINAPI *delay)(BOOLEAN, const LARGE_INTEGER *);    // NtDelayExecution: units of 100 ns, Sleep() has only whole ms

static LONGLONG now()                                       // in 100 ns
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return t.QuadPart / f.QuadPart * 10000000 + t.QuadPart % f.QuadPart * 10000000 / f.QuadPart;
}

/* Time between two refreshes of that screen; asked again every second, it can be changed */
static LONGLONG period(IDXGIOutput *output)
{
    static SRWLOCK lock = SRWLOCK_INIT;
    static IDXGIOutput *of;
    static LONGLONG value, asked;
    LONGLONG t = now(), r;
    AcquireSRWLockExclusive(&lock);
    if (output != of || t - asked > 10000000) {
        DXGI_OUTPUT_DESC d = {};
        DEVMODEW m = {};
        m.dmSize = sizeof m;
        DWORD hz = 60;                                      // 0 and 1 stand for "the default"
        if (SUCCEEDED(output->GetDesc(&d)) && EnumDisplaySettingsW(d.DeviceName, ENUM_CURRENT_SETTINGS, &m) && m.dmDisplayFrequency > 1)
            hz = m.dmDisplayFrequency;
        if (value != 10000000 / hz) csp_log("screen refresh: %lu Hz", hz);
        value = 10000000 / hz;
        of = output;
        asked = t;
    }
    r = value;
    ReleaseSRWLockExclusive(&lock);
    return r;
}

static HRESULT STDMETHODCALLTYPE my_WaitForVBlank(IDXGIOutput *output)
{
    LONGLONG step = period(output), t = now(), next = (t / step + 1) * step;
    if (next - t < 15000) next += step;
    for (; t < next; t = now()) {
        LARGE_INTEGER left;
        left.QuadPart = t - next;                           // negative: from now on
        delay(FALSE, &left);
    }
    return S_OK;
}

void csp_vblank_init(IDXGIFactory2 *factory)
{
    WCHAR env[8];
    IDXGIAdapter *adapter = nullptr;
    IDXGIOutput *output = nullptr;
    bool done = false;
    if (GetEnvironmentVariableW(L"CSPENGUIN_VBLANK_FIX", env, ARRAYSIZE(env)) && env[0] == L'0') return;
    delay = (decltype(delay))GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtDelayExecution");
    if (delay && SUCCEEDED(factory->EnumAdapters(0, &adapter)) && SUCCEEDED(adapter->EnumOutputs(0, &output))) {
        void **slot = *(void ***)output + 10;               // all outputs share this table
        DWORD old;
        if ((done = VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old))) {
            *slot = (void *)my_WaitForVBlank;
            VirtualProtect(slot, sizeof *slot, old, &old);
        }
    }
    if (output) output->Release();
    if (adapter) adapter->Release();
    csp_log("hook WaitForVBlank: %s", done ? "ok" : "no screen found");
}
