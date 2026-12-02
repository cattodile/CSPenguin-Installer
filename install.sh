#!/usr/bin/env bash
set -Eeuo pipefail

VERBOSE=0
SKIP_WINETRICKS=0
DRY_RUN=0
UPDATE_WINE=0
UPDATE_ONLY=0
SETUP_ARG=""      # ./install.sh [options] [Celsys setup, the folder it lies in, or its URL]
for arg in "$@"; do
    [[ "$arg" != -* ]] && SETUP_ARG="$arg"
    [[ "$arg" == "--verbose"         || "$arg" == "-v" ]] && VERBOSE=1
    [[ "$arg" == "--skip-winetricks" || "$arg" == "-s" ]] && SKIP_WINETRICKS=1
    [[ "$arg" == "--dry-run"         || "$arg" == "-n" ]] && DRY_RUN=1
    [[ "$arg" == "--update-wine"     || "$arg" == "-w" ]] && UPDATE_WINE=1
    [[ "$arg" == "--update"          || "$arg" == "-u" ]] && UPDATE_ONLY=1
done

DOWNLOAD_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/csp-install"

# colors
_setup_colors() {
    if [[ -t 1 ]] && [[ "${TERM:-dumb}" != "dumb" ]] \
       && command -v tput &>/dev/null \
       && [[ "$(tput colors 2>/dev/null || echo 0)" -ge 256 ]]; then
        TEAL='\033[38;5;30m'
        AMBER='\033[38;5;179m'
        YELLOW='\033[38;5;178m'
        RED='\033[38;5;160m'
        BOLD='\033[1m'
        DIM='\033[2m'
        RESET='\033[0m'
    else
        TEAL='' AMBER='' YELLOW='' RED='' BOLD='' DIM='' RESET=''
    fi
}
_setup_colors

# formatting
TOTAL_STEPS=7
STEP=0

# _log writes a plain-text (no ANSI codes) trail of what happened to
# LOG_FILE, independent of what run() captures from external commands.
_log() { [[ -n "${LOG_FILE:-}" ]] && echo "$1" >> "$LOG_FILE" 2>/dev/null; }

step() {
    STEP=$((STEP + 1))
    echo ""
    echo -e "  ${TEAL}│${RESET} ${TEAL}${BOLD}[${STEP}/${TOTAL_STEPS}] $1${RESET}"
    _log "[STEP ${STEP}/${TOTAL_STEPS}] $1"
}

ok()   { echo -e "  ${TEAL}│${RESET} ${AMBER}+${RESET} $1"; _log "OK: $1"; }
warn() { echo -e "  ${TEAL}│${RESET} ${YELLOW}!${RESET} ${YELLOW}$1${RESET}"; _log "WARN: $1"; }
info() { echo -e "  ${TEAL}│${RESET} ${DIM}- $1${RESET}"; _log "INFO: $1"; }
gap()  { echo -e "  ${TEAL}│${RESET}"; }
msg()  { echo -e "  ${TEAL}│${RESET} $1"; _log "$1"; }

die() {
    echo ""
    echo -e "  ${RED}✗ ERROR:${RESET} $1"
    [[ -n "${LOG_FILE:-}" ]] && echo -e "  ${DIM}log: $LOG_FILE${RESET}"
    echo -e "  ${DIM}https://github.com/parka6060/CSPenguin-Installer/issues${RESET}"
    _log "ERROR: $1"
    exit 1
}

# catch and log command failures
_on_error() {
    local _exit=$? _line="$1" _cmd="$2"
    _log "UNEXPECTED ERROR at line ${_line} (exit ${_exit}): ${_cmd}"
    echo ""
    echo -e "  ${RED}✗ ERROR:${RESET} unexpected failure at line ${_line}: ${_cmd} (exit ${_exit})"
    [[ -n "${LOG_FILE:-}" ]] && echo -e "  ${DIM}log: $LOG_FILE${RESET}"
    echo -e "  ${DIM}https://github.com/parka6060/CSPenguin-Installer/issues${RESET}"
}

# cleanup
_install_ok=0
cleanup() {
    [[ $DRY_RUN -eq 1 ]] && return
    rm -f "$DOWNLOAD_DIR"/*.part 2>/dev/null
    [[ $_install_ok -eq 0 ]] && [[ $UPDATE_ONLY -eq 0 ]] && wineserver -k 2>/dev/null || true
}
trap cleanup EXIT

# paths
_candidate="$(cd "$(dirname "${BASH_SOURCE[0]:-/}")" 2>/dev/null && pwd)"
if [[ -d "$_candidate/patches" ]]; then
    SCRIPT_DIR="$_candidate"
else
    SCRIPT_DIR="$DOWNLOAD_DIR"
fi

WINEPREFIX="${WINEPREFIX:-$HOME/.wine-csp}"
WINEARCH=win64

WINE_VERSION="11.4"
WINE_URL="https://github.com/Kron4ek/Wine-Builds/releases/download/${WINE_VERSION}/wine-${WINE_VERSION}-amd64.tar.xz"
FREETYPE_VERSION="2.13.2"
FREETYPE_URL="https://archive.archlinux.org/packages/f/freetype2/freetype2-${FREETYPE_VERSION}-1-x86_64.pkg.tar.zst"
FREETYPE32_URL="https://archive.archlinux.org/packages/l/lib32-freetype2/lib32-freetype2-${FREETYPE_VERSION}-1-x86_64.pkg.tar.zst"
WEBVIEW2_URL="https://msedge.sf.dl.delivery.mp.microsoft.com/filestreamingservice/files/76eb3dc4-7851-45b7-a392-460523b0e2bb/MicrosoftEdgeWebView2RuntimeInstallerX64.exe"
# what these files were when they were tested; a broken or exchanged download is not used
WINE_SHA="b98761339edb5cf9a3f622fa08de2d4b453ab96e2b5d8a612aa3687ea6ec523f"
FREETYPE_SHA="3aed203838743a8bb5117d0fdce2e394a1d3af6ead0f8741e35354f19a0780d8"
FREETYPE32_SHA="304e16a9358c377de613352b62f0f9bb2ddb6e9227f1528d59caa01cad9df87a"
WEBVIEW2_SHA="9f4b90be849ee2fdb1260ff5236bd0faffc5b3e5b48113918ddc6ab031ebbb9e"
WINETRICKS_URL="https://raw.githubusercontent.com/Winetricks/winetricks/master/src/winetricks"
GECKO_VERSION="2.47.4"
GECKO_URL="https://dl.winehq.org/wine/wine-gecko/${GECKO_VERSION}"
GECKO_SHA="e590b7d988a32d6aa4cf1d8aa3aa3d33766fdd4cf4c89c2dcc2095ecb28d066f"
GECKO32_SHA="26cecc47706b091908f7f814bddb074c61beb8063318e9efc5a7f789857793d6"
LAUNCHER_DIR="$HOME/.local/share/cspenguin"
WINE_DIR="$LAUNCHER_DIR/wine-${WINE_VERSION}"
WINE_BIN="$WINE_DIR/bin/wine"
WINESERVER_BIN="$WINE_DIR/bin/wineserver"
FREETYPE_DIR="$WINE_DIR/lib/freetype2-${FREETYPE_VERSION}"
WINETRICKS_BIN="$LAUNCHER_DIR/winetricks"
LAUNCH_SCRIPT="$LAUNCHER_DIR/csp-launch.sh"
LAUNCHER_STUDIO="$LAUNCHER_DIR/clipstudio-launch.sh"
CSP_INSTALL_PATH="$WINEPREFIX/drive_c/Program Files/CELSYS/CLIP STUDIO 1.5/CLIP STUDIO PAINT/CLIPStudioPaint.exe"
STUDIO_EXE="$WINEPREFIX/drive_c/Program Files/CELSYS/CLIP STUDIO 1.5/CLIP STUDIO/CLIPStudio.exe"
SYS32="$WINEPREFIX/drive_c/windows/system32"
LOG_FILE="${DOWNLOAD_DIR}/csp-install.log"

# the setup lets people choose another folder
_locate_csp() {
    local found
    [[ -f "$CSP_INSTALL_PATH" ]] || {
        found="$(find "$WINEPREFIX/drive_c" -iname CLIPStudioPaint.exe -type f 2>/dev/null | head -n1)"
        [[ -z "$found" ]] || CSP_INSTALL_PATH="$found"
    }
    [[ -f "$STUDIO_EXE" ]] || {
        found="$(find "$WINEPREFIX/drive_c" -iname CLIPStudio.exe -type f 2>/dev/null | head -n1)"
        [[ -z "$found" ]] || STUDIO_EXE="$found"
    }
    [[ -f "$CSP_INSTALL_PATH" ]]
}

# The setup as people name it: in quotes, with ~, dragged into the terminal, or the folder it lies in
_find_setup() {
    local p="$1"
    p="${p#"${p%%[![:space:]]*}"}"
    p="${p%"${p##*[![:space:]]}"}"
    [[ "$p" == \'*\' || "$p" == \"*\" ]] && p="${p:1:${#p}-2}"
    p="${p#file://}"
    [[ "$p" == "~/"* ]] && p="$HOME/${p:2}"
    [[ -e "$p" ]] || p="${p//\\/}"
    if [[ -d "$p" ]]; then
        p="$(find "$p" -maxdepth 3 -type f -iname '*setup*.exe' 2>/dev/null | sort -V | tail -n1)"
    fi
    [[ -f "$p" ]] && realpath "$p"
}

_is_program() { [[ "$(head -c2 "$1" 2>/dev/null | tr -d '\0')" == MZ ]]; }

# sets CSP_URL and CSP_EXE_NAME, or CSP_SETUP for a file on this computer
_use_setup() {
    if [[ "$1" == http://* || "$1" == https://* ]]; then
        # Celsys' short links (.../gd?id=csp-install-win_v2) lead to the file; Wine cannot open a name with a question mark
        CSP_URL="$(curl -fsSIL -o /dev/null -w '%{url_effective}' "$1" 2>/dev/null)" || CSP_URL="$1"
        CSP_EXE_NAME="${CSP_URL%%[?#]*}"
        CSP_EXE_NAME="${CSP_EXE_NAME##*/}"
        [[ "$CSP_EXE_NAME" =~ ^[A-Za-z0-9._-]+\.exe$ ]] || CSP_EXE_NAME="CSP_$(cksum <<< "$1" | cut -d' ' -f1)_setup.exe"
    elif CSP_SETUP="$(_find_setup "$1")"; then
        _is_program "$CSP_SETUP" || { echo "  not a Windows program: $CSP_SETUP"; return 1; }
        CSP_EXE_NAME="$(basename "$CSP_SETUP")"
        echo "  using $CSP_SETUP"
    else
        echo "  no setup found: $1"
        return 1
    fi
    CSP_VERSION="custom"
}

# helpers
run() {
    [[ $DRY_RUN -eq 1 ]] && return 0
    local _rc
    if [[ $VERBOSE -eq 1 ]]; then
        "$@" 2>&1 | tee -a "$LOG_FILE"
        _rc=${PIPESTATUS[0]}
    else
        "$@" >> "$LOG_FILE" 2>&1
        _rc=$?
    fi
    return "$_rc"
}

# Wine with the FreeType that comes with it. Without the 32-bit one the setups' windows are a few pixels small, or they fail
_wine_env() {
    export PATH="$WINE_DIR/bin:$PATH" WINEPREFIX WINEARCH WINESERVER="$WINESERVER_BIN"
    _host_libraries="${LD_LIBRARY_PATH:-}"
    export LD_LIBRARY_PATH="$FREETYPE_DIR/lib64:$FREETYPE_DIR/lib32${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
}

# the desktop's own programs need their own libraries again
_host_env() {
    [[ -n "${_host_libraries+set}" ]] || return 0
    if [[ -n "$_host_libraries" ]]; then export LD_LIBRARY_PATH="$_host_libraries"; else unset LD_LIBRARY_PATH; fi
}

_sha_ok() { [[ -z "$2" || "$(sha256sum "$1" | cut -d' ' -f1)" == "$2" ]]; }

GH_RAW="https://raw.githubusercontent.com/parka6060/CSPenguin-Installer/main"

fetch_asset() {
    local rel="$1" dest="$2"
    if [[ -f "$dest" && -s "$dest" ]]; then
        return 0
    fi
    [[ $DRY_RUN -eq 1 ]] && return 0
    mkdir -p "$(dirname "$dest")"
    info "fetching $rel"
    local tmp="${dest}.part"
    wget -q -O "$tmp" "$GH_RAW/$rel" || { rm -f "$tmp"; die "failed to download $rel"; }
    mv "$tmp" "$dest"
}

ensure_asset() {
    local rel="$1" dest="$2"
    # run through curl: SCRIPT_DIR is the download cache, and what lies there is from an earlier version
    if [[ "$SCRIPT_DIR" == "$DOWNLOAD_DIR" && $DRY_RUN -eq 0 && -f "$dest" ]]; then
        wget -q -O "$dest.part" "$GH_RAW/$rel" 2>/dev/null && [[ -s "$dest.part" ]] && mv "$dest.part" "$dest"
        rm -f "$dest.part"
    elif [[ ! -f "$dest" ]]; then
        fetch_asset "$rel" "$dest"
    fi
}

# WebView2 panels, and everything around windows, pen, file dialogs, clipboard and start
_install_dcomp() {
    local dll="$SCRIPT_DIR/patches/dcomp/dcomp.dll"
    ensure_asset "patches/dcomp/dcomp.dll" "$dll"
    [[ -f "$dll" ]] || die "dcomp.dll not found"
    mkdir -p "$SYS32"
    # install makes new files: a running Clip Studio keeps the one it has open
    install -m644 "$dll" "$LAUNCHER_DIR/dcomp.dll"
    install -m644 "$dll" "$SYS32/dcomp.dll"
    run wine reg add "HKCU\\Software\\Wine\\DllOverrides" /v "dcomp" /t REG_SZ /d "native,builtin" /f || warn "failed to set dcomp override"
    ok "dcomp.dll (login/store panels, windows, pen, dialogs)"
}

# winetricks' cjkfonts pulls in a 112MB/28-face font (Source Han Sans >:C) that adds ~60s to every CSP startup. Swap it for something smaller to fix boot time. use --update to update your prefix.
install_cjk_font_fix() {
    local font_file="wqy-microhei.ttc"
    local font_name="WenQuanYi Micro Hei"

    if [[ $DRY_RUN -eq 1 ]]; then
        ok "CJK font: $font_name (dry run)"
        return
    fi

    local font_src="$SCRIPT_DIR/patches/fonts/$font_file"
    ensure_asset "patches/fonts/$font_file" "$font_src"
    if [[ ! -f "$font_src" ]]; then
        warn "CJK font asset missing, skipping"
        return
    fi

    local fonts_dir="$WINEPREFIX/drive_c/windows/Fonts"
    mkdir -p "$fonts_dir"
    cp "$font_src" "$fonts_dir/$font_file"
    rm -f "$fonts_dir/sourcehansans.ttc"

    local temp_dir="$WINEPREFIX/drive_c/windows/Temp"
    mkdir -p "$temp_dir"
    local reg_unix="$temp_dir/cjk-font.reg"
    cat > "$reg_unix" << REGEOF
REGEDIT4

[HKEY_LOCAL_MACHINE\Software\Microsoft\Windows NT\CurrentVersion\Fonts]
"Source Han Sans SC ExtraLight (TrueType)"=-
"Source Han Sans SC Light (TrueType)"=-
"Source Han Sans SC Normal (TrueType)"=-
"Source Han Sans SC (TrueType)"=-
"Source Han Sans SC Medium (TrueType)"=-
"Source Han Sans SC Bold (TrueType)"=-
"Source Han Sans SC Heavy (TrueType)"=-
"Source Han Sans TC ExtraLight (TrueType)"=-
"Source Han Sans TC Light (TrueType)"=-
"Source Han Sans TC Normal (TrueType)"=-
"Source Han Sans TC (TrueType)"=-
"Source Han Sans TC Medium (TrueType)"=-
"Source Han Sans TC Bold (TrueType)"=-
"Source Han Sans TC Heavy (TrueType)"=-
"Source Han Sans ExtraLight (TrueType)"=-
"Source Han Sans Light (TrueType)"=-
"Source Han Sans Normal (TrueType)"=-
"Source Han Sans (TrueType)"=-
"Source Han Sans Medium (TrueType)"=-
"Source Han Sans Bold (TrueType)"=-
"Source Han Sans Heavy (TrueType)"=-
"Source Han Sans K ExtraLight (TrueType)"=-
"Source Han Sans K Light (TrueType)"=-
"Source Han Sans K Normal (TrueType)"=-
"Source Han Sans K (TrueType)"=-
"Source Han Sans K Medium (TrueType)"=-
"Source Han Sans K Bold (TrueType)"=-
"Source Han Sans K Heavy (TrueType)"=-
"$font_name (TrueType)"="$font_file"

[HKEY_LOCAL_MACHINE\Software\Microsoft\Windows\CurrentVersion\Fonts]
"Source Han Sans SC ExtraLight (TrueType)"=-
"Source Han Sans SC Light (TrueType)"=-
"Source Han Sans SC Normal (TrueType)"=-
"Source Han Sans SC (TrueType)"=-
"Source Han Sans SC Medium (TrueType)"=-
"Source Han Sans SC Bold (TrueType)"=-
"Source Han Sans SC Heavy (TrueType)"=-
"Source Han Sans TC ExtraLight (TrueType)"=-
"Source Han Sans TC Light (TrueType)"=-
"Source Han Sans TC Normal (TrueType)"=-
"Source Han Sans TC (TrueType)"=-
"Source Han Sans TC Medium (TrueType)"=-
"Source Han Sans TC Bold (TrueType)"=-
"Source Han Sans TC Heavy (TrueType)"=-
"Source Han Sans ExtraLight (TrueType)"=-
"Source Han Sans Light (TrueType)"=-
"Source Han Sans Normal (TrueType)"=-
"Source Han Sans (TrueType)"=-
"Source Han Sans Medium (TrueType)"=-
"Source Han Sans Bold (TrueType)"=-
"Source Han Sans Heavy (TrueType)"=-
"Source Han Sans K ExtraLight (TrueType)"=-
"Source Han Sans K Light (TrueType)"=-
"Source Han Sans K Normal (TrueType)"=-
"Source Han Sans K (TrueType)"=-
"Source Han Sans K Medium (TrueType)"=-
"Source Han Sans K Bold (TrueType)"=-
"Source Han Sans K Heavy (TrueType)"=-
"$font_name (TrueType)"="$font_file"

[HKEY_CURRENT_USER\Software\Wine\Fonts\Replacements]
"Dengxian"="$font_name"
"FangSong"="$font_name"
"KaiTi"="$font_name"
"Microsoft YaHei"="$font_name"
"Microsoft YaHei UI"="$font_name"
"NSimSun"="$font_name"
"SimHei"="$font_name"
"SimKai"="$font_name"
"SimSun"="$font_name"
"SimSun-ExtB"="$font_name"
"DFKai-SB"="$font_name"
"Microsoft JhengHei"="$font_name"
"Microsoft JhengHei UI"="$font_name"
"MingLiU"="$font_name"
"PMingLiU"="$font_name"
"MingLiU-ExtB"="$font_name"
"PMingLiU-ExtB"="$font_name"
"Meiryo"="$font_name"
"Meiryo UI"="$font_name"
"MS Gothic"="$font_name"
"MS PGothic"="$font_name"
"MS Mincho"="$font_name"
"MS PMincho"="$font_name"
"MS UI Gothic"="$font_name"
"Yu Gothic"="$font_name"
"Yu Gothic UI"="$font_name"
"Yu Mincho"="$font_name"
"Batang"="$font_name"
"BatangChe"="$font_name"
"Dotum"="$font_name"
"DotumChe"="$font_name"
"Gulim"="$font_name"
"GulimChe"="$font_name"
"Gungsuh"="$font_name"
"GungsuhChe"="$font_name"
"Malgun Gothic"="$font_name"

[HKEY_CURRENT_USER\Software\Wine\X11 Driver]
"ClientSideAntiAliasWithCore"="Y"
"ClientSideAntiAliasWithRender"="Y"
"ClientSideWithRender"="Y"

[HKEY_CURRENT_USER\Software\Wine\Fonts]
"Cache"="600"
REGEOF

    run wine regedit /S 'C:\windows\Temp\cjk-font.reg'
    rm -f "$reg_unix"

    # Wine caches EnumFontFamiliesEx results; warming the cache here avoids
    # repeated expensive font scans when loading brush/material thumbnails.
    if command -v fc-cache &>/dev/null; then
        info "pre-generating font cache..."
        fc-cache -f "$fonts_dir" >> "$LOG_FILE" 2>&1 || true
    fi

    ok "CJK font: $font_name (was Source Han Sans, ~60s faster CSP startup)"
}

# ============================================================
# install Wine Gecko (the MSHTML/IE engine) into the prefix
# ============================================================
# the last things the log says, for those who do not open it
_log_end() { grep -av -e '^[-[:space:]]*$' -e 'radv is not a conformant' "$LOG_FILE" 2>/dev/null | tail -n 4 | cut -c1-200 | sed 's/^/    /'; }

wait_for() { try_for "$@" || die "$1 failed. The log ends with:
$(_log_end)"; }

try_for() {
    local msg="$1"; shift
    if [[ $DRY_RUN -eq 1 ]]; then
        ok "$msg (dry run)"
        return
    fi
    if [[ $VERBOSE -eq 1 ]]; then
        info "$msg"
        run "$@" || return 1
        ok "$msg"
        return
    fi
    local -a frames=('|' '/' '-' '\')
    local i=0
    ( trap - ERR; run "$@" ) &
    local pid=$!
    while kill -0 "$pid" 2>/dev/null; do
        printf "\r  ${TEAL}│${RESET} ${TEAL}%s${RESET} %s  " "${frames[$((i % 4))]}" "$msg"
        sleep 0.2
        i=$((i + 1))
    done
    wait "$pid" || { echo ""; return 1; }
    printf "\r"
    ok "$msg"
}

# for both kinds of programs: the Celsys setup is a 32-bit one, and Wine would stop it to ask
_install_gecko() {
    local arch dir sha msi
    for arch in x86_64 x86; do
        dir=system32 sha="$GECKO_SHA"
        [[ "$arch" == x86 ]] && dir=syswow64 sha="$GECKO32_SHA"
        dir="$WINEPREFIX/drive_c/windows/$dir/gecko/$GECKO_VERSION/wine_gecko"
        msi="wine-gecko-${GECKO_VERSION}-$arch.msi"
        if [[ -d "$dir" ]]; then
            ok "Wine Gecko ${GECKO_VERSION} $arch (already installed)"
            continue
        fi
        download_progress "Wine Gecko ${GECKO_VERSION} $arch" "$GECKO_URL/$msi" "$DOWNLOAD_DIR/$msi" "$sha"
        wait_for "installing Wine Gecko ${GECKO_VERSION} $arch" env WINEDEBUG=-all wine msiexec /i "$DOWNLOAD_DIR/$msi" /qn
        [[ $DRY_RUN -eq 1 || -d "$dir" ]] || warn "Wine Gecko ${GECKO_VERSION} $arch did not fully install"
    done
}

# Edge's updater comes with WebView2. It is never needed here, and it keeps Wine running after Clip Studio has closed
_quiet_edge() {
    local service
    for service in edgeupdate edgeupdatem; do
        run wine reg add "HKLM\\System\\CurrentControlSet\\Services\\$service" /v Start /t REG_DWORD /d 4 /f || true
    done
}

# NAME URL FILE [SHA256]
download_progress() {
    local name="$1" url="$2" dest="$3" sha="${4:-}"
    if [[ $DRY_RUN -eq 1 ]]; then
        ok "$name (dry run)"
        return
    fi
    if [[ -f "$dest" && -s "$dest" ]] && _sha_ok "$dest" "$sha"; then
        ok "$name (cached)"
        return
    fi
    local total
    total=$(curl -fsSIL "$url" \
        | awk 'tolower($1)=="content-length:" {print $2}' \
        | tail -1 | tr -d '\r' || true)
    local tmp="${dest}.part"
    if [[ -z "$total" ]] || ! [[ "$total" =~ ^[0-9]+$ ]] || [[ "$total" -eq 0 ]]; then
        wait_for "$name" wget -q --timeout=30 --tries=3 -O "$tmp" "$url"
        _sha_ok "$tmp" "$sha" || die "$name: the download is not the expected file ($url)"
        mv "$tmp" "$dest"
        return
    fi
    info "$name"
    wget -q --timeout=30 --tries=3 -O "$tmp" "$url" &
    local pid=$!
    local bw=30 current=0 pct=0 filled=0 empty=0
    while kill -0 "$pid" 2>/dev/null; do
        [[ -f "$tmp" ]] && current=$(stat -c%s "$tmp" 2>/dev/null || echo 0)
        pct=$((current * 100 / total))
        [[ $pct -gt 100 ]] && pct=100
        filled=$((pct * bw / 100))
        empty=$((bw - filled))
        printf "\r  ${TEAL}│${RESET}   ${AMBER}%s${RESET}${DIM}%s${RESET} %3d%%  %dMB/%dMB  " \
            "$(printf '█%.0s' $(seq 1 $filled) 2>/dev/null)" \
            "$(printf '░%.0s' $(seq 1 $empty) 2>/dev/null)" \
            "$pct" "$((current / 1048576))" "$((total / 1048576))"
        sleep 0.3
    done
    wait "$pid" || die "download failed: $name"
    printf "\r  ${TEAL}│${RESET}   ${AMBER}%s${RESET} 100%%  %dMB/%dMB  \n" \
        "$(printf '█%.0s' $(seq 1 $bw))" "$((total / 1048576))" "$((total / 1048576))"
    _sha_ok "$tmp" "$sha" || die "$name: the download is not the expected file ($url)"
    mv "$tmp" "$dest"
    ok "$name"
}

# Bazzite, Bluefin, Silverblue, Kinoite, SteamOS...: the system itself cannot be changed by a package manager. They do
# have dnf or pacman, so this comes first
_fixed_system() {
    [[ -e /run/ostree-booted ]] || grep -qxE 'ID="?steamos"?' /etc/os-release 2>/dev/null
}

_detect_pm() {
    _fixed_system && echo "fixed" && return
    local pm
    for pm in pacman dnf apt zypper; do
        command -v "$pm" >/dev/null 2>&1 && echo "$pm" && return
    done
    echo "unknown"
}

# single install abstraction for the detected package manager
_pm_install() {
    case "$(_detect_pm)" in
        pacman) sudo pacman -S --needed --noconfirm "$@" ;;
        dnf)    sudo dnf install -y "$@" ;;
        apt)    if [[ "$*" == *:i386* ]]; then
                    sudo dpkg --add-architecture i386 || true
                    sudo apt update || true
                fi
                sudo apt install -y "$@" ;;
        zypper) sudo zypper --non-interactive install "$@" ;;
        fixed)  brew install "$@" ;;                        # into the home folder
        *)      die "unsupported distro, install \"$*\" manually" ;;
    esac
}

# the only thing used for downloads here is  wget [options] -O FILE URL
if ! command -v wget >/dev/null 2>&1; then
    wget() {
        local out="" url=""
        while [[ $# -gt 0 ]]; do
            case "$1" in
                -O) out="$2"; shift ;;
                -*) ;;
                *)  url="$1" ;;
            esac
            shift
        done
        curl -fsSL --connect-timeout 30 --retry 3 -o "$out" "$url"
    }
fi

_gst_ok() { command -v gst-inspect-1.0 >/dev/null 2>&1 && gst-inspect-1.0 h264parse >/dev/null 2>&1; }

# The Celsys setup and winetricks' packages are 32-bit programs. Without these libraries Wine fails with
# "/lib/ld-linux.so.2: could not open", or a setup ends with "status 130"
_missing_lib32() {
    local have lib
    have="$(PATH="$PATH:/sbin:/usr/sbin" ldconfig -p 2>/dev/null)" || return 0
    [[ -n "$have" ]] || return 0
    for lib in ld-linux.so.2 libX11.so.6 libXext.so.6; do
        grep -F "$lib (libc6" <<< "$have" | grep -qv 'x86-64' || echo "$lib"
    done
}

# what is missing: "need NAME [DETAILS]" (nothing works without it) or "want NAME WHAT-FOR"
_missing_deps() {
    local lib32
    command -v curl       >/dev/null 2>&1 || echo "need curl"
    command -v unzstd     >/dev/null 2>&1 || echo "need zstd"
    command -v cabextract >/dev/null 2>&1 || echo "need cabextract"
    lib32="$(_missing_lib32 | tr '\n' ' ')"
    [[ -z "$lib32" ]] || echo "need 32-bit-libraries ${lib32% }"
    command -v python3    >/dev/null 2>&1 || echo "want python3 the desktop's own file dialogs"
    command -v xrdb       >/dev/null 2>&1 || command -v xprop >/dev/null 2>&1 || echo "want xprop following the desktop's scaling"
    _gst_ok                               || echo "want gstreamer opening movies and sound files"
}

# the packages of these names, for each package manager
_dep_packages() {
    local pm="$1" name; shift
    for name in "$@"; do
        case "$pm:$name" in
            pacman:32-bit-*)  echo lib32-glibc lib32-lib{x11,xext,xcursor,xi,xrandr,xrender,xcomposite,xfixes} lib32-fontconfig ;;
            dnf:32-bit-*)     echo glibc.i686 libX{11,ext,cursor,i,randr,render,composite,fixes}.i686 fontconfig.i686 ;;
            apt:32-bit-*)     echo libc6:i386 libx11-6:i386 libxext6:i386 libxcursor1:i386 libxi6:i386 libxrandr2:i386 \
                                   libxrender1:i386 libxcomposite1:i386 libxfixes3:i386 libfontconfig1:i386 ;;
            zypper:32-bit-*)  echo glibc-32bit libX{11-6,ext6,cursor1,i6,randr2,render1,composite1,fixes3}-32bit fontconfig-32bit ;;
            fixed:32-bit-*)   ;;                            # part of the system, not of the home folder
            pacman:xprop)     echo xorg-xprop ;;
            pacman:python3)   echo python ;;
            pacman:gstreamer) echo gst-plugins-bad gst-plugins-good ;;
            dnf:gstreamer)    echo gstreamer1-tools gstreamer1-plugins-bad-free gstreamer1-plugins-good ;;
            apt:xprop)        echo x11-utils ;;
            apt:gstreamer)    echo gstreamer1.0-tools gstreamer1.0-plugins-bad gstreamer1.0-plugins-good ;;
            zypper:gstreamer) echo gstreamer-utils gstreamer-plugins-bad gstreamer-plugins-good ;;
            fixed:xprop|fixed:gstreamer|fixed:python3) ;;   # a copy in the home folder would not be used by Wine
            *)                echo "$name" ;;
        esac
    done
}

# log file
if [[ $DRY_RUN -eq 1 ]]; then
    LOG_FILE="/dev/null"
else
    mkdir -p "$DOWNLOAD_DIR"
    : > "$LOG_FILE"
    echo "CSPenguin-Installer > $(date)" >> "$LOG_FILE"
fi

# catch anything set -e would otherwise abort on without a friendly message
trap '_on_error "$LINENO" "$BASH_COMMAND"' ERR

# detect Wine version of existing install is actually using
_detect_installed_wine() {
    [[ -f "$LAUNCH_SCRIPT" ]] || return 1
    local _v
    _v=$(grep -oP 'wine-\K[0-9]+\.[0-9]+' "$LAUNCH_SCRIPT" 2>/dev/null | head -1)
    [[ -n "$_v" ]] || return 1
    echo "$_v"
}

# compare two Wine version strings (e.g. "11.4" vs "11.12")
# echoes 1 if $1 > $2, -1 if $1 < $2, 0 if equal
_wine_version_cmp() {
    [[ "$1" == "$2" ]] && { echo 0; return; }
    local _newest
    _newest=$(printf '%s\n%s\n' "$1" "$2" | sort -V | tail -1)
    [[ "$_newest" == "$1" ]] && echo 1 || echo -1
}

# ============================================================
# detect latest Wine version from Kron4ek (excluding Proton)
# ============================================================
_latest_kron4ek_wine() {
    local _tags
    _tags=$(curl -s "https://api.github.com/repos/Kron4ek/Wine-Builds/releases" 2>/dev/null \
            | grep -oP '"tag_name":\s*"\K[^"]+' | grep -v '^proton' | head -20)
    if [[ -n "$_tags" ]]; then
        echo "$_tags" | head -1
    fi
}

# ============================================================
# fetch a patch file from local or remote
# ============================================================
_try_fetch_patch() {
    local _dir="$1" _rel="$2" _file="$3"
    [[ -f "$_dir/$_file" ]] && return 0
    mkdir -p "$_dir"
    local _tmp="${_dir}/${_file}.part"
    if wget -q -O "$_tmp" "$GH_RAW/$_rel/$_file" 2>/dev/null; then
        mv "$_tmp" "$_dir/$_file"
        return 0
    fi
    rm -f "$_tmp" 2>/dev/null
    return 1
}

# ============================================================
# extract Wine tarball to LAUNCHER_DIR
# ============================================================
_extract_wine() {
    local _wine_tar="$1"
    info "extracting Wine ${WINE_VERSION}..."
    rm -rf "$WINE_DIR"
    mkdir -p "$LAUNCHER_DIR"
    tar -xf "$_wine_tar" -C "$LAUNCHER_DIR"
    for _d in "$LAUNCHER_DIR/wine-${WINE_VERSION}-staging-amd64" \
               "$LAUNCHER_DIR/wine-${WINE_VERSION}-amd64" \
               "$LAUNCHER_DIR/wine-${WINE_VERSION}-plain-amd64"; do
        [[ -d "$_d" ]] && mv "$_d" "$WINE_DIR" && break
    done
    [[ -x "$WINE_BIN" ]] || die "Wine ${WINE_VERSION} extraction failed"
    ok "Wine ${WINE_VERSION} extracted"
}

# ============================================================
# bundle FreeType into WINE_DIR
# ============================================================
# map a missing freetype dependency (.so name) to the distro packages that
# provide it (native + 32-bit variant)
_freetype_dep_pkgs() {
    local lib="$1" pm="$2"
    case "$pm" in
        pacman)
            case "$lib" in
                libz.so*)        echo "zlib lib32-zlib" ;;
                libbz2.so*)      echo "bzip2 lib32-bzip2" ;;
                libpng16.so*)    echo "libpng lib32-libpng" ;;
                libharfbuzz.so*) echo "harfbuzz lib32-harfbuzz" ;;
                libbrotli*.so*)  echo "brotli lib32-brotli" ;;
            esac ;;
        dnf)
            case "$lib" in
                libz.so*)        echo "zlib zlib.i686" ;;
                libbz2.so*)      echo "bzip2-libs bzip2-libs.i686" ;;
                libpng16.so*)    echo "libpng libpng.i686" ;;
                libharfbuzz.so*) echo "harfbuzz harfbuzz.i686" ;;
                libbrotli*.so*)  echo "brotli brotli.i686" ;;
            esac ;;
        apt)
            case "$lib" in
                libz.so*)        echo "zlib1g zlib1g:i386" ;;
                libbz2.so*)      echo "libbz2-1.0 libbz2-1.0:i386" ;;
                libpng16.so*)    echo "libpng16-16 libpng16-16:i386" ;;
                libharfbuzz.so*) echo "libharfbuzz0b libharfbuzz0b:i386" ;;
                libbrotli*.so*)  echo "libbrotli1 libbrotli1:i386" ;;
            esac ;;
        zypper)
            case "$lib" in
                libz.so*)        echo "libz1 libz1-32bit" ;;
                libbz2.so*)      echo "libbz2-1 libbz2-1-32bit" ;;
                libpng16.so*)    echo "libpng16-16 libpng16-16-32bit" ;;
                libharfbuzz.so*) echo "libharfbuzz0 libharfbuzz0-32bit" ;;
                libbrotli*.so*)  echo "libbrotlidec1 libbrotlidec1-32bit" ;;
            esac ;;
        fixed)
            case "$lib" in
                libz.so*)        echo "zlib-ng-compat zlib-ng-compat.i686" ;;
                libbz2.so*)      echo "bzip2-libs bzip2-libs.i686" ;;
                libpng16.so*)    echo "libpng libpng.i686" ;;
                libharfbuzz.so*) echo "harfbuzz harfbuzz.i686" ;;
                libbrotli*.so*)  echo "libbrotli libbrotli.i686" ;;
            esac ;;
    esac
}

# unique list of the shared libraries the bundled FreeType cannot resolve
_freetype_missing() {
    LD_LIBRARY_PATH="$FREETYPE_DIR/lib64:$FREETYPE_DIR/lib32" \
        ldd "$FREETYPE_DIR/lib64/libfreetype.so.6" "$FREETYPE_DIR/lib32/libfreetype.so.6" 2>/dev/null \
        | grep "not found" \
        | sed 's/^[[:space:]]*\([^ ]*\) => not found.*/\1/' \
        | sort -u \
        || true
}

# copy-pasteable fix command for the given libs
_freetype_fix_hint() {
    local pm="$1"; shift
    local prefix pkgs=() lib _pair _bits
    case "$pm" in
        pacman) prefix="sudo pacman -S" ;;
        dnf)    prefix="sudo dnf install" ;;
        apt)    prefix="sudo dpkg --add-architecture i386 && sudo apt update && sudo apt install" ;;
        zypper) prefix="sudo zypper install" ;;
        fixed)  prefix="rpm-ostree install" ;;
        *)      return ;;
    esac
    for lib in "$@"; do
        _pair=$(_freetype_dep_pkgs "$lib" "$pm")
        [[ -n "$_pair" ]] || continue
        read -r -a _bits <<< "$_pair"
        [[ ${#_bits[@]} -ge 2 ]] || continue
        pkgs+=("${_bits[1]}")
    done
    [[ ${#pkgs[@]} -gt 0 ]] || return
    printf 'install the 32-bit libraries, for example:\n    %s %s\n' "$prefix" "${pkgs[*]}"
}

# some distros ship a library under a different soname than the Arch-built
# FreeType expects (e.g. Fedora ships libbz2.so.1, FreeType wants libbz2.so.1.0).
# if the real file exists on disk, link the expected name to it, in FreeType's own folder.
_freetype_fix_symlink() {
    local lib="$1"
    local base="${lib%.so*}.so"
    local real target
    while IFS= read -r real; do
        case "$(head -c5 "$real" 2>/dev/null | tail -c1 | od -An -tu1 | tr -d ' ')" in
            1) target="$FREETYPE_DIR/lib32/$lib" ;;
            2) target="$FREETYPE_DIR/lib64/$lib" ;;
            *) continue ;;
        esac
        [[ -e "$target" ]] && continue
        info "linking $lib -> $real"
        ln -sf "$real" "$target"
    done < <(find -H /usr/lib /usr/lib32 /usr/lib64 /usr/lib/x86_64-linux-gnu /usr/lib/i386-linux-gnu \
        -maxdepth 1 -name "$base.[0-9]*" 2>/dev/null | awk '{ print length, $0 }' | sort -n | cut -d' ' -f2-)
}

# ensure the bundled FreeType can resolve its dependencies, installing the
# missing 32-bit libraries when possible; dies with a fix hint if not
_freetype_resolve() {
    local _missing _pkgs=() _lib _pair _pm _hint
    _missing=$(_freetype_missing)
    [[ -n "$_missing" ]] || return 0
    if [[ $DRY_RUN -eq 1 ]]; then
        info "FreeType needs extra libraries (dry run, not installing): $(tr '\n' ' ' <<< "$_missing")"
        return 0
    fi
    _pm="$(_detect_pm)"
    [[ "$_pm" != "unknown" ]] || die "bundled FreeType is missing dependencies: $(tr '\n' ' ' <<< "$_missing")
install the missing 32-bit libraries for your distribution, then re-run the installer"
    # the library may be there under another name
    while IFS= read -r _lib; do
        _freetype_fix_symlink "$_lib"
    done <<< "$_missing"
    _missing=$(_freetype_missing)
    [[ -n "$_missing" ]] || return 0
    while IFS= read -r _lib; do
        read -r -a _pair <<< "$(_freetype_dep_pkgs "$_lib" "$_pm")"
        _pkgs+=("${_pair[@]}")
    done <<< "$_missing"
    if [[ ${#_pkgs[@]} -gt 0 && "$_pm" != fixed ]]; then
        info "installing FreeType dependencies: ${_pkgs[*]}"
        _pm_install "${_pkgs[@]}" || true
    fi
    _missing=$(_freetype_missing)
    if [[ -n "$_missing" ]]; then
        while IFS= read -r _lib; do
            _freetype_fix_symlink "$_lib"
        done <<< "$_missing"
        _missing=$(_freetype_missing)
    fi
    if [[ -n "$_missing" ]]; then
        _hint=$(_freetype_fix_hint "$_pm" $_missing)
        if [[ -n "$_hint" ]]; then
            die "bundled FreeType is still missing dependencies: $(tr '\n' ' ' <<< "$_missing")

$_hint
then re-run the installer"
        else
            die "bundled FreeType is still missing dependencies: $(tr '\n' ' ' <<< "$_missing")
install the missing 32-bit libraries for your distribution, then re-run the installer"
        fi
    fi
}

_bundle_freetype() {
    local _freetype_tar="$DOWNLOAD_DIR/freetype2-${FREETYPE_VERSION}-1-x86_64.pkg.tar.zst"
    local _freetype32_tar="$DOWNLOAD_DIR/lib32-freetype2-${FREETYPE_VERSION}-1-x86_64.pkg.tar.zst"
    local _extract_dir
    download_progress "FreeType ${FREETYPE_VERSION}" "$FREETYPE_URL" "$_freetype_tar" "$FREETYPE_SHA"
    download_progress "FreeType ${FREETYPE_VERSION} (32-bit)" "$FREETYPE32_URL" "$_freetype32_tar" "$FREETYPE32_SHA"
    info "bundling FreeType ${FREETYPE_VERSION} (32-bit + 64-bit)..."
    rm -rf "$FREETYPE_DIR"
    mkdir -p "$FREETYPE_DIR/lib64" "$FREETYPE_DIR/lib32"
    _extract_dir=$(mktemp -d "${TMPDIR:-/tmp}/csp-freetype.XXXXXX")
    (
        trap 'rm -rf -- "$_extract_dir"' EXIT
        unzstd -c "$_freetype_tar" | tar -xf - -C "$_extract_dir"
        cp "$_extract_dir"/usr/lib/libfreetype.so* "$FREETYPE_DIR/lib64/"
        rm -rf "$_extract_dir/usr/lib"
        unzstd -c "$_freetype32_tar" | tar -xf - -C "$_extract_dir"
        cp "$_extract_dir"/usr/lib32/libfreetype.so* "$FREETYPE_DIR/lib32/"
    )
    _freetype_resolve
    ok "FreeType ${FREETYPE_VERSION} bundled"
}

# ============================================================
# write both launcher scripts (PAINT + STUDIO)
# ============================================================
# What both have in common. $1: more arguments for WebView2
_launcher_head() {
    cat << LAUNCHEOF
#!/usr/bin/env bash
# as it was, for programs of the desktop that Clip Studio starts (browser, file manager, file dialog)
export CSPENGUIN_HOST_PATH="\$PATH"
export CSPENGUIN_HOST_LD_LIBRARY_PATH="\${LD_LIBRARY_PATH:-}"
export LD_LIBRARY_PATH="$FREETYPE_DIR/lib64:$FREETYPE_DIR/lib32:\${LD_LIBRARY_PATH:-}"
export PATH="$LAUNCHER_DIR/bin:$WINE_DIR/bin:\$PATH"
export WINESERVER="$WINESERVER_BIN"
export WINEPREFIX="$WINEPREFIX"
# your own settings, they stay when this script is written again: lines like CSPENGUIN_DPI=96, see the README
if [[ -r "\${XDG_CONFIG_HOME:-\$HOME/.config}/cspenguin.conf" ]]; then
    set -a; . "\${XDG_CONFIG_HOME:-\$HOME/.config}/cspenguin.conf"; set +a
fi
export WINEDEBUG=-all
export WINE_NO_WRITE_CONSOLE=1
export WINEDLLPATH="$LAUNCHER_DIR:\${WINEDLLPATH:-}"
export DXVK_ASYNC=1
export DXVK_STATE_CACHE=1
export DXVK_CONFIG_FILE="$WINEPREFIX/dxvk.conf"
export DXVK_STATE_CACHE_PATH="$WINEPREFIX"
export mesa_glthread=true
export __GL_SHADER_DISK_CACHE=1
export __GL_SHADER_DISK_CACHE_PATH="$WINEPREFIX"
export RADV_PERFTEST=gpl
export WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS="--no-sandbox --disable-gpu-compositing --disable-gpu-vsync --in-process-gpu $1--disable-renderer-accessibility --disable-extensions --disable-component-extensions-with-background-pages --disk-cache-size=33554432 --disable-features=msEdgeSidebar"
# the desktop's own file dialogs; set it to nothing for Wine's: CSPENGUIN_HELPER= csp-launch.sh
export CSPENGUIN_HELPER="\${CSPENGUIN_HELPER-$LAUNCHER_DIR/bin/csp-desktop}"

# Clip Studio's size follows the desktop's scaling (Xft.dpi: 96 = 100 %, 120 = 125 %). CSPENGUIN_DPI: a number, or off.
# A size that was set in winecfg stays.
_dpi="\${CSPENGUIN_DPI:-}" _mark="\$WINEPREFIX/.cspenguin-dpi"
if [[ "\$_dpi" != off ]]; then
    _have=\$(sed -n 's/^"LogPixels"=dword:0*//p' "\$WINEPREFIX/user.reg" 2>/dev/null | head -n1) || true
    _have=\$((16#\${_have:-60}))
    if [[ -z "\$_dpi" ]]; then
        _dpi=\$({ xrdb -query || xprop -root RESOURCE_MANAGER | sed 's/\\\\n/\n/g'; } 2>/dev/null | sed -n 's/.*Xft\.dpi:[^0-9]*\([0-9]*\).*/\1/p' | head -n1) || true
        [[ "\$_have" == 96 || "\$_have" == "\$(cat "\$_mark" 2>/dev/null)" ]] || _dpi=""
    fi
    if [[ "\$_dpi" =~ ^[0-9]+\$ ]] && (( _dpi >= 96 && _dpi <= 480 && _dpi != _have )); then
        wine reg add 'HKCU\\Control Panel\\Desktop' /v LogPixels /t REG_DWORD /d "\$_dpi" /f >/dev/null 2>&1 && echo "\$_dpi" > "\$_mark"
    fi
fi
LAUNCHEOF
}

_write_launchers() {
    mkdir -p "$LAUNCHER_DIR/bin"
    ensure_asset "patches/desktop/csp-desktop" "$SCRIPT_DIR/patches/desktop/csp-desktop"
    install -m755 "$SCRIPT_DIR/patches/desktop/csp-desktop" "$LAUNCHER_DIR/bin/csp-desktop"
    # Wine opens links and folders through xdg-open. The browser must not get Wine's libraries and settings.
    cat > "$LAUNCHER_DIR/bin/xdg-open" << 'LAUNCHEOF'
#!/usr/bin/env bash
export PATH="${CSPENGUIN_HOST_PATH:-/usr/local/bin:/usr/bin:/bin}"
if [[ -n "${CSPENGUIN_HOST_LD_LIBRARY_PATH:-}" ]]; then
    export LD_LIBRARY_PATH="$CSPENGUIN_HOST_LD_LIBRARY_PATH"
else
    unset LD_LIBRARY_PATH
fi
for _v in $(compgen -e); do
    case "$_v" in WINE*|DXVK_*|CSPENGUIN_*|STAGING_*|WEBVIEW2_*) unset "$_v" ;; esac
done
exec xdg-open "$@"
LAUNCHEOF
    chmod +x "$LAUNCHER_DIR/bin/xdg-open"

    {
        _launcher_head "--disable-background-networking --no-first-run --disable-sync "
        cat << LAUNCHEOF
CSP_EXE="$CSP_INSTALL_PATH"

# Pre-load material database into page cache to help speed up loading of materials.
# CSP stores materials as SQLite files under Documents/CELSYS/ (older versions), and AppData.
_CSP_USER="$WINEPREFIX/drive_c/users/\$(whoami)"
for _MATS_DIR in "\$_CSP_USER/Documents/CELSYS" "\$_CSP_USER/AppData/Roaming/CELSYS" "\$_CSP_USER/AppData/Local/CELSYS"; do
    [[ -d "\$_MATS_DIR" ]] || continue
    find "\$_MATS_DIR" -name "*.sqlite" -o -name "*.db" 2>/dev/null | while read -r _f; do
        cat "\$_f" > /dev/null 2>&1 &
    done
done
wait

case "\${1:-}" in
    "")                wine "\$CSP_EXE" & ;;
    clipstudiopaint:*) wine "\$CSP_EXE" -url "\$1" & ;;                 # a link in a browser
    file://*)          _f="\${1#file://}"; _f="/\${_f#*/}"; _f="\${_f//\\\\/\\\\\\\\}"
                       wine "\$CSP_EXE" "\$(winepath --windows "\$(printf '%b' "\${_f//%/\\\\x}")")" & ;;
    *)                 wine "\$CSP_EXE" "\$(winepath --windows "\$1")" & ;;
esac
WINE_PID=\$!

# without the window fix in dcomp.dll Clip Studio can get stuck in fullscreen
if [[ "\${CSPENGUIN_WINDOW_FIX:-1}" == 0 ]] && command -v wmctrl &>/dev/null && command -v xprop &>/dev/null; then
    (
        while kill -0 "\$WINE_PID" 2>/dev/null; do
            while IFS= read -r _wid; do
                _st=\$(xprop -id "\$_wid" _NET_WM_STATE 2>/dev/null)
                if [[ "\$_st" == *FULLSCREEN* ]]; then
                    wmctrl -ir "\$_wid" -b remove,fullscreen 2>/dev/null || true
                    xprop -id "\$_wid" -spy _NET_WM_STATE 2>/dev/null | while IFS= read -r _line; do
                        [[ "\$_line" == *FULLSCREEN* ]] && wmctrl -ir "\$_wid" -b remove,fullscreen 2>/dev/null || true
                    done
                    exit 0
                fi
            done < <(xprop -root _NET_CLIENT_LIST 2>/dev/null | tr ',' '\n' | while IFS= read -r _r; do
                _w=\$(echo "\$_r" | tr -d ' #')
                [[ \$(xprop -id "0x\$_w" WM_CLASS 2>/dev/null) == *clipstudiopaint* ]] && echo "0x\$_w"
            done)
            sleep 0.5
        done
    ) &
fi

wait "\$WINE_PID"
LAUNCHEOF
    } > "$LAUNCH_SCRIPT"
    chmod +x "$LAUNCH_SCRIPT"

    {
        _launcher_head ""
        cat << LAUNCHEOF
case "\${1:-}" in
    clipstudio:*) exec wine "$STUDIO_EXE" -url "\$1" ;;                 # a link in a browser
esac
exec wine "$STUDIO_EXE"
LAUNCHEOF
    } > "$LAUNCHER_STUDIO"
    chmod +x "$LAUNCHER_STUDIO"
}

_write_prewarm_service() {
    mkdir -p "$HOME/.config/systemd/user"
    # Escape the loop variable so it is expanded by the generated service,
    # not by this installer heredoc (which runs with nounset enabled).
    cat > "$HOME/.config/systemd/user/csp-wineserver.service" << EOF
[Unit]
Description=Wine server pre-warm for CSP
After=default.target

[Service]
Type=simple
Environment=PATH=$WINE_DIR/bin:/usr/bin
Environment=WINEPREFIX=$WINEPREFIX
Environment=WINESERVER=$WINESERVER_BIN
Environment=WINEDEBUG=-all
ExecStartPre=-$WINESERVER_BIN -k
ExecStartPre=-/usr/bin/bash -c 'for d in "$WINEPREFIX/drive_c/users/$(whoami)/Documents/CELSYS" "$WINEPREFIX/drive_c/users/$(whoami)/AppData/Roaming/CELSYS" "$WINEPREFIX/drive_c/users/$(whoami)/AppData/Local/CELSYS"; do [ -d "\$d" ] && find "\$d" -type f \( -name "*.sqlite" -o -name "*.db" \) -exec cat {} + > /dev/null 2>&1; done'
ExecStart=$WINESERVER_BIN -f -p
Restart=always
RestartSec=5s

[Install]
WantedBy=default.target
EOF
}

# ============================================================
# .clip files: previews in file managers, full pictures in image viewers
# ============================================================
_install_clip_files() {
    local src="$SCRIPT_DIR/patches/clip-image" data="$HOME/.local/share" thumb="$HOME/.local/bin/clip-thumbnailer"
    local view="$LAUNCHER_DIR/bin/clip-image" plugin="$LAUNCHER_DIR/qt6/imageformats/libcspenguin-clip.so" f built

    ensure_asset "patches/thumbnailer/clip-thumbnailer" "$SCRIPT_DIR/patches/thumbnailer/clip-thumbnailer"
    [[ -x "$thumb" ]] || install -Dm755 "$SCRIPT_DIR/patches/thumbnailer/clip-thumbnailer" "$thumb"
    for f in clip-image build.sh clip-image.cpp clipfile.cpp clipfile.h qt-plugin.cpp qt-plugin.json; do
        ensure_asset "patches/clip-image/$f" "$src/$f"
    done
    install -Dm755 "$src/clip-image" "$view"

    mkdir -p "$data/mime/packages" "$data/thumbnailers" "$data/applications"
    cat > "$data/mime/packages/clip.xml" << 'MIMEEOF'
<?xml version="1.0" encoding="UTF-8"?>
<mime-info xmlns="http://www.freedesktop.org/standards/shared-mime-info">
  <mime-type type="application/x-clip">
    <comment>Clip Studio Paint file</comment>
    <alias type="application/x-clipstudio"/>
    <magic priority="80"><match type="string" offset="0" value="CSFCHUNK"/></magic>
    <glob pattern="*.clip" weight="80"/>
  </mime-type>
</mime-info>
MIMEEOF
    update-mime-database "$data/mime" 2>/dev/null || true

    # GNOME, Cinnamon, MATE, Xfce and KDE (Frameworks 6) all read these
    cat > "$data/thumbnailers/clip.thumbnailer" << THUMBEOF
[Thumbnailer Entry]
TryExec=$thumb
Exec=$thumb %i %o
MimeType=application/x-clip;
THUMBEOF
    if [[ "${XDG_CURRENT_DESKTOP:-}" == *GNOME* && ! -x /usr/local/bin/clip-thumbnailer ]]; then
        info "GNOME Files runs preview programs in a sandbox that shows only /usr. For previews there, copy it yourself:"
        info "  sudo install -m755 $thumb /usr/local/bin/clip-thumbnailer"
        info "  and put that path into $data/thumbnailers/clip.thumbnailer"
    fi
    ok ".clip previews in file managers"

    # any image viewer: "Open with > Clip Studio picture" makes a PNG of all layers and opens it
    cat > "$data/applications/cspenguin-clip-view.desktop" << VIEWEOF
[Desktop Entry]
Name=Clip Studio picture (view only)
Comment=Shows a .clip file in full size in your image viewer
Exec=$LAUNCHER_DIR/bin/csp-desktop view %f
Terminal=false
Type=Application
NoDisplay=true
Icon=image-x-generic
MimeType=application/x-clip;
VIEWEOF

    # Viewers made with Qt 6 (Gwenview, digiKam, qView...) open it themselves with a plugin. It only works with the Qt
    # version it was built with or a newer one, so it is built here.
    built="$(mktemp -d)"
    if command -v g++ >/dev/null && pkg-config --exists Qt6Gui sqlite3 zlib 2>/dev/null \
            && "$src/build.sh" "$built" plugin >> "${LOG_FILE:-/dev/null}" 2>&1 && [[ -f "$built/imageformats/libcspenguin-clip.so" ]]; then
        install -Dm755 "$built/imageformats/libcspenguin-clip.so" "$plugin"
        mkdir -p "$HOME/.config/environment.d"
        cat > "$HOME/.config/environment.d/60-cspenguin.conf" << ENVEOF
# lets image viewers open Clip Studio Paint's .clip files
QT_PLUGIN_PATH=$LAUNCHER_DIR/qt6\${QT_PLUGIN_PATH:+:\$QT_PLUGIN_PATH}
ENVEOF
        "$LAUNCHER_DIR/bin/csp-desktop" associate org.kde.gwenview.desktop com.interversehq.qView.desktop org.nomacs.ImageLounge.desktop 2>/dev/null || true
        ok ".clip files in Gwenview and other Qt image viewers (after the next login)"
    elif [[ ! -f "$plugin" ]]; then
        info "no Qt 6 development files: .clip files open in image viewers through \"Clip Studio picture (view only)\""
    fi
    rm -rf "$built"
    update-desktop-database "$data/applications" 2>/dev/null || true
}

_install_patches() {
    local _patches_win="$SCRIPT_DIR/patches/x86_64-windows-wine${WINE_VERSION}"
    local _patches_unix="$SCRIPT_DIR/patches/x86_64-unix-wine${WINE_VERSION}"

    if [[ ! -f "$_patches_win/mfplat.dll" ]] ||
       [[ ! -f "$_patches_win/mfreadwrite.dll" ]] ||
       [[ ! -f "$_patches_win/winegstreamer.dll" ]] ||
       [[ ! -f "$_patches_unix/winegstreamer.so" ]]; then
        # try to fetch the exact version from remote
        local _fallback="$DOWNLOAD_DIR/patches/x86_64-windows-wine${WINE_VERSION}"
        if _try_fetch_patch "$_fallback" "patches/x86_64-windows-wine${WINE_VERSION}" "mfplat.dll" &&
           _try_fetch_patch "$_fallback" "patches/x86_64-windows-wine${WINE_VERSION}" "mfreadwrite.dll" &&
           _try_fetch_patch "$_fallback" "patches/x86_64-windows-wine${WINE_VERSION}" "winegstreamer.dll"; then
            _patches_win="$_fallback"
            local _ufallback="$DOWNLOAD_DIR/patches/x86_64-unix-wine${WINE_VERSION}"
            _try_fetch_patch "$_ufallback" "patches/x86_64-unix-wine${WINE_VERSION}" "winegstreamer.so" || true
            _patches_unix="$_ufallback"
        fi
    fi

    local _ok=0
    if [[ -f "$_patches_win/mfplat.dll" ]] &&
       [[ -f "$_patches_win/mfreadwrite.dll" ]] &&
       [[ -f "$_patches_win/winegstreamer.dll" ]] &&
       [[ -f "$_patches_unix/winegstreamer.so" ]]; then
        mkdir -p "$SYS32"
        local _wine_win="$WINE_DIR/lib/wine/x86_64-windows"
        [[ -d "$_wine_win" ]] || _wine_win="$WINE_DIR/lib64/wine/x86_64-windows"
        local _wine_unix="$WINE_DIR/lib/wine/x86_64-unix"
        [[ -d "$_wine_unix" ]] || _wine_unix="$WINE_DIR/lib64/wine/x86_64-unix"

        if [[ -d "$_wine_win" ]]; then
            for dll in mfplat.dll mfreadwrite.dll winegstreamer.dll; do
                [[ -f "$_patches_win/$dll" ]] && cp "$_patches_win/$dll" "$_wine_win/$dll" && cp "$_patches_win/$dll" "$SYS32/$dll"
            done
            _ok=1
        fi
        if [[ -d "$_patches_unix" ]] && [[ -d "$_wine_unix" ]]; then
            [[ -f "$_patches_unix/winegstreamer.so" ]] && cp "$_patches_unix/winegstreamer.so" "$_wine_unix/winegstreamer.so"
        fi
    fi

    if [[ $_ok -eq 1 ]]; then
        if ! run wine reg add "HKCU\\Software\\Wine\\DllOverrides" /v "mfplat" /t REG_SZ /d "native,builtin" /f ||
           ! run wine reg add "HKCU\\Software\\Wine\\DllOverrides" /v "mfreadwrite" /t REG_SZ /d "native,builtin" /f; then
            # wine reg add can potentially fail during a Wine version upgrade (prefix migration,
            # new wineserver not ready).  Fall back to writing a .reg file directly.
            local _reg_tmp="$WINEPREFIX/drive_c/windows/Temp/mf-overrides.reg"
            cat > "$_reg_tmp" << 'REGEOF'
REGEDIT4

[HKEY_CURRENT_USER\Software\Wine\DllOverrides]
"mfplat"="native,builtin"
"mfreadwrite"="native,builtin"
REGEOF
            run wine regedit /S 'C:\windows\Temp\mf-overrides.reg' || warn "failed to set mfplat/mfreadwrite overrides"
            rm -f "$_reg_tmp"
        fi
        ok "patches applied: video export"
    else
        warn "exact patches not available for Wine ${WINE_VERSION}; video export may not work"
    fi
}

# existing install found and no mode flag given -- ask what to do
if [[ $UPDATE_ONLY -eq 0 ]] && [[ $UPDATE_WINE -eq 0 ]] && [[ -f "$LAUNCH_SCRIPT" ]]; then
    _found_wine=$(_detect_installed_wine || echo "unknown")
    echo ""
    echo -e "  ${YELLOW}${BOLD}existing CSPenguin install found${RESET} ${DIM}(Wine $_found_wine, $LAUNCHER_DIR)${RESET}"
    echo ""
    echo "    1) update       - regenerate launch scripts/config only; keeps your CSP install and Wine version as-is (fast)"
    echo "    2) update wine  - install or repair the supported bundled Wine runtime"
    echo "    3) reinstall    - run the full installer again"
    echo "    4) cancel"
    echo ""
    _choice=""
    read -t 10 -rp "  choice [will automatically cancel in 10s]: " _choice </dev/tty || true
    echo ""
    _log "menu (existing install found): choice='${_choice:-<empty/timeout>}'"
    case "${_choice:-4}" in
        1) UPDATE_ONLY=1; info "selected: update" ;;
        2) UPDATE_WINE=1; info "selected: update wine" ;;
        3) ok "proceeding with fresh install" ;;
        *) info "cancelled"; exit 0 ;;
    esac
fi

# --update/--update-wine given but no existing install found
if [[ $UPDATE_ONLY -eq 1 || $UPDATE_WINE -eq 1 ]] && [[ ! -f "$LAUNCH_SCRIPT" ]]; then
    _flag_name="--update"
    [[ $UPDATE_WINE -eq 1 ]] && _flag_name="--update-wine"
    echo ""
    echo -e "  ${YELLOW}${BOLD}no existing CSPenguin install found${RESET} ${DIM}($LAUNCHER_DIR)${RESET}"
    echo "  $_flag_name needs an existing install to update."
    echo ""
    echo "    1) install now - run a full fresh install instead"
    echo "    2) cancel"
    echo ""
    _choice=""
    read -t 10 -rp "  choice [will automatically cancel in 10s]: " _choice </dev/tty || true
    echo ""
    _log "menu (no existing install, $_flag_name given): choice='${_choice:-<empty/timeout>}'"
    case "${_choice:-2}" in
        1) UPDATE_ONLY=0; UPDATE_WINE=0; ok "proceeding with fresh install" ;;
        *) info "cancelled"; exit 0 ;;
    esac
fi

# ============================================================
# --update-wine / -w : install the supported Wine runtime without reinstalling CSP
# ============================================================
if [[ $UPDATE_WINE -eq 1 ]]; then
    echo ""
    echo -e "  ${TEAL}${BOLD}[*] Wine update mode${RESET}"
    echo ""

    # detect currently installed Wine version
    _current_wine=$(_detect_installed_wine) \
        || die "could not detect installed Wine version from $LAUNCH_SCRIPT"
    info "currently installed:     Wine $_current_wine"
    info "this installer supports: Wine $WINE_VERSION"

    # informational only -- let the user know if upstream has moved past
    # what this installer currently supports
    info "checking upstream for newer Wine releases..."
    _upstream_latest=$(_latest_kron4ek_wine || true)
    if [[ -n "$_upstream_latest" ]] && [[ "$_upstream_latest" != "$WINE_VERSION" ]]; then
        warn "Wine $_upstream_latest is available upstream, but this installer's patches are only tested against Wine $WINE_VERSION"
        info "check https://github.com/parka6060/CSPenguin-Installer for an updated installer script"
    fi

    if [[ "$_current_wine" == "$WINE_VERSION" ]]; then
        echo ""
        echo -e "  ${YELLOW}${BOLD}already at supported Wine $WINE_VERSION${RESET} ${DIM}-- nothing to update${RESET}"
        echo ""
        echo "    1) update    - regenerate launch scripts/config anyway"
        echo "    2) reinstall - run the full installer again"
        echo "    3) cancel"
        echo ""
        _choice=""
        read -t 10 -rp "  choice [will automatically cancel in 10s]: " _choice </dev/tty || true
        echo ""
        _log "menu (already at supported Wine $WINE_VERSION): choice='${_choice:-<empty/timeout>}'"
        case "${_choice:-3}" in
            1) UPDATE_WINE=0; UPDATE_ONLY=1; info "selected: update" ;;
            2) UPDATE_WINE=0; UPDATE_ONLY=0; ok "proceeding with fresh install" ;;
            *) info "cancelled"; exit 0 ;;
        esac
    else
        if [[ "$(_wine_version_cmp "$WINE_VERSION" "$_current_wine")" == "-1" ]]; then
            echo ""
            echo -e "  ${YELLOW}${BOLD}current wine version: $_current_wine is newer than the recommended wine version: $WINE_VERSION${RESET}"
            echo -e "  ${DIM}continuing will downgrade to $WINE_VERSION to ensure compatibility.${RESET}"
            echo ""
            _confirm=""
            read -t 10 -rp "  continue with downgrade? [y/N, cancels in 10s]: " _confirm </dev/tty || true
            _log "downgrade confirmation ($_current_wine -> $WINE_VERSION): answer='${_confirm:-<empty/timeout>}'"
            [[ "$_confirm" =~ ^[Yy]$ ]] || { info "cancelled"; exit 0; }
            ok "downgrading Wine $_current_wine -> $WINE_VERSION"
        else
            ok "upgrading Wine $_current_wine -> $WINE_VERSION"
        fi

        # download the supported Wine build
        _wine_tar="$DOWNLOAD_DIR/wine-${WINE_VERSION}-amd64.tar.xz"
        mkdir -p "$DOWNLOAD_DIR"
        download_progress "Wine ${WINE_VERSION}" "$WINE_URL" "$_wine_tar" "$WINE_SHA"

        _extract_wine "$_wine_tar"
        _bundle_freetype

        # Keep an existing opt-in pre-warm service pointed at the new runtime.
        _prewarm_service="$HOME/.config/systemd/user/csp-wineserver.service"
        if [[ -f "$_prewarm_service" ]]; then
            _prewarm_enabled=0
            systemctl --user is-enabled csp-wineserver.service &>/dev/null && _prewarm_enabled=1
            _write_prewarm_service
            systemctl --user daemon-reload 2>/dev/null || warn "could not reload wineserver service"
            if [[ $_prewarm_enabled -eq 1 ]]; then
                systemctl --user restart csp-wineserver.service 2>/dev/null \
                    || warn "could not restart wineserver service"
            fi
        fi

        # clean up old Wine version
        _old_wine_dir="$LAUNCHER_DIR/wine-${_current_wine}"
        if [[ -d "$_old_wine_dir" ]] && [[ "$_old_wine_dir" != "$WINE_DIR" ]]; then
            rm -rf "$_old_wine_dir"
            info "removed old Wine ${_current_wine}"
        fi

        _wine_env
        _install_dcomp
        _install_patches
        _host_env

        _write_launchers
        info "launcher scripts regenerated"
        _install_clip_files

        # refresh desktop database
        update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true

        # kill old wineserver, start new one
        "$WINESERVER_BIN" -k 2>/dev/null || true

        ok "update to Wine ${WINE_VERSION} complete!"
        exit 0
    fi
fi

# --update: skip install steps, just regenerate launch scripts + config
if [[ $UPDATE_ONLY -eq 1 ]]; then
    # WINE_VERSION above is the pin, not necessarily what's on disk -- if it
    # doesn't exist, fall back to whatever Wine version is actually installed.
    if [[ ! -d "$WINE_DIR" ]]; then
        _installed_wine=$(_detect_installed_wine || true)
        if [[ -n "$_installed_wine" ]] && [[ -d "$LAUNCHER_DIR/wine-${_installed_wine}" ]]; then
            WINE_VERSION="$_installed_wine"
            WINE_DIR="$LAUNCHER_DIR/wine-${WINE_VERSION}"
            WINE_BIN="$WINE_DIR/bin/wine"
            WINESERVER_BIN="$WINE_DIR/bin/wineserver"
            FREETYPE_DIR="$WINE_DIR/lib/freetype2-${FREETYPE_VERSION}"
        fi
    fi

    if [[ ! -d "$WINE_DIR" ]]; then
        die "Wine not found at $WINE_DIR — run a full install first"
    fi
    if ! _locate_csp; then
        die "CSP not found at $CSP_INSTALL_PATH — run a full install first"
    fi

    echo ""
    echo -e "  ${TEAL}${BOLD}CSPenguin update mode${RESET}"
    echo -e "  ${DIM}regenerating launch scripts, config, and service${RESET}"
    echo ""

    # registry tweaks
    step "configuration"
    _wine_env
    run wine reg add "HKCU\\Software\\Wine\\WineDbg" /v ShowCrashDialog /t REG_DWORD /d 0 /f || true
    run wine reg add "HKLM\\System\\CurrentControlSet\\Services\\PlugPlay" /v Start /t REG_DWORD /d 4 /f || true
    run wine reg add "HKLM\\System\\CurrentControlSet\\Services\\WineBus" /v Start /t REG_DWORD /d 4 /f || true
    cat > "$WINEPREFIX/dxvk.conf" << 'DXVKEOF'
dxgi.deferSurfaceCreation = True
dxvk.enableGraphicsPipelineLibrary = True
dxvk.numCompilerThreads = 0
dxvk.maxChunkSize = 16
DXVKEOF
    ok "registry + dxvk.conf"
    _install_dcomp
    _quiet_edge
    install_cjk_font_fix
    _bundle_freetype
    _install_gecko
    if pgrep -f 'CLIPStudio(Paint)?\.exe' >/dev/null 2>&1; then
        warn "Clip Studio is running: close it and start it again to use the new version"
    fi

    # fall through to step 6 and step 7, heh 6 7 >:D
fi

if [[ $UPDATE_ONLY -eq 0 ]]; then

# banner + version select

echo ""
echo ""
echo -e "          .--."
echo -e "         |o_o |  ${TEAL}${BOLD}CSPenguin-Installer!${RESET}"
echo -e "         |:_/ |  ${DIM}Never stop drawing.${RESET}"
echo -e "        //   \\ \\"
echo -e "       (|     | )  ${DIM}this script may ask for your password${RESET}"
echo -e "      /'\_   _/\`\\  ${DIM}to install packages that are${RESET}"
echo -e "      \___)=(___/  ${DIM}missing.${RESET}"
echo ""
echo ""
CSP_VERSION="" CSP_URL="" CSP_EXE_NAME="" CSP_SETUP=""
if [[ -n "$SETUP_ARG" ]]; then
    _use_setup "$SETUP_ARG" || die "nothing to install from"
else
echo -e "  ${BOLD}Which version of Clip Studio Paint?${RESET}"
echo "    1) 5.1.2 (latest)"
echo "    2) 5.0.4 (perpetual)"
echo "    3) 4.1.0"
echo "    4) 4.0.10 (perpetual)"
echo "    5) 3.2.3"
echo "    6) 3.0.8 (perpetual)"
echo "    7) 2.3.4"
echo "    8) 2.0.6 (perpetual)"
echo "    9) 1.13.2"
echo "    10) a setup you already have, or a URL"
echo ""

while true; do
    read -rp "  choice [1]: " choice </dev/tty
    choice="${choice:-1}"
    case "$choice" in
        1) CSP_VERSION="512"; break ;;
        2) CSP_VERSION="504"; break ;;
        3) CSP_VERSION="410"; break ;;
        4) CSP_VERSION="4010"; break ;;
        5) CSP_VERSION="323"; break ;;
        6) CSP_VERSION="308"; break ;;
        7) CSP_VERSION="234"; break ;;
        8) CSP_VERSION="206"; break ;;
        9) CSP_VERSION="1132"; break ;;
        10)
            read -rp "  the setup, the folder it lies in, or a URL: " custom </dev/tty
            _use_setup "$custom" || continue
            break ;;
        *) echo "  pick 1-10" ;;
    esac
done
fi

if [[ "$CSP_VERSION" != "custom" ]]; then
    CSP_URL="https://vd.clipstudio.net/clipcontent/paint/app/${CSP_VERSION}/CSP_${CSP_VERSION}w_setup.exe"
    CSP_EXE_NAME="CSP_${CSP_VERSION}w_setup.exe"
fi
# [1/7] dependencies

step "dependencies"
info "checking for required system packages..."

_deps="$(_missing_deps)"
if [[ -n "$_deps" ]]; then
    _pm="$(_detect_pm)"
    _names=()
    while read -r _kind _name _what; do
        _names+=("$_name")
        if [[ "$_kind" == need ]]; then warn "missing: $_name${_what:+ ($_what)}"; else info "missing: $_name, for $_what"; fi
    done <<< "$_deps"
    read -r -a _pkgs <<< "$(_dep_packages "$_pm" "${_names[@]}" | tr '\n' ' ')"
    [[ "$_pm" == dnf ]] && _pkgs+=(freetype.i686)
    [[ "$_pm" == apt ]] && _pkgs+=(dirmngr ca-certificates)
    if [[ "$_pm" == unknown ]] || { [[ "$_pm" == fixed ]] && { ! command -v brew >/dev/null 2>&1 || grep -q '^need 32-bit' <<< "$_deps"; }; }; then
        if grep -q '^need' <<< "$_deps"; then
            die "install these with your distribution's tools, then re-run: $(sed -n 's/^need //p' <<< "$_deps" | tr '\n' ' ')$(
                [[ "$_pm" != fixed ]] || printf '\n(on Bazzite and other image based systems: rpm-ostree install NAME, and restart)')"
        fi
    elif [[ ${#_pkgs[@]} -gt 0 ]]; then
        printf "  ${TEAL}│${RESET} " || true
        read -rp "  install ${_pkgs[*]} automatically? [Y/n]: " _ans </dev/tty
        if [[ $DRY_RUN -eq 1 ]]; then
            ok "dependencies (dry run)"
        elif [[ "${_ans:-y}" =~ ^[Yy]$ ]]; then
            _pm_install "${_pkgs[@]}" || warn "could not install everything"
        fi
        if [[ $DRY_RUN -eq 0 ]] && grep -q '^need' <<< "$(_missing_deps)"; then
            die "still missing: $(_missing_deps | sed -n 's/^need //p' | tr '\n' ' ')- install it, then re-run"
        fi
    fi
fi

ok "dependencies"

# [2/7] downloads

step "downloads"
info "grabbing Wine, WebView2, and the CSP installer."
if [[ $DRY_RUN -eq 0 ]]; then
    mkdir -p "$DOWNLOAD_DIR" "$LAUNCHER_DIR"
fi

_wine_tar="$DOWNLOAD_DIR/wine-${WINE_VERSION}-amd64.tar.xz"
_need_wine=0
[[ ! -x "$WINE_BIN" ]] && _need_wine=1

if [[ -n "${CSP_URL:-}" ]]; then
    CSP_SETUP="$DOWNLOAD_DIR/$CSP_EXE_NAME"
    download_progress "Clip Studio Paint" "$CSP_URL" "$CSP_SETUP"
    if [[ $DRY_RUN -eq 0 ]] && ! _is_program "$CSP_SETUP"; then
        rm -f "$CSP_SETUP"
        die "what came from $CSP_URL is not a Windows program"
    fi
else
    ok "Clip Studio Paint (local file)"
fi

_dl_pids=()
_dl_names=()
_dl_dests=()
_dl_tmps=()
_dl_shas=()

_queue_dl() {
    local name="$1" url="$2" dest="$3" sha="${4:-}"
    if [[ $DRY_RUN -eq 0 && -f "$dest" && -s "$dest" ]] && _sha_ok "$dest" "$sha"; then
        ok "$name (cached)"
        return
    fi
    if [[ $DRY_RUN -eq 1 ]]; then
        ok "$name (dry run)"
        return
    fi
    local tmp="${dest}.part"
    wget -q --timeout=30 --tries=3 -O "$tmp" "$url" &
    _dl_pids+=($!)
    _dl_names+=("$name")
    _dl_dests+=("$dest")
    _dl_tmps+=("$tmp")
    _dl_shas+=("$sha")
}

[[ $_need_wine -eq 1 ]] && _queue_dl "Wine ${WINE_VERSION}" "$WINE_URL" "$_wine_tar" "$WINE_SHA" \
                         || ok "Wine ${WINE_VERSION} (cached)"
_queue_dl "WebView2 Runtime" "$WEBVIEW2_URL" "$DOWNLOAD_DIR/MicrosoftEdgeWebView2RuntimeInstallerX64.exe" "$WEBVIEW2_SHA"
_queue_dl "winetricks" "$WINETRICKS_URL" "$WINETRICKS_BIN"

if [[ ${#_dl_pids[@]} -gt 0 ]]; then
    _frames=('|' '/' '-' '\')
    _i=0
    _remaining=${#_dl_pids[@]}
    while [[ $_remaining -gt 0 ]]; do
        for _j in "${!_dl_pids[@]}"; do
            if [[ -n "${_dl_pids[$_j]:-}" ]] && ! kill -0 "${_dl_pids[$_j]}" 2>/dev/null; then
                wait "${_dl_pids[$_j]}" || die "download failed: ${_dl_names[$_j]}"
                _sha_ok "${_dl_tmps[$_j]}" "${_dl_shas[$_j]}" || die "${_dl_names[$_j]}: the download is not the expected file"
                mv "${_dl_tmps[$_j]}" "${_dl_dests[$_j]}"
                printf "\r%80s\r" ""
                ok "${_dl_names[$_j]}"
                unset '_dl_pids[$_j]'
                _remaining=$((_remaining - 1))
            fi
        done
        if [[ $_remaining -gt 0 ]]; then
            _pending=""
            for _j in "${!_dl_names[@]}"; do
                [[ -n "${_dl_pids[$_j]:-}" ]] && _pending+="${_dl_names[$_j]}, "
            done
            _pending="${_pending%, }"
            printf "\r  ${TEAL}│${RESET} ${TEAL}%s${RESET} ${DIM}%s${RESET}  " "${_frames[$((_i % 4))]}" "$_pending"
            sleep 0.2
            _i=$((_i + 1))
        fi
    done
fi

if [[ $_need_wine -eq 1 ]] && [[ $DRY_RUN -eq 0 ]]; then
    _extract_wine "$_wine_tar"
    _bundle_freetype
fi

if [[ $DRY_RUN -eq 0 ]]; then
    chmod +x "$WINETRICKS_BIN"
    _wine_env
fi

# For debugging when using a VM, avoids error during testing
if [[ -z "${LIBGL_ALWAYS_SOFTWARE:-}" ]] \
    && command -v systemd-detect-virt >/dev/null 2>&1 \
    && [[ "$(systemd-detect-virt 2>/dev/null)" != "none" ]]; then
    export LIBGL_ALWAYS_SOFTWARE=1
    export MESA_LOADER_DRIVER_OVERRIDE=llvmpipe
    ok "Mesa software rendering (VM without working DRI3)"
fi

# [3/7] wine prefix

step "wine prefix"
info "setting up a fresh Wine environment for CSP."
if [[ $DRY_RUN -eq 0 ]]; then
    "$WINESERVER_BIN" -k 2>/dev/null || true
    sleep 0.5
    # left over from an installation that stopped here: Wine does not repair it
    if [[ -d "$WINEPREFIX" && ! -s "$SYS32/kernel32.dll" ]]; then
        _broken="$WINEPREFIX.incomplete-$(date +%Y%m%d-%H%M%S)"
        mv "$WINEPREFIX" "$_broken"
        warn "the Wine folder was incomplete and is now $_broken"
    fi
fi
# mscoree off: otherwise a window asks for Wine Mono, and dotnet48 replaces that in the next step anyway
wait_for "initialising prefix" env WINEDEBUG=-all WINEDLLOVERRIDES="mscoree=d" wineboot --init

# Wine 11 has no esync or fsync, it uses the kernel's ntsync
if [[ -e /dev/ntsync ]]; then
    ok "ntsync"
elif modinfo ntsync >/dev/null 2>&1; then
    info "the kernel's ntsync is not switched on; for a faster Wine:"
    info "  echo ntsync | sudo tee /etc/modules-load.d/ntsync.conf && sudo modprobe ntsync"
else
    info "this kernel has no ntsync (6.14 or newer has it); Wine works without it, a little slower"
fi

# [4/7] runtime + patches

step "runtime + patches"
info "installing fonts, libraries, and fixes."

if [[ $SKIP_WINETRICKS -eq 1 ]]; then
    ok "winetricks (skipped)"
else
    _wt_missing() {
        local pkg
        _wt_needed=()
        for pkg in corefonts vcrun2022 dotnet48 dxvk vkd3d; do
            grep -qx "$pkg" "$WINEPREFIX/winetricks.log" 2>/dev/null || _wt_needed+=("$pkg")
        done
    }
    _wt_missing
    if [[ ${#_wt_needed[@]} -eq 0 ]]; then
        ok "winetricks packages (already installed)"
    else
        [[ " ${_wt_needed[*]} " == *" dotnet48 "* ]] && warn "this takes 5 min on a fast computer and connection, 30 on a slow one, go pet a cat!"
        if ! try_for "${_wt_needed[*]}" env WINEDEBUG=-all "$WINETRICKS_BIN" -q "${_wt_needed[@]}"; then
            # mostly a download that broke off
            _wt_missing
            warn "that did not work, trying again: ${_wt_needed[*]}"
            "$WINESERVER_BIN" -k 2>/dev/null || true
            wait_for "${_wt_needed[*]}" env WINEDEBUG=-all "$WINETRICKS_BIN" -q "${_wt_needed[@]}"
        fi
    fi
fi

_install_gecko

# compatibility settings (must be after winetricks, dotnet48 resets the version)
if [[ $DRY_RUN -eq 0 ]]; then
    run wine reg add "HKCU\\Software\\Wine" /v Version /t REG_SZ /d "win10" /f || warn "failed to set windows version"
    run wine reg add "HKCU\\Software\\Wine\\DllOverrides" /v "concrt140" /t REG_SZ /d "native,builtin" /f || warn "failed to set concrt140 override"
    run wine reg add "HKCU\\Software\\Wine\\WineDbg" /v ShowCrashDialog /t REG_DWORD /d 0 /f || warn "failed to suppress crash dialog"

    # Disable unnecessary Wine services that slow down startup
    run wine reg add "HKLM\\System\\CurrentControlSet\\Services\\PlugPlay" /v Start /t REG_DWORD /d 4 /f || true
    run wine reg add "HKLM\\System\\CurrentControlSet\\Services\\WineBus" /v Start /t REG_DWORD /d 4 /f || true

    cat > "$WINEPREFIX/dxvk.conf" << 'EOF'
dxgi.deferSurfaceCreation = True
dxvk.enableGraphicsPipelineLibrary = True
dxvk.numCompilerThreads = 0
dxvk.maxChunkSize = 16
EOF
fi
ok "windows version: win10"
ok "dll overrides + dxvk.conf"

if [[ $DRY_RUN -eq 1 ]]; then
    ok "dcomp.dll (login/store panels)"
    ok "mfplat + winegstreamer (video export)"
    ok "CJK font: WenQuanYi Micro Hei (dry run)"
else
    mkdir -p "$LAUNCHER_DIR"

    _install_dcomp
    _install_patches
    install_cjk_font_fix
fi

# [5/7] install CSP

step "install CSP"

if [[ $DRY_RUN -eq 1 ]]; then
    ok "WebView2 Runtime (dry run)"
    gap
    msg "${BOLD}press enter to launch the CSP installer.${RESET}"
    msg "${DIM}complete the installer as normal.${RESET}"
    gap
    printf "  ${TEAL}│${RESET}   " || true
    read -rp "press enter to continue..." </dev/tty
    ok "Clip Studio Paint (dry run)"
else
    info "installing WebView2 (for login/store panels)."
    try_for "WebView2 Runtime" env WINEDEBUG=-all WINEDLLOVERRIDES="winemenubuilder.exe=d" \
        wine "$DOWNLOAD_DIR/MicrosoftEdgeWebView2RuntimeInstallerX64.exe" /silent /install \
        || warn "WebView2 installer exited with an error"
    _quiet_edge
    env WINEDEBUG=-all wineserver -k 2>/dev/null || true
    sleep 1

    gap
    msg "${BOLD}press enter to launch the CSP installer.${RESET}"
    msg "${DIM}complete the installer as normal.${RESET}"
    gap
    printf "  ${TEAL}│${RESET}   " || true
    read -rp "press enter to continue..." </dev/tty
    info "CSP installer running, come back when done..."
    env WINEDEBUG=-all WINEDLLOVERRIDES="winemenubuilder.exe=d" \
        wine "$CSP_SETUP" >> "$LOG_FILE" 2>&1 &
    wait $! || die "CSP installer failed"
    _locate_csp || die "CSP not found after install, did you complete the installer?"

    find "$HOME/.local/share/applications" -name "*CLIP STUDIO PAINT*.desktop" -delete 2>/dev/null || true
    find "$HOME/Desktop" -name "*CLIP STUDIO PAINT*.desktop" -delete 2>/dev/null || true
    ok "Removed installer-generated launchers"

    ok "Clip Studio Paint"

    run wine reg add "HKCU\\Software\\Wine\\AppDefaults\\msedgewebview2.exe" /v Version /t REG_SZ /d "win7" /f || warn "failed to set webview2 version"
    run wine reg add "HKCU\\Software\\Wine\\AppDefaults\\CLIPStudioPaint.exe" /v Version /t REG_SZ /d "win81" /f || warn "failed to set CSP version"
    run wine reg add "HKCU\\Software\\Wine\\AppDefaults\\CLIPStudio.exe" /v Version /t REG_SZ /d "win81" /f || warn "failed to set CLIP STUDIO version"
fi

fi # end UPDATE_ONLY skip

# [6/7] desktop integration

step "desktop integration"
_host_env
info "creating app shortcuts and file previews."

if [[ $DRY_RUN -eq 1 ]]; then
    ok "launch scripts (dry run)"
    ok "desktop entries (dry run)"
    if [[ "${XDG_CURRENT_DESKTOP:-}" == *"KDE"* ]]; then
        ok "KDE window rules (dry run)"
    fi
    ok ".clip previews and image viewers (dry run)"
else

# --- APP ICONS ---
# They come from the installed programs, or else from the Wikimedia Commons. We avoid shipping them in the repo to comply
# with trademark laws.
ICON_THEME_DIR="$HOME/.local/share/icons/hicolor/256x256/apps"
ICON_PAINT="$ICON_THEME_DIR/clipstudiopaint.png"
ICON_STUDIO="$ICON_THEME_DIR/clipstudio.png"
ICON_URL="https://upload.wikimedia.org/wikipedia/commons/1/14/Clipstudiopaint_app_logo.png"
mkdir -p "$ICON_THEME_DIR"

# both programs have the same one, so Clip Studio's gets a small mark: two equal ones in a taskbar look like one program
# that is there twice
_program_icon() {
    local kind="$1" program="$2" dest="$3" tmp="$3.part"
    if "$LAUNCHER_DIR/bin/csp-desktop" "$kind" "$program" "$tmp" 2>/dev/null \
        || { wget -q --timeout=30 --tries=3 -O "$tmp" "$ICON_URL" && head -c4 "$tmp" | grep -q PNG; }; then
        mv "$tmp" "$dest"
        # earlier versions put a download there
        rm -f "$HOME/.local/share/icons/hicolor/512x512/apps/$(basename "$dest")"
        ok "icon: $(basename "$dest")"
    else
        rm -f "$tmp" 2>/dev/null || true
        [[ -f "$dest" ]] || warn "no icon: $(basename "$dest")"
    fi
}

_write_launchers
ok "launch scripts"
_program_icon icon        "$CSP_INSTALL_PATH" "$ICON_PAINT"
_program_icon marked-icon "$STUDIO_EXE"       "$ICON_STUDIO"

DESKTOP_FILE="$HOME/.local/share/applications/clipstudiopaint.desktop"
DESKTOP_STUDIO="$HOME/.local/share/applications/clipstudio.desktop"
mkdir -p "$HOME/.local/share/applications"

cat > "$DESKTOP_FILE" << EOF
[Desktop Entry]
Name=Clip Studio Paint
Exec=$LAUNCH_SCRIPT %u
Terminal=false
Type=Application
Categories=Graphics;
MimeType=application/x-clip;x-scheme-handler/clipstudiopaint;
StartupWMClass=clipstudiopaint.exe
Icon=$ICON_PAINT
EOF

cat > "$DESKTOP_STUDIO" << EOF
[Desktop Entry]
Name=CLIP STUDIO
Exec=$LAUNCHER_STUDIO %u
Terminal=false
Type=Application
Categories=Graphics;
MimeType=x-scheme-handler/clipstudio;
StartupWMClass=clipstudio.exe
Icon=$ICON_STUDIO
EOF

chmod +x "$DESKTOP_FILE" "$DESKTOP_STUDIO"
ok "desktop entries"

if [[ "${XDG_CURRENT_DESKTOP:-}" == *"KDE"* ]]; then
    # the folder has another name in other languages
    _desktop_dir="$(xdg-user-dir DESKTOP 2>/dev/null || true)"
    [[ -d "$_desktop_dir" && "$_desktop_dir" != "$HOME" ]] || _desktop_dir="$HOME/Desktop"
    cp "$DESKTOP_FILE"   "$_desktop_dir/clipstudiopaint.desktop" 2>/dev/null || true
    cp "$DESKTOP_STUDIO" "$_desktop_dir/clipstudio.desktop"      2>/dev/null || true

    _kwinrc="$HOME/.config/kwinrulesrc"
    _kwc="" _krc=""
    if command -v kwriteconfig6 >/dev/null 2>&1; then
        _kwc=kwriteconfig6; _krc=kreadconfig6
    elif command -v kwriteconfig5 >/dev/null 2>&1; then
        _kwc=kwriteconfig5; _krc=kreadconfig5
    fi

    if [[ -n "$_kwc" ]]; then
        _write_kwin_subwindow_rule() {
            local uuid="$1"
            $_kwc --file kwinrulesrc --group "$uuid" --key Description "CSPenguin: CSP subwindows on top"
            $_kwc --file kwinrulesrc --group "$uuid" --key below false
            $_kwc --file kwinrulesrc --group "$uuid" --key belowrule 3
            $_kwc --file kwinrulesrc --group "$uuid" --key above true
            $_kwc --file kwinrulesrc --group "$uuid" --key aboverule 3
            $_kwc --file kwinrulesrc --group "$uuid" --key fsplevel 3
            $_kwc --file kwinrulesrc --group "$uuid" --key fsplevelrule 2
            $_kwc --file kwinrulesrc --group "$uuid" --key hastransientparent true
            $_kwc --file kwinrulesrc --group "$uuid" --key hastransientparentmatch 1
            $_kwc --file kwinrulesrc --group "$uuid" --key skiptaskbar true
            $_kwc --file kwinrulesrc --group "$uuid" --key skiptaskbarrule 3
            $_kwc --file kwinrulesrc --group "$uuid" --key wmclass "clipstudiopaint.exe clipstudiopaint.exe"
            $_kwc --file kwinrulesrc --group "$uuid" --key wmclasscomplete true
            $_kwc --file kwinrulesrc --group "$uuid" --key wmclassmatch 1
        }

        _register_kwin_rule() {
            local uuid="$1" rules count
            rules=$($_krc --file kwinrulesrc --group General --key rules 2>/dev/null || true)
            count=$($_krc --file kwinrulesrc --group General --key count 2>/dev/null || echo 0)
            if [[ "$rules" != *"$uuid"* ]]; then
                local new_rules="${rules:+$rules,}$uuid"
                $_kwc --file kwinrulesrc --group General --key count "$((count + 1))"
                $_kwc --file kwinrulesrc --group General --key rules "$new_rules"
            fi
        }

        _reload_kwin() {
            qdbus org.kde.KWin /KWin reconfigure 2>/dev/null || \
                dbus-send --type=method_call --dest=org.kde.KWin /KWin org.kde.KWin.reconfigure 2>/dev/null || true
        }

        _csp_uuid=""
        _is_old_rule=0
        if grep -q "CSPenguin:" "$_kwinrc" 2>/dev/null; then
            _csp_uuid=$(awk -F'[][]' '/^\[/{grp=$2} /CSPenguin:/{print grp; exit}' "$_kwinrc" 2>/dev/null || true)
            if [[ -n "$_csp_uuid" ]]; then
                _below_val=$($_krc --file kwinrulesrc --group "$_csp_uuid" --key below 2>/dev/null || true)
                [[ "$_below_val" == "true" ]] && _is_old_rule=1
            fi
        fi

        if [[ -n "$_csp_uuid" ]]; then
            if [[ $_is_old_rule -eq 1 ]]; then
                warn "migrating old CSPenguin window rule..."
                _write_kwin_subwindow_rule "$_csp_uuid"
                _reload_kwin
                ok "KDE window rules (migrated)"
            else
                _wmclass=$($_krc --file kwinrulesrc --group "$_csp_uuid" --key wmclass 2>/dev/null || true)
                _wmclasscomplete=$($_krc --file kwinrulesrc --group "$_csp_uuid" --key wmclasscomplete 2>/dev/null || true)
                _above_val=$($_krc --file kwinrulesrc --group "$_csp_uuid" --key above 2>/dev/null || true)

                if [[ "$_wmclass" != "clipstudiopaint.exe clipstudiopaint.exe" ]] || \
                   [[ "$_wmclasscomplete" != "true" ]] || \
                   [[ "$_above_val" != "true" ]]; then
                    _write_kwin_subwindow_rule "$_csp_uuid"
                    _reload_kwin
                    ok "KDE window rules (updated)"
                else
                    ok "KDE window rules (already set)"
                fi
            fi
        else
            _uuid_above="cspenguin-$(uuidgen 2>/dev/null || echo above-rule)"
            _write_kwin_subwindow_rule "$_uuid_above"
            _register_kwin_rule "$_uuid_above"
            _reload_kwin
            ok "KDE window rules"
        fi
    else
        warn "kwriteconfig not found, set window rules manually"
    fi
    # rebuild the KDE menu database so updated .desktop entries + icons show up immediately
    if command -v kbuildsycoca6 >/dev/null 2>&1; then
        kbuildsycoca6 2>/dev/null || true
    elif command -v kbuildsycoca5 >/dev/null 2>&1; then
        kbuildsycoca5 2>/dev/null || true
    fi
fi

update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true
gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor" 2>/dev/null || true

_install_clip_files

fi

# [7/7] finishing up

step "finishing up"

if pgrep -fi huion >/dev/null 2>&1; then
    warn "Huion proprietary driver detected"
    info "this can block pen pressure in CSP under Wine"
    info "try uninstalling the Huion driver if pressure"
    info "doesn't work, your kernel likely supports it"
    gap
fi

info "pre-warming the wineserver at login"
info "reduces startup time by ~5-10s."
gap
if [[ $UPDATE_ONLY -eq 1 ]] && systemctl --user is-enabled csp-wineserver.service &>/dev/null; then
    _prewarm="y"
    info "updating existing wineserver service"
else
    printf "  ${TEAL}│${RESET}   " || true
    read -rp "enable wineserver pre-warm? [Y/n] " _prewarm </dev/tty
fi
if [[ "${_prewarm,,}" != "n" ]]; then
    if [[ $DRY_RUN -eq 1 ]]; then
        ok "wineserver service (dry run)"
    else
        _write_prewarm_service
        if systemctl --user daemon-reload 2>/dev/null && systemctl --user enable --now csp-wineserver.service 2>/dev/null; then
            ok "wineserver service enabled"
        else
            warn "could not enable wineserver service"
        fi
    fi
else
    ok "wineserver pre-warm skipped"
fi

_install_ok=1

_divider=$(printf '━%.0s' $(seq 1 46))
echo ""
echo -e "  ${TEAL}${_divider}${RESET}"
echo ""
echo -e "  ${AMBER}+${RESET} ${AMBER}${BOLD}all done!${RESET}"
echo ""
echo -e "  find ${BOLD}Clip Studio Paint${RESET} in your"
echo -e "  app menu, or launch via terminal:"
echo -e "  ${DIM}$LAUNCH_SCRIPT${RESET}"
echo ""
echo -e "  ${AMBER}tips${RESET}"
echo -e "    ${DIM}pen pressure${RESET}  Preferences > Tablet > mouse mode"
echo -e "    ${DIM}size${RESET}          follows your desktop's scaling; or CSPENGUIN_DPI=144 in ~/.config/cspenguin.conf"
echo -e "    ${DIM}.clip files${RESET}   previews: enable them in your file manager's settings"
echo -e "                   (Dolphin: Configure Dolphin > Interface > Previews"
echo -e "                    > tick \"Clip Studio Paint File\", then restart Dolphin)"
echo -e "                  image viewers show them after the next login"
echo ""
echo -e "  ${DIM}something not working? open an issue at${RESET}"
echo -e "  ${DIM}https://github.com/parka6060/CSPenguin-Installer${RESET}"
echo ""
echo -e "  ${DIM}installer by https://eninabox.art${RESET}"
echo ""
echo -e "  ${TEAL}${_divider}${RESET}"
echo ""
