#!/usr/bin/env bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN_PATH="$PROJECT_DIR/build/wayloom"
ICON_SRC="$PROJECT_DIR/resources/wayloom-icon.png"

if [[ ! -x "$BIN_PATH" ]]; then
  echo "Error: $BIN_PATH not found or not executable. Build first with cmake --build build."
  exit 1
fi

ICON_DIR="$HOME/.local/share/icons/hicolor/256x256/apps"
APP_DIR="$HOME/.local/share/applications"
DESKTOP_DIR="$(xdg-user-dir DESKTOP 2>/dev/null || echo "$HOME/Desktop")"
[[ -d "$DESKTOP_DIR" ]] || DESKTOP_DIR="$HOME/Masaüstü"
[[ -d "$DESKTOP_DIR" ]] || DESKTOP_DIR="$HOME/Desktop"

mkdir -p "$ICON_DIR" "$APP_DIR" "$DESKTOP_DIR"
cp -f "$ICON_SRC" "$ICON_DIR/wayloom.png"

DESKTOP_CONTENT="[Desktop Entry]
Version=1.0
Type=Application
Name=Wayloom
GenericName=Wayland Live Wallpaper Player
Comment=Hybrid GPU-accelerated Live Wallpaper Player for Linux Wayland
Exec=\"$BIN_PATH\"
Path=$PROJECT_DIR
Icon=$ICON_DIR/wayloom.png
Terminal=false
Categories=Utility;Qt;
StartupWMClass=Wayloom
"

printf '%s' "$DESKTOP_CONTENT" > "$APP_DIR/wayloom.desktop"
printf '%s' "$DESKTOP_CONTENT" > "$DESKTOP_DIR/wayloom.desktop"
chmod +x "$APP_DIR/wayloom.desktop" "$DESKTOP_DIR/wayloom.desktop"

if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database "$APP_DIR" 2>/dev/null || true
fi

echo "Installed app launcher : $APP_DIR/wayloom.desktop"
echo "Installed desktop icon : $DESKTOP_DIR/wayloom.desktop"
echo "Installed icon file    : $ICON_DIR/wayloom.png"
