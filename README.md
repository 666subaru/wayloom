<p align="center">
  <img src="resources/wayloom-icon.png" width="128" height="128" alt="Wayloom Mascot Icon" />
</p>

<h1 align="center">Wayloom — Wayland Live Wallpaper Player for Linux</h1>

<p align="center">
  <b>Open-source, GPU-accelerated Hybrid Live Wallpaper Player for Linux Wayland</b><br/>
  Native <code>libmpv</code> + <code>Qt6 Chromium</code> + <b>Proton / Gamescope / PipeWire Bridge</b> for ~99% Steam Workshop compatibility
</p>

<p align="center">
  <img src="docs/screenshot.png" alt="Wayloom Main Window" width="960" />
</p>

## Disclaimer & Legal Notice

**Wayloom is an independent, unofficial open-source project and is not affiliated with, endorsed by, or sponsored by Wallpaper Engine or Kristjan Skutta.**

- Wayloom does **not** include, redistribute, crack, or bypass any copyrighted binaries, Steam DRM, or Workshop content.
- Running **Scene** / **Application** wallpapers via the Proton Bridge and subscribing to Steam Workshop items require a **legitimate Steam copy of Wallpaper Engine** purchased and installed on your own system.
- Workshop subscriptions are handled strictly through the official Steam client (`steam://`).

## Why Wayloom?

Traditional Linux Wallpaper Engine plugins try to re-implement Wallpaper Engine's proprietary Scene, HLSL shader, Puppet Warp, and SceneScript engine from scratch — causing complex **Scene** and **Application** wallpapers to break or render black screens.

**Wayloom uses a GPU-accelerated Hybrid Architecture** on top of `zwlr_layer_shell_v1` (`LayerShellQt`), working natively on **KDE Plasma 6, Hyprland, Sway, Niri, Wayfire**, and any `wlr-layer-shell` Wayland compositor:

| Wallpaper Type | Engine | Highlights |
|---|---|---|
| **Video** (`.mp4`, `.webm`, `.mkv`) | **Native `libmpv` OpenGL GPU** | VAAPI/NVDEC/Vulkan hardware decoding, playback speed, horizontal flip, <2% CPU |
| **Web** (HTML5/WebGL/Canvas) | **Native `Qt6WebEngine` GPU** | Hardware WebGL, sandboxed to wallpaper directory, live `wallpaperPropertyListener` & audio listener JS API |
| **Scene** (`.pkg` / `scene.json`) | **Proton + Headless Gamescope + PipeWire GPU Bridge** *(or `linux-wallpaperengine`)* | Runs your legitimate Steam `wallpaper64.exe` headlessly with DXVK/Vulkan and streams frames over PipeWire straight to an OpenGL texture on `LayerBackground` |
| **Application** (`.exe`) | **Proton + PipeWire GPU Bridge** | Full Windows `.exe` wallpaper support with zero floating taskbar windows |

## Key Features (v0.3)

- **True GPU Rendering Pipeline:** OpenGL shader texture rendering for PipeWire frames, hardware-decoded `libmpv`, GPU-rasterized Chromium WebGL, and discrete GPU selection (`--prefer-vk-device`).
- **Auto Hardware Tuning (`Performans & GPU`):** Detects your GPUs, monitor refresh rate, and laptop battery status; one-click **Auto-Configure** + battery power actions (Pause / 30 FPS / Keep running) + Linux autostart (`.desktop`).
- **100% Native 60 FPS Steam Workshop Gallery (`Atölye`):** Browse 2.7M+ Steam Workshop wallpapers directly inside Wayloom with search, sort, type, all 24 official categories, age rating, and resolution filters — with zero browser overhead. Subscribing opens the official Steam client and `QFileSystemWatcher` auto-imports downloaded items.
- **Playlists (`Oynatma Listesi`):** Bottom thumbnail strip with interval timer, shuffle mode, save/load named playlists, and tray next-wallpaper shortcut.
- **Live Customizable Wallpaper Options:** Parses `general.properties` from each wallpaper's `project.json` in exact Wallpaper Engine `order`, supporting integer & fractional sliders, text lists, dividers, conditional visibility, checkboxes, color pickers, dropdowns, and live in-container `-control applyProperties` updates (including volume & playback speed).
- **Age Rating & Category Filtering:** Safe defaults (`G - Everyone` & `PG-13` enabled, `R - 18+` opt-in), type/source filters, dynamic tag counts with quick **All / Clear** controls, sorting, and Favorites.
- **20 Languages Built-in:** Auto system language detection plus Türkçe, English, Deutsch, Français, Español, Português, Русский, 日本語, 한국어, 简体中文, 繁體中文, Italiano, Polski, Українська, Nederlands, العربية, Čeština, Svenska, Tiếng Việt, and ไทย.

## Security & Privacy

- **Web Wallpaper Sandbox:** Off-the-record Chromium profile with `LocalContentCanAccessRemoteUrls` disabled and a strict `QWebEngineUrlRequestInterceptor` confining `file://` access strictly to the active wallpaper's own canonical directory.
- **Path Traversal Protection:** `project.json` `file` and `preview` paths are canonicalized and confined inside each wallpaper directory.
- **Strict Injection Hygiene:** Environment-variable process launches (no shell interpolation), sanitized `RAW~(...)~END` IPC, HTML whitelist for property text labels, HTTPS + Steam CDN allowlist for Workshop previews, user-only IPC socket permissions, and `0700` isolated cache/compatdata directories.

## Download (AppImage — Recommended)

Pre-built portable x86_64 AppImages are published on [**GitHub Releases**](https://github.com/666subaru/wayloom/releases/latest):

```bash
chmod +x Wayloom-*-x86_64.AppImage
./Wayloom-*-x86_64.AppImage
```

> For Steam Workshop **Scene / Application** wallpapers, make sure `gamescope`, `umu-launcher` (or Steam Proton), and PipeWire GStreamer plugin (`gst-plugin-pipewire` / `gstreamer1.0-pipewire`) are installed on your system.

## Build from Source

### Arch Linux / CachyOS
```bash
sudo pacman -S cmake ninja qt6-base qt6-wayland qt6-webengine layer-shell-qt mpv \
  gstreamer gst-plugins-base pipewire libx11 libxext libxcomposite libxfixes gamescope umu-launcher
```

### Compile, Install Desktop Launcher & Run
```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./scripts/install-desktop.sh   # Optional: installs app menu & Desktop shortcut + icon
./build/wayloom
```

### CLI Options
```bash
./build/wayloom --scan                 # Print Steam Workshop, Proton, GPU & Gamescope diagnostics
./build/wayloom --restore --minimized  # Autostart silently in system tray
./build/wayloom --test-bridge          # Run automated headless Proton+PipeWire frame capture test
```

## License

GPL-3.0-or-later — see [LICENSE](LICENSE).
