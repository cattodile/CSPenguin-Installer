#!/usr/bin/env bash
WINEPREFIX="${WINEPREFIX:-$HOME/.wine-csp}"
LAUNCHER_DIR="$HOME/.local/share/cspenguin"
WINE_VERSION="$(sed -n 's|^export WINESERVER=.*/wine-\([^/]*\)/.*|\1|p' "$LAUNCHER_DIR/csp-launch.sh" 2>/dev/null)"
WINE_BIN="$LAUNCHER_DIR/wine-${WINE_VERSION:-11.4}/bin/wine"
SYS32="$WINEPREFIX/drive_c/windows/system32"
CSP_EXE="$WINEPREFIX/drive_c/Program Files/CELSYS/CLIP STUDIO 1.5/CLIP STUDIO PAINT/CLIPStudioPaint.exe"
# another folder may have been chosen in the setup
_exe="$(sed -n 's/^CSP_EXE="\(.*\)"$/\1/p' "$LAUNCHER_DIR/csp-launch.sh" 2>/dev/null)"
[[ -z "$_exe" ]] || CSP_EXE="$_exe"

ok()   { echo "  + $1"; }
warn() { echo "  ! $1"; }
info() { echo "  - $1"; }

check() {
    local label="$1" path="$2"
    [[ -e "$path" ]] && ok "$label" || warn "$label MISSING ($path)"
}

echo ""
echo "[system]"
grep -E '^(NAME|VERSION)=' /etc/os-release 2>/dev/null | sed 's/^/  /'
info "kernel: $(uname -r)"
info "desktop: ${XDG_CURRENT_DESKTOP:-unknown}"
if [[ -n "${WAYLAND_DISPLAY:-}" ]]; then
    ok "session: Wayland; Clip Studio runs through XWayland (${DISPLAY:-but DISPLAY is not set})"
    info "Xft.dpi: $({ xrdb -query || xprop -root RESOURCE_MANAGER | sed 's/\\n/\n/g'; } 2>/dev/null | sed -n 's/.*Xft\.dpi:[^0-9]*\([0-9]*\).*/\1/p' | head -n1)"
elif [[ -n "${DISPLAY:-}" ]]; then
    ok "display: X11 ($DISPLAY)"
else
    warn "display: not set"
fi

echo ""
echo "[bundled wine]"
if [[ -x "$WINE_BIN" ]]; then
    _ver="$("$WINE_BIN" --version 2>/dev/null)"
    if echo "$_ver" | grep -qi 'staging'; then
        warn "version: $_ver (staging detected — should be plain wine-$WINE_VERSION)"
    else
        ok "version: $_ver"
    fi
    if [[ -n "$WINE_VERSION" ]]; then
        ok "launch script points to bundled wine"
    else
        warn "launch script may not point to bundled wine"
        info "wine path in csp-launch.sh: $(grep 'WINE_DIR\|wine-' "$LAUNCHER_DIR/csp-launch.sh" 2>/dev/null | head -1 | sed 's/^ *//')"
    fi
else
    warn "bundled wine binary not found at $WINE_BIN"
    info "contents of $LAUNCHER_DIR:"
    ls "$LAUNCHER_DIR/" 2>/dev/null | sed 's/^/    /' || echo "    (directory not found)"
fi
_sys_wine="$(wine --version 2>/dev/null || echo 'not found')"
info "system wine: $_sys_wine"

echo ""
echo "[wineprefix]"
if [[ -d "$WINEPREFIX" ]]; then
    ok "prefix found: $WINEPREFIX"
    check "CSP executable" "$CSP_EXE"
    check "dxvk.conf" "$WINEPREFIX/dxvk.conf"
    check "dcomp.dll (sys32)" "$SYS32/dcomp.dll"
    if cmp -s "$SYS32/dcomp.dll" "$LAUNCHER_DIR/dcomp.dll"; then
        grep -aqP 'C\x00?S\x00?P\x00?E\x00?N\x00?G\x00?U\x00?I\x00?N\x00?_\x00?W\x00?I\x00?N\x00?D\x00?O\x00?W' "$SYS32/dcomp.dll" && ok "dcomp.dll has the window, pen and dialog fixes" || warn "dcomp.dll is an earlier version: run install.sh --update"
    else
        warn "dcomp.dll in the prefix differs from the installed one: run install.sh --update"
    fi
    info "size (LogPixels): $((16#$(sed -n 's/^"LogPixels"=dword:0*//p' "$WINEPREFIX/user.reg" 2>/dev/null | head -n1 | grep . || echo 60))) dpi"
    info "Clip Studio Paint $(grep -aoP 'F\x00i\x00l\x00e\x00V\x00e\x00r\x00s\x00i\x00o\x00n\x00\x00\x00(\x00\x00)?\K([0-9.]\x00)+' "$CSP_EXE" 2>/dev/null | head -n1 | tr -d '\0')"
    check "mfplat.dll (sys32)" "$SYS32/mfplat.dll"
    check "mfreadwrite.dll (sys32)" "$SYS32/mfreadwrite.dll"
    check "winegstreamer.dll (sys32)" "$SYS32/winegstreamer.dll"
    _wt_log="$WINEPREFIX/winetricks.log"
    if [[ -f "$_wt_log" ]]; then
        for pkg in corefonts vcrun2022 dotnet48 dxvk vkd3d; do
            grep -qx "$pkg" "$_wt_log" && ok "winetricks: $pkg" || warn "winetricks: $pkg NOT in log"
        done
    else
        warn "winetricks.log not found — winetricks may not have run"
    fi
else
    warn "wineprefix not found at $WINEPREFIX"
fi

echo ""
echo "[launcher]"
check "csp-launch.sh" "$LAUNCHER_DIR/csp-launch.sh"
check "clipstudio-launch.sh" "$LAUNCHER_DIR/clipstudio-launch.sh"
check "dcomp.dll (launcher dir)" "$LAUNCHER_DIR/dcomp.dll"
check "desktop entry: clipstudiopaint" "$HOME/.local/share/applications/clipstudiopaint.desktop"
check "desktop entry: clipstudio" "$HOME/.local/share/applications/clipstudio.desktop"
check "thumbnailer binary" "$HOME/.local/bin/clip-thumbnailer"
check "MIME type: clip.xml" "$HOME/.local/share/mime/packages/clip.xml"
check "thumbnailer entry" "$HOME/.local/share/thumbnailers/clip.thumbnailer"
check "desktop helper (file dialogs)" "$LAUNCHER_DIR/bin/csp-desktop"
command -v python3 >/dev/null && ok "python3" || warn "python3 not found: Wine's own file dialogs are used"
_ff="$(command -v ffmpeg || compgen -G "$LAUNCHER_DIR/ffmpeg-*/ffmpeg" | head -n1)"
[[ -n "$_ff" ]] && ok "ffmpeg for exported movies: $_ff" || warn "no ffmpeg: exported movies can lose frames, run install.sh --update"
info "graphics card encodes: $("$LAUNCHER_DIR/bin/csp-desktop" encoders 2>/dev/null || echo unknown)"
check "clip-image (.clip files in image viewers)" "$LAUNCHER_DIR/bin/clip-image"
if [[ -e "$LAUNCHER_DIR/qt6/imageformats/libcspenguin-clip.so" ]]; then
    [[ "${QT_PLUGIN_PATH:-}" == *cspenguin* ]] && ok "Qt image viewer plugin" || info "Qt image viewer plugin: active after the next login"
else
    info "no Qt image viewer plugin (it needs Qt 6 development files when installing)"
fi
[[ -r "${XDG_CONFIG_HOME:-$HOME/.config}/cspenguin.conf" ]] && sed 's/^/  own setting: /' "${XDG_CONFIG_HOME:-$HOME/.config}/cspenguin.conf"

echo ""
echo "[wineserver service]"
if systemctl --user is-enabled csp-wineserver.service &>/dev/null; then
    _state="$(systemctl --user is-active csp-wineserver.service 2>/dev/null)"
    ok "csp-wineserver.service enabled, state: $_state"
else
    info "csp-wineserver.service not enabled (optional)"
fi

echo ""
echo "[ntsync]"
[[ -e /dev/ntsync ]] && ok "/dev/ntsync" || info "no /dev/ntsync (kernel 6.14 or newer, module ntsync); Wine works without it, a little slower"

echo ""
echo "[vulkan]"
if command -v vulkaninfo &>/dev/null; then
    _vkout="$(vulkaninfo --summary 2>/dev/null)" \
        || _vkout="$(vulkaninfo 2>/dev/null)"
    echo "$_vkout" | grep -E 'deviceName|driverVersion' | head -5 | sed 's/^/  /' \
        || warn "vulkaninfo returned no device info"
else
    warn "vulkaninfo not found (install vulkan-tools to check)"
fi
if command -v glxinfo &>/dev/null; then
    glxinfo -B 2>/dev/null | grep -E 'OpenGL (renderer|core profile version)' | sed 's/^/  /'
fi

echo ""
echo "[tablet drivers]"
echo "  kernel modules:"
_modules="$(lsmod | grep -Ei 'wacom|uclogic|hid_huion|tablet')"
[[ -n "$_modules" ]] && echo "$_modules" | sed 's/^/    /' || echo "    none found"
echo "  input devices:"
_inputdevs="$(grep -A5 -Ei 'wacom|huion|tablet|stylus|pen' /proc/bus/input/devices 2>/dev/null)"
[[ -n "$_inputdevs" ]] && echo "$_inputdevs" | sed 's/^/    /' || echo "    none found"
echo "  xinput:"
_xinput_list="$(xinput list 2>/dev/null)"
_xinput_tablets="$(echo "$_xinput_list" | grep -Ei 'wacom|huion|tablet|stylus|pen')"
if [[ -n "$_xinput_tablets" ]]; then
    echo "$_xinput_tablets" | sed 's/^/    /'
    _stylus_line="$(echo "$_xinput_tablets" | grep -Ei 'stylus|pen' | head -1)"
    [[ -z "$_stylus_line" ]] && _stylus_line="$(echo "$_xinput_tablets" | head -1)"
    _dev_id="$(echo "$_stylus_line" | grep -o 'id=[0-9]*' | head -1 | cut -d= -f2)"
    if [[ -n "$_dev_id" ]]; then
        echo "  pressure axis (device $_dev_id):"
        xinput list-props "$_dev_id" 2>/dev/null | grep -i 'pressure\|abs' | sed 's/^/    /' || echo "    (none)"
    fi
else
    echo "    none found (or xinput not installed)"
fi
echo "  packages:"
if command -v dpkg &>/dev/null; then
    for pkg in xserver-xorg-input-wacom libwacom2 libwacom-common; do
        if dpkg -l "$pkg" 2>/dev/null | grep -q '^ii'; then
            ok "$pkg: installed"
        else
            info "$pkg: not installed"
        fi
    done
else
    info "dpkg not available — skipping package checks"
fi

echo ""
