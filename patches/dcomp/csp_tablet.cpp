// Pen positions with fractions of a pixel, without "Use mouse mode in tablet driver settings": Wine never says where the
// tablet's area begins, so the pen is off by a monitor's width. CSPENGUIN_TABLET_FIX=0 turns this off.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "csp_windows.h"

struct Context {                    // LOGCONTEXTW, see wintab.h
    WCHAR name[40];
    UINT  options, status, locks, msg_base, device, pkt_rate, pkt_data, pkt_mode, move_mask, btn_down, btn_up;
    LONG  in_org[3], in_ext[3], out_org[3], out_ext[3], sens[3];
    BOOL  sys_mode;
    int   sys_org[2], sys_ext[2];
    LONG  sys_sens[2];
};
static_assert(sizeof(Context) == 212, "layout of LOGCONTEXTW");

enum { WTI_DEFCONTEXT = 3, WTI_DEFSYSCTX = 4, WTI_DDCTXS = 400, WTI_DSCTXS = 500, MAX_DEVICES = 100 };

static UINT (WINAPI *o_WTInfoW)(UINT, UINT, LPVOID);
static HANDLE (WINAPI *o_WTOpenW)(HWND, Context *, BOOL);
static BOOL (WINAPI *o_WTPacket)(HANDLE, UINT, LPVOID);
static BOOL (WINAPI *o_WTClose)(HANDLE);
static FARPROC (WINAPI *o_GetProcAddress)(HMODULE, LPCSTR);

static Context g_ctx;               // the program's context, and copies of it for windows of their own
static HANDLE  g_main_ctx;
static HWND    g_owner;
static struct { HWND window; HANDLE ctx; } g_more[32];

static UINT WINAPI my_WTInfoW(UINT category, UINT index, LPVOID out)
{
    UINT n = o_WTInfoW(category, index, out);
    if (n && out && !index && (category == WTI_DEFCONTEXT || category == WTI_DEFSYSCTX
                               || (category >= WTI_DDCTXS && category < WTI_DDCTXS + MAX_DEVICES)
                               || (category >= WTI_DSCTXS && category < WTI_DSCTXS + MAX_DEVICES))) {
        Context *c = (Context *)out;
        int was = c->sys_org[0];
        c->sys_org[0] = GetSystemMetrics(SM_XVIRTUALSCREEN);
        c->sys_org[1] = GetSystemMetrics(SM_YVIRTUALSCREEN);
        c->sys_ext[0] = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        c->sys_ext[1] = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        csp_log("tablet context %u: %ld x %ld on %d,%d %dx%d (was at %d)", category, c->out_ext[0], c->out_ext[1],
                c->sys_org[0], c->sys_org[1], c->sys_ext[0], c->sys_ext[1], was);
    }
    return n;
}

static HANDLE WINAPI my_WTOpenW(HWND h, Context *c, BOOL enable)
{
    HANDLE ctx = o_WTOpenW(h, c, enable);
    csp_log("tablet context %p opened for %p", ctx, h);
    if (ctx && c && !g_main_ctx) {
        g_main_ctx = ctx;
        g_owner = h;
        g_ctx = *c;
    }
    return ctx;
}

static BOOL WINAPI my_WTClose(HANDLE ctx)
{
    if (ctx == g_main_ctx) {
        for (auto &m : g_more) {
            if (m.ctx) o_WTClose(m.ctx);
            m = {};
        }
        g_main_ctx = nullptr;
    }
    return o_WTClose(ctx);
}

static BOOL WINAPI my_WTPacket(HANDLE ctx, UINT serial, LPVOID packet)
{
    if (o_WTPacket(ctx, serial, packet)) return TRUE;
    if (ctx == g_main_ctx)
        for (auto &m : g_more) if (m.ctx && o_WTPacket(m.ctx, serial, packet)) return TRUE;     // serials are unique
    return FALSE;
}

static FARPROC WINAPI my_GetProcAddress(HMODULE dll, LPCSTR name)
{
    FARPROC f = o_GetProcAddress(dll, name);
    if (!f || IS_INTRESOURCE(name) || name[0] != 'W' || name[1] != 'T') return f;
    static const struct { const char *name; FARPROC mine; FARPROC *orig; } table[] = {
        {"WTInfoW",  (FARPROC)my_WTInfoW,  (FARPROC *)&o_WTInfoW},
        {"WTOpenW",  (FARPROC)my_WTOpenW,  (FARPROC *)&o_WTOpenW},
        {"WTPacket", (FARPROC)my_WTPacket, (FARPROC *)&o_WTPacket},
        {"WTClose",  (FARPROC)my_WTClose,  (FARPROC *)&o_WTClose},
    };
    for (auto &t : table) {
        if (strcmp(t.name, name)) continue;
        *t.orig = f;
        return t.mine;
    }
    return f;
}

void csp_tablet_window(HWND h, bool shown)
{
    if (!g_main_ctx || h == g_owner || !o_WTOpenW || !o_WTPacket || !o_WTClose) return;
    for (auto &m : g_more) {
        if (m.window != h) continue;
        if (shown) return;
        o_WTClose(m.ctx);
        m = {};
        return;
    }
    if (!shown) return;
    for (auto &m : g_more) {
        if (m.ctx) continue;
        Context c = g_ctx;
        m.ctx = o_WTOpenW(h, &c, TRUE);
        m.window = m.ctx ? h : nullptr;
        csp_log("tablet context %p for window %p", m.ctx, h);
        return;
    }
}

LPARAM csp_tablet_message(UINT msg, LPARAM ctx)
{
    if (g_main_ctx && msg - g_ctx.msg_base < 8)
        for (auto &m : g_more) if (m.ctx && (HANDLE)ctx == m.ctx) return (LPARAM)g_main_ctx;
    return ctx;
}

void csp_tablet_init()
{
    char v[8];
    if (GetEnvironmentVariableA("CSPENGUIN_TABLET_FIX", v, sizeof(v)) && v[0] == '0') return;
    csp_log("hook GetProcAddress: %s", csp_hook("kernel32.dll", "GetProcAddress", (void *)my_GetProcAddress, (void **)&o_GetProcAddress) ? "ok" : "not imported");
}
