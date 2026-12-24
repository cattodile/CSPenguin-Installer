![CSP running on Linux](assets/Screenshot_20260318_041049.png)

# video tutorial 👇

[![Watch the tutorial](https://img.youtube.com/vi/iYhEm32Lr4Y/maxresdefault.jpg)](https://www.youtube.com/watch?v=iYhEm32Lr4Y)

**CSPenguin-Installer** is an install script and patch set for CLIP STUDIO PAINT. It fixes the **asset store, login panels, file thumbnails, and timelapse/animation export** all while being very easy to install.

The current project is **functional**! Thank you for those who reported issues when testing the script. If you have any issues during install please submit a report under the issues tab of the project.

Supports CSP 4.x & 5.x at the moment.

## Requirements

- A **Vulkan-capable GPU**
- A little bit of patience

Everything else (Wine, Winetricks, GStreamer plugins) is detected and installed automatically by the script.

## Install

One-liner via curl:

```bash
curl -fsSL https://raw.githubusercontent.com/parka6060/CSPenguin-Installer/main/install.sh | bash
```

Or clone the repo via:

```bash
git clone https://github.com/parka6060/CSPenguin-Installer.git
cd CSPenguin-Installer
./install.sh
```

The script downloads CSP and WebView2, sets up a Wine prefix, installs dependencies, applies patches, and creates desktop entries. You'll walk through the CSP installer when it pops up and pick a version (5.0.4 or 4.1.0) You can also bring your own installer: `./install.sh SETUP`, where SETUP is a file, a folder or a link.

## Updating

To refresh your existing installation (reapplies config, patches, and fonts without re-downloading Wine or CSP):

```bash
./install.sh --update
```

Or via curl:

```bash
curl -fsSL https://raw.githubusercontent.com/parka6060/CSPenguin-Installer/main/install.sh | bash -s -- --update
```

This requires Wine and CSP to already be installed.

## Updating Wine

To install or repair the supported bundled Wine runtime without reinstalling CSP:

```bash
./install.sh --update-wine
```

_Note: this installs the exact Wine version tested together with its matching patches. It does not automatically select the latest upstream Wine release._

or

```bash
curl -fsSL https://raw.githubusercontent.com/parka6060/CSPenguin-Installer/main/install.sh | bash -s -- --update-wine
```


## Settings

Clip Studio follows your desktop's scaling. Your own settings go into `~/.config/cspenguin.conf`, one per line; updates keep them:

| Line | Effect |
| --- | --- |
| `CSPENGUIN_DPI=144` | fixed size (96 = 100 %), or `off` to leave it alone |
| `CSPENGUIN_HELPER=` | Wine's file dialogs instead of the desktop's |
| `CSPENGUIN_WINDOW_FIX=0` | switches the window fixes off |
| `CSPENGUIN_TABLET_FIX=0` | switches the pen fix off |
| `CSPENGUIN_CLIPBOARD_FIX=0` | switches the clipboard fix off |
| `CSPENGUIN_START_FIX=0` | switches the faster start off |
| `CSPENGUIN_3D_FIX=0` | switches the fixes for 3D layers off |
| `CSPENGUIN_WEB_FIX=0` | switches the fix for black web pages off |
| `CSPENGUIN_VIDEO="h265 cpu"` | codec of the "MP4 H.264 software" and "MKV H.264 software" types: `h264`, `h265` or `av1`, with `cpu` on the processor |
| `CSPENGUIN_MOVIE_FORMATS="h264 av1"` | hardware formats in the save dialog, instead of those the installer found; `none` for none |
| `CSPENGUIN_VIDEO_FIX=0` | exports movies with Wine's encoder as before |
| `CSPENGUIN_VBLANK_FIX=0` | switches off the fix for the thread that kept 40 % of a processor busy |

Earlier versions made a KDE window rule. It is not needed any more and the installer removes it (`./kwin-rules.sh` does only that).

## Exporting movies and timelapses

The save dialog offers these types. Hardware types are listed only if your graphics card can encode them; `./install.sh --update` looks again.

| Type | Encoded by |
| --- | --- |
| MP4 H.264 software, MKV H.264 software | processor |
| MP4 or MKV with H.264, H.265 or AV1 hardware | graphics card |
| AVI 1.0 software (up to 1 GB), AVI 2.0 software (over 1 GB) | uncompressed, animations only |

After a crash, an unfinished MKV file can still be played; an MP4 file may be lost.

## What gets installed

1. Wine (bundled, portable) at `~/.local/share/cspenguin/wine-<VERSION>/`
2. Wine prefix at `~/.wine-csp`
3. Corefonts, vcrun2022, and dotnet48 as runtime dependencies, plus a lightweight CJK font (WenQuanYi Micro Hei) for the asset store and brushes.
4. DXVK + VKD3D
5. WebView2 Runtime (standalone installer)
6. Wine Gecko (the MSHTML/IE engine) installed into the prefix, so any IE-based UI renders instead of showing a blank/grey page
7. dcomp.dll, a DirectComposition shim so WebView2 panels render correctly; it also fixes windows, pen, 3D layers, web pages, file dialogs, clipboard and start
8. mfplat/mfreadwrite/winegstreamer patches for timelapse/video export, and a pinned ffmpeg if the system has none that can encode H.264
9. `.clip` file thumbnails via a native thumbnailer binary (must be enabled in your file manager — on Dolphin/KDE: _Configure Dolphin → Interface → Previews_ → tick "Clip Studio Paint File", then restart Dolphin)
10. `.clip` file association so double-clicking opens CSP, "Clip Studio picture (view only)" for any image viewer, and a plugin for Gwenview and other Qt 6 viewers (needs Qt 6 development files, works after the next login)
11. A small helper (Python 3) for the desktop's own file dialogs, and links from browsers (`clipstudio://`) that open Clip Studio
12. A wineserver pre-warm service so CSP launches a bit faster

> **Note:** `.clip` file thumbnails need to be **enabled in your file manager's preview settings** — on Dolphin/KDE, open _Configure Dolphin → Interface → Previews_ and tick the "Clip Studio Paint File" entry (after running the installer, restart your file manager).

## Running wine/winetricks manually

The bundled Wine is not in your system PATH. To run wine or winetricks against the CSP prefix:

```bash
export PATH="$HOME/.local/share/cspenguin/wine-<VERSION>/bin:$PATH"
export WINEPREFIX="$HOME/.wine-csp"
wine --version
winetricks <package>
```

Find the installed version with `ls ~/.local/share/cspenguin/wine-*/`.

## Known issues

- AVI export is uncompressed and has no transparency.
- Wine updates require an exact matching timelapse patch set; newer upstream Wine releases are not selected automatically.
- The installer can take a while, especially if downloading dotnet files.

## Support

Before opening an issue, please search the existing issues and run debug.sh. Include its output along with your distribution, desktop environment, GPU, and what you were doing when the problem occurred.

I (eninabox) maintain this project on a best-effort basis. I'm not actively developing new features or able to investigate every system specific problem, but I'll still help when the answer is clear, review contributions, and update the supported Wine ver when it brings significant improvements to CSP.

There are also some lovely people who have contributed to answering questions and may be able to help when I can't. Pull requests, community-tested fixes, and people helping each other in the issues are always very welcome!

## Uninstall

```bash
curl -fsSL https://raw.githubusercontent.com/parka6060/CSPenguin-Installer/main/uninstall.sh | bash
```

Or if you cloned the repo:

```bash
./uninstall.sh
```

---

Brought to you by <https://eninabox.art/>

Maybe I'll go use krita instead...
