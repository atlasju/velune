<img src="qml/velune.png" alt="Velune app icon" width="72" align="right">

# Velune

**English** · [简体中文](README.zh-CN.md)

Velune is a desktop media player for Linux, built with Qt Quick and libmpv. It opens local files, URLs and SMB shares you've mounted in your file manager.

![Velune playing a lighthouse clip with the timeline and playback controls visible](docs/screenshots/playback.jpg)

## What you can do

- Queue several files, rearrange them, jump between chapters or export the queue as M3U8. Hover over the timeline for frame previews from a local file or mounted SMB share.
- Set your preferred audio and subtitle languages once. Velune looks for matching sidecar subtitles and lets you switch tracks or adjust subtitle timing during playback.
- Switch between a floating and a bottom playback bar. Open the side panel to adjust speed, crop, audio EQ or subtitle styling.
- Use the Vulkan build for embedded HDR10 on compatible Wayland setups. A software build is available for systems that use the distribution's libmpv.

## Screenshots

| Playlist | Subtitle settings |
| --- | --- |
| ![Playlist with several clips and playback controls](docs/screenshots/playlist.jpg) | ![Simplified Chinese subtitle settings with primary and secondary tracks](docs/screenshots/subtitles.jpg) |

[Welcome screen](docs/screenshots/welcome.png) · [About the screenshots](docs/screenshots/README.md)

## Downloads

[GitHub Releases](https://github.com/atlasju/velune/releases) has packages for Arch Linux, Debian 13 and Fedora 44 on x86-64. The Arch package uses embedded Vulkan. The DEB and RPM use software rendering with the distribution's libmpv. See [installation and packaging](docs/packaging.md) for commands and build recipes.

## Build on Linux

You'll need a C++20 toolchain, CMake 3.22+, Ninja, pkg-config, Qt 6.6+ with the Qt Quick modules and Linguist tools, plus development packages for libmpv, FFmpeg and GIO. This builds the software renderer.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVELUNE_VULKAN=OFF
cmake --build build
ctest --test-dir build --output-on-failure
./build/velune "/path/to/video.mkv"
```

For embedded Vulkan, use `-DVELUNE_VULKAN=ON` and install the dependencies listed in the [build and platform notes](docs/platforms.md#linux-构建与发行). The [Arch PKGBUILD](packaging/arch/PKGBUILD) builds that version. Windows is currently a development target.

## A few shortcuts

| Shortcut | Action |
| --- | --- |
| `Ctrl+O` / `Ctrl+U` | Open files / open a URL |
| `Space` / `F` | Pause or resume / toggle fullscreen |
| `Ctrl+P` | Show the playlist |
| `Ctrl+Shift+S` | Open subtitle settings |

Velune's interface is available in English, 简体中文, 繁體中文, 日本語 and 한국어. See the [Chinese user guide](docs/guide.zh-CN.md) for the full shortcut list and setup details.

## License

[GPL-3.0](LICENSE) · [Third-party notices](NOTICE)
