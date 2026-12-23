#!/bin/bash
# build.sh [OUTPUT [MORE.cpp ...]]  Needs a C++ cross compiler for Windows: mingw-w64, or an unpacked llvm-mingw (put its bin/ in PATH).
set -e
export SOURCE_DATE_EPOCH=0                               # the same source gives the same file
cd "$(dirname "$0")"
x86_64-w64-mingw32-g++ -shared -static -O2 -s -std=c++17 -Wno-microsoft-exception-spec -D_WIN32_WINNT=0x0A00 \
  -o "${1:-dcomp.dll}" dcomp_csp.cpp csp_windows.cpp csp_tablet.cpp csp_dialogs.cpp csp_start.cpp csp_clipboard.cpp csp_3d.cpp csp_web.cpp csp_vblank.cpp csp_video.cpp "${@:2}" dcomp.def \
  -lole32 -lgdi32 -luser32 -ldxgi -ld3d11 -luuid -lmfuuid -lws2_32
echo "${1:-dcomp.dll} built"
