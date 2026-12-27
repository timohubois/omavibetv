#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
ulimit -c 0
g++ -std=c++20 -fPIC firmware/tests/web/startup.cpp -o "$work/startup" $(pkg-config --cflags --libs Qt6WebEngineWidgets)
# No live desktop, network, browser profile or device. Chromium runs under its own outer namespace.
unshare -Urn env -i PATH=/usr/bin LANG=C.UTF-8 HOME="$work" XDG_RUNTIME_DIR="$work" TMPDIR="$work" \
  DBUS_SYSTEM_BUS_ADDRESS="unix:path=$work/bus" DBUS_SESSION_BUS_ADDRESS="unix:path=$work/bus" \
  QT_QPA_PLATFORM=offscreen QTWEBENGINE_CHROMIUM_FLAGS='--no-sandbox --disable-gpu' "$work/startup"
