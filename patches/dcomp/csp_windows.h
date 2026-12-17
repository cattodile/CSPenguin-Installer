#pragma once
#include <windows.h>
#include <string>
void csp_windows_init();                                    // called while the program is being loaded
void csp_tablet_init();
void csp_dialogs_init();
void csp_clipboard_init();
void csp_3d_init();
void csp_web_init();                                        // on the main window's thread
struct IDXGIFactory2;
void csp_vblank_init(IDXGIFactory2 *factory);
void csp_start_init(const WCHAR *name);                   // name: of its main window class and its mutex
bool csp_hook(const char *dll, const char *name, void *mine, void **orig);  // one function the main program imports
void csp_tablet_window(HWND h, bool shown);                 // a window beside the main one comes or goes
LPARAM csp_tablet_message(UINT msg, LPARAM ctx);            // the context the program knows, for a message with one
void csp_log(const char *fmt, ...);                         // to C:\dcomp-csp.log, when CSPENGUIN_LOG=1
#define CSP_SHAPED "cspenguin_shaped"                       // property of a window that dcomp_csp.cpp has cut to its picture
