#!/usr/bin/env bash
# Clip Studio's windows stay together without a window rule now (patches/dcomp/csp_windows.cpp). The rule of earlier
# versions kept its dialogs above all other programs as well; this removes it.
exec python3 "$(dirname "$0")/patches/desktop/csp-desktop" forget-window-rule
