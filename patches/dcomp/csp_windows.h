#pragma once
#include <windows.h>
#include <string>
void csp_windows_init();                                    // called while the program is being loaded
bool csp_hook(const char *dll, const char *name, void *mine, void **orig);  // one function the main program imports
void csp_log(const char *fmt, ...);                         // to C:\dcomp-csp.log, when CSPENGUIN_LOG=1
