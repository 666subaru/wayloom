#!/usr/bin/env bash
set -euo pipefail

# Build a portable x86_64 AppImage for Wayloom using linuxdeploy + linuxdeploy-plugin-qt.
# Expected environment:
#   QT_ROOT_DIR (optional): path to Qt6 root (e.g. /opt/Qt/6.8.3/gcc_64)
#   VERSION     (optional): release version string (default: 0.4.1)

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION="${VERSION:-0.4.1}"
BUILD_DIR="${BUILD_DIR:-$PROJECT_DIR/build-appimage}"
APPDIR="${APPDIR:-$PROJECT_DIR/AppDir}"
TOOLS_DIR="${TOOLS_DIR:-$PROJECT_DIR/.appimage-tools}"

mkdir -p "$TOOLS_DIR"
rm -rf "$APPDIR"

if [[ -n "${QT_ROOT_DIR:-}" ]]; then
  export PATH="$QT_ROOT_DIR/bin:$PATH"
  export CMAKE_PREFIX_PATH="$QT_ROOT_DIR:/usr/local:${CMAKE_PREFIX_PATH:-}"
  export LD_LIBRARY_PATH="$QT_ROOT_DIR/lib:/usr/local/lib:/usr/local/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"
  export QMAKE="$QT_ROOT_DIR/bin/qmake"
else
  export QMAKE="${QMAKE:-$(command -v qmake6 || command -v qmake)}"
  QT_ROOT_DIR="$("$QMAKE" -query QT_INSTALL_PREFIX)"
  export CMAKE_PREFIX_PATH="$QT_ROOT_DIR:/usr/local:${CMAKE_PREFIX_PATH:-}"
  export LD_LIBRARY_PATH="$QT_ROOT_DIR/lib:/usr/local/lib:/usr/local/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"
fi

QT_LIBEXEC="$("$QMAKE" -query QT_INSTALL_LIBEXECS)"
QT_DATA="$("$QMAKE" -query QT_INSTALL_DATA)"
QT_TRANSLATIONS="$("$QMAKE" -query QT_INSTALL_TRANSLATIONS)"
QT_PLUGINS="$("$QMAKE" -query QT_INSTALL_PLUGINS)"

echo "==> Configuring & building Wayloom $VERSION (Qt: $QT_ROOT_DIR)"
cmake -S "$PROJECT_DIR" -B "$BUILD_DIR" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$BUILD_DIR" -j"$(nproc)"
DESTDIR="$APPDIR" cmake --install "$BUILD_DIR"

# Download pinned linuxdeploy & Qt plugin releases and verify SHA256 checksums
LINUXDEPLOY_VERSION="1-alpha-20251107-1"
LINUXDEPLOY_SHA256="c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d"
LINUXDEPLOY_QT_VERSION="1-alpha-20250213-1"
LINUXDEPLOY_QT_SHA256="15106be885c1c48a021198e7e1e9a48ce9d02a86dd0a1848f00bdbf3c1c92724"

LINUXDEPLOY="$TOOLS_DIR/linuxdeploy-x86_64.AppImage"
LINUXDEPLOY_QT="$TOOLS_DIR/linuxdeploy-plugin-qt-x86_64.AppImage"

fetch_and_verify() {
  local dest="$1"
  local url="$2"
  local expected_sha="$3"
  if [[ -f "$dest" ]]; then
    if ! printf '%s  %s\n' "$expected_sha" "$dest" | sha256sum -c - >/dev/null 2>&1; then
      echo "WARNING: Cached $dest failed SHA256 verification; re-downloading..." >&2
      rm -f "$dest"
    fi
  fi
  if [[ ! -f "$dest" ]]; then
    local tmp="${dest}.tmp"
    curl -fsSL -o "$tmp" "$url"
    printf '%s  %s\n' "$expected_sha" "$tmp" | sha256sum -c -
    mv "$tmp" "$dest"
  fi
  chmod +x "$dest"
}

fetch_and_verify "$LINUXDEPLOY" \
  "https://github.com/linuxdeploy/linuxdeploy/releases/download/${LINUXDEPLOY_VERSION}/linuxdeploy-x86_64.AppImage" \
  "$LINUXDEPLOY_SHA256"

fetch_and_verify "$LINUXDEPLOY_QT" \
  "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/${LINUXDEPLOY_QT_VERSION}/linuxdeploy-plugin-qt-x86_64.AppImage" \
  "$LINUXDEPLOY_QT_SHA256"

# Bundle Qt6 WebEngine runtime files (linuxdeploy-plugin-qt does not always copy these)
echo "==> Bundling QtWebEngine runtime & LayerShellQt plugins"
mkdir -p "$APPDIR/usr/libexec" "$APPDIR/usr/resources" "$APPDIR/usr/translations/qtwebengine_locales"
if [[ -x "$QT_LIBEXEC/QtWebEngineProcess" ]]; then
  cp -a "$QT_LIBEXEC/QtWebEngineProcess" "$APPDIR/usr/libexec/"
fi
if [[ -d "$QT_DATA/resources" ]]; then
  cp -a "$QT_DATA/resources/." "$APPDIR/usr/resources/"
fi
if [[ -d "$QT_TRANSLATIONS/qtwebengine_locales" ]]; then
  cp -a "$QT_TRANSLATIONS/qtwebengine_locales/." "$APPDIR/usr/translations/qtwebengine_locales/"
fi

# Bundle Wayland shell-integration plugin from LayerShellQt + Qt Wayland/TLS plugins
mkdir -p "$APPDIR/usr/plugins/wayland-shell-integration" \
         "$APPDIR/usr/plugins/wayland-graphics-integration-client" \
         "$APPDIR/usr/plugins/platforms" \
         "$APPDIR/usr/plugins/tls"

for search_dir in \
  "/usr/local/lib/x86_64-linux-gnu/plugins" \
  "/usr/local/lib/x86_64-linux-gnu/qt6/plugins" \
  "/usr/local/lib/plugins" \
  "/usr/local/lib/qt6/plugins" \
  "/usr/local/lib64/plugins" \
  "/usr/local/plugins" \
  "$QT_PLUGINS"; do
  if [[ -d "$search_dir/wayland-shell-integration" ]]; then
    cp -a "$search_dir/wayland-shell-integration/." "$APPDIR/usr/plugins/wayland-shell-integration/"
  fi
  if [[ -d "$search_dir/wayland-graphics-integration-client" ]]; then
    cp -a "$search_dir/wayland-graphics-integration-client/." "$APPDIR/usr/plugins/wayland-graphics-integration-client/"
  fi
  if [[ -d "$search_dir/tls" ]]; then
    cp -a "$search_dir/tls/." "$APPDIR/usr/plugins/tls/"
  fi
done

if [[ ! -f "$APPDIR/usr/plugins/wayland-shell-integration/liblayer-shell.so" ]]; then
  echo "WARNING: liblayer-shell.so not found in standard plugin dirs; searching /usr/local..."
  found_ls="$(find /usr/local -name 'liblayer-shell.so' 2>/dev/null | head -n1 || true)"
  if [[ -n "$found_ls" ]]; then
    cp -a "$found_ls" "$APPDIR/usr/plugins/wayland-shell-integration/"
  else
    echo "ERROR: liblayer-shell.so missing — LayerShellQt background placement will not work!" >&2
    exit 1
  fi
fi

# Bundle minimal GStreamer + PipeWire client plugins so pipewiresrc works across all distros
# without ABI mismatches against host GLib/GStreamer/PipeWire libraries.
echo "==> Bundling GStreamer (pipewiresrc/videoconvert/appsink) & PipeWire client modules"
mkdir -p "$APPDIR/usr/lib/gstreamer-1.0" \
         "$APPDIR/usr/libexec/gstreamer-1.0" \
         "$APPDIR/usr/lib/pipewire-0.3" \
         "$APPDIR/usr/lib/spa-0.2" \
         "$APPDIR/usr/share/pipewire"

for gst_dir in /usr/lib/x86_64-linux-gnu/gstreamer-1.0 /usr/lib/gstreamer-1.0 /usr/lib64/gstreamer-1.0; do
  if [[ -d "$gst_dir" ]]; then
    for plug in libgstpipewire.so libgstapp.so libgstvideoconvertscale.so libgstcoreelements.so; do
      if [[ -f "$gst_dir/$plug" ]]; then
        cp -a "$gst_dir/$plug" "$APPDIR/usr/lib/gstreamer-1.0/"
      fi
    done
  fi
done

for scanner in \
  /usr/lib/x86_64-linux-gnu/gstreamer1.0/gstreamer-1.0/gst-plugin-scanner \
  /usr/libexec/gstreamer-1.0/gst-plugin-scanner \
  /usr/lib/gstreamer-1.0/gst-plugin-scanner; do
  if [[ -x "$scanner" ]]; then
    cp -a "$scanner" "$APPDIR/usr/libexec/gstreamer-1.0/"
    break
  fi
done

for pw_dir in /usr/lib/x86_64-linux-gnu/pipewire-0.3 /usr/lib/pipewire-0.3 /usr/lib64/pipewire-0.3; do
  if [[ -d "$pw_dir" ]]; then
    for mod in \
      libpipewire-module-protocol-native.so \
      libpipewire-module-client-node.so \
      libpipewire-module-client-device.so \
      libpipewire-module-adapter.so \
      libpipewire-module-metadata.so \
      libpipewire-module-session-manager.so \
      libpipewire-module-rt.so; do
      if [[ -f "$pw_dir/$mod" ]]; then
        cp -a "$pw_dir/$mod" "$APPDIR/usr/lib/pipewire-0.3/"
      fi
    done
    break
  fi
done

for spa_dir in /usr/lib/x86_64-linux-gnu/spa-0.2 /usr/lib/spa-0.2 /usr/lib64/spa-0.2; do
  if [[ -d "$spa_dir" ]]; then
    for sub in support dbus; do
      if [[ -d "$spa_dir/$sub" ]]; then
        cp -a "$spa_dir/$sub" "$APPDIR/usr/lib/spa-0.2/"
      fi
    done
    break
  fi
done

if [[ -f /usr/share/pipewire/client.conf ]]; then
  cp -a /usr/share/pipewire/client.conf "$APPDIR/usr/share/pipewire/"
fi

# Ensure Qt finds plugins, resources, libexec cleanly inside the mounted AppDir
cat > "$APPDIR/usr/bin/qt.conf" <<'EOF'
[Paths]
Prefix = ..
Plugins = plugins
Imports = qml
Qml2Imports = qml
Translations = translations
Data = .
LibraryExecutables = libexec
EOF

# Custom AppRun written outside $APPDIR so linuxdeploy --custom-apprun copies it cleanly.
# Saves original host env vars into WAYLOOM_ORIG_* so host children (gamescope, umu-run,
# pw-dump, xdg-open, linux-wallpaperengine) restore a clean host environment via HostEnv.h.
APPRUN_SRC="$TOOLS_DIR/AppRun"
cat > "$APPRUN_SRC" <<'EOF'
#!/usr/bin/env bash
set -e
HERE="$(dirname "$(readlink -f "$0")")"

export WAYLOOM_ORIG_LD_LIBRARY_PATH="${LD_LIBRARY_PATH:-}"
export WAYLOOM_ORIG_QT_PLUGIN_PATH="${QT_PLUGIN_PATH:-}"
export WAYLOOM_ORIG_QT_QPA_PLATFORM_PLUGIN_PATH="${QT_QPA_PLATFORM_PLUGIN_PATH:-}"
export WAYLOOM_ORIG_QML2_IMPORT_PATH="${QML2_IMPORT_PATH:-}"
export WAYLOOM_ORIG_GST_PLUGIN_SYSTEM_PATH_1_0="${GST_PLUGIN_SYSTEM_PATH_1_0:-}"
export WAYLOOM_ORIG_GST_PLUGIN_SCANNER="${GST_PLUGIN_SCANNER:-}"
export WAYLOOM_ORIG_GST_REGISTRY_1_0="${GST_REGISTRY_1_0:-}"
export WAYLOOM_ORIG_SPA_PLUGIN_DIR="${SPA_PLUGIN_DIR:-}"
export WAYLOOM_ORIG_PIPEWIRE_MODULE_DIR="${PIPEWIRE_MODULE_DIR:-}"
export WAYLOOM_ORIG_PIPEWIRE_CONFIG_DIR="${PIPEWIRE_CONFIG_DIR:-}"

export APPDIR="$HERE"
export PATH="$HERE/usr/bin${PATH:+:$PATH}"
export LD_LIBRARY_PATH="$HERE/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$HERE/usr/plugins"
export QTWEBENGINEPROCESS_PATH="$HERE/usr/libexec/QtWebEngineProcess"
export QTWEBENGINE_RESOURCES_PATH="$HERE/usr/resources"
export QTWEBENGINE_LOCALES_PATH="$HERE/usr/translations/qtwebengine_locales"

CACHE_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/wayloom"
mkdir -p "$CACHE_DIR" 2>/dev/null || true
chmod 700 "$CACHE_DIR" 2>/dev/null || true

if [[ -d "$HERE/usr/lib/gstreamer-1.0" ]]; then
  export GST_PLUGIN_SYSTEM_PATH_1_0="$HERE/usr/lib/gstreamer-1.0"
  export GST_REGISTRY_1_0="$CACHE_DIR/gst-registry-appimage.bin"
fi
if [[ -x "$HERE/usr/libexec/gstreamer-1.0/gst-plugin-scanner" ]]; then
  export GST_PLUGIN_SCANNER="$HERE/usr/libexec/gstreamer-1.0/gst-plugin-scanner"
fi
if [[ -d "$HERE/usr/lib/spa-0.2" ]]; then
  export SPA_PLUGIN_DIR="$HERE/usr/lib/spa-0.2"
fi
if [[ -d "$HERE/usr/lib/pipewire-0.3" ]]; then
  export PIPEWIRE_MODULE_DIR="$HERE/usr/lib/pipewire-0.3"
fi
if [[ -f "$HERE/usr/share/pipewire/client.conf" ]]; then
  export PIPEWIRE_CONFIG_DIR="$HERE/usr/share/pipewire"
fi

exec "$HERE/usr/bin/wayloom" "$@"
EOF
chmod +x "$APPRUN_SRC"

# Dynamically pick available Qt platform plugins so Qt version differences never fail deployment
EXTRA_PLAT=""
for p in libqwayland-generic.so libqwayland-egl.so libqwayland.so libqxcb.so libqoffscreen.so; do
  if [[ -f "$QT_PLUGINS/platforms/$p" ]]; then
    EXTRA_PLAT="${EXTRA_PLAT:+$EXTRA_PLAT;}$p"
  fi
done
echo "==> Bundling Qt platform plugins: $EXTRA_PLAT"

export EXTRA_PLATFORM_PLUGINS="$EXTRA_PLAT"
export APPIMAGE_EXTRACT_AND_RUN=1
export OUTPUT="$PROJECT_DIR/Wayloom-${VERSION}-x86_64.AppImage"

echo "==> Running linuxdeploy to bundle libraries and create AppImage"
DEPLOY_ARGS=(
  --appdir "$APPDIR"
  --executable "$APPDIR/usr/bin/wayloom"
  --desktop-file "$PROJECT_DIR/packaging/wayloom.desktop"
  --icon-file "$PROJECT_DIR/resources/wayloom-icon.png"
  --icon-filename wayloom
  --custom-apprun "$APPRUN_SRC"
  --plugin qt
  --output appimage
)
for dep_target in \
  "$APPDIR/usr/libexec/QtWebEngineProcess" \
  "$APPDIR/usr/plugins/wayland-shell-integration" \
  "$APPDIR/usr/plugins/wayland-graphics-integration-client" \
  "$APPDIR/usr/plugins/tls" \
  "$APPDIR/usr/lib/gstreamer-1.0" \
  "$APPDIR/usr/lib/pipewire-0.3" \
  "$APPDIR/usr/lib/spa-0.2/support" \
  "$APPDIR/usr/lib/spa-0.2/dbus" \
  "$APPDIR/usr/libexec/gstreamer-1.0/gst-plugin-scanner"; do
  if [[ -e "$dep_target" ]]; then
    DEPLOY_ARGS+=(--deploy-deps-only "$dep_target")
  fi
done

"$LINUXDEPLOY" "${DEPLOY_ARGS[@]}"

echo "==> Built: $OUTPUT"
ls -lh "$OUTPUT"
