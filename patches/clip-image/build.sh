#!/bin/bash
# build.sh [OUTDIR] [plugin]: clip-image (needs g++, libpng, zlib, sqlite3) and the plugin for Qt's image viewers (needs Qt 6
# development files, works with this Qt version or newer). With "plugin" only that one is built.
set -e
here="$(cd "$(dirname "$0")" && pwd)"
out="$(realpath -m "${1:-$here}")"
cd "$here"
mkdir -p "$out"
flags=(-std=c++17 -O2 -fPIC -fvisibility=hidden -fno-math-errno -s -pthread)
if [ "$2" != plugin ]; then
    g++ "${flags[@]}" -o "$out/clip-image" clip-image.cpp clipfile.cpp -lpng16 -lsqlite3 -lz
fi
if pkg-config --exists Qt6Gui 2>/dev/null; then
    moc="$(pkg-config --variable=libexecdir Qt6Core)/moc"
    tmp="$(mktemp -d)"
    trap 'rm -rf "$tmp"' EXIT
    # shellcheck disable=SC2046
    "$moc" $(pkg-config --cflags-only-I Qt6Gui) -DQT_PLUGIN -o "$tmp/qt-plugin.moc" qt-plugin.cpp
    mkdir -p "$out/imageformats"
    # shellcheck disable=SC2046
    g++ -std=c++17 -O2 -fPIC -fvisibility=hidden -fno-math-errno -shared -s -pthread -DQT_PLUGIN -DQT_NO_DEBUG -I"$tmp" $(pkg-config --cflags Qt6Gui) \
        -o "$out/imageformats/libcspenguin-clip.so" qt-plugin.cpp clipfile.cpp $(pkg-config --libs Qt6Gui) -lsqlite3 -lz
fi
