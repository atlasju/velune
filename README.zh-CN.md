<img src="qml/velune.png" alt="Velune 应用图标" width="72" align="right">

# Velune

[English](README.md) · **简体中文**

Velune 是一个用 Qt Quick 和 libmpv 写的 Linux 桌面播放器。可以打开本地文件、网址，或者文件管理器里已经挂载的 SMB 共享。常用的倍速、音轨和字幕设置都在播放窗口里，看片时随手就能调。

![Velune 播放灯塔演示短片，底部显示进度条和播放控件](docs/screenshots/playback.jpg)

## 日常看片用得上的功能

- **播放列表和章节**。一次打开多部视频，拖动调整顺序，或者把队列导出成 M3U8。本地和已挂载的 SMB 视频支持进度条悬停预览。
- **音轨和字幕**。分别记住首选语言，自动查找同目录外挂字幕。需要时可以切换主副字幕、调延时或自定义字体和描边。
- **窗口内快速设置**。悬浮和底部播放栏可切换。倍速、裁剪、音频均衡器和字幕样式都在侧栏。
- **Linux 渲染**。完整构建可在支持的 Wayland 环境中通过内嵌 Vulkan 输出 HDR10。也可以用发行版提供的 libmpv 构建软件渲染版。

## 界面截图

| 播放列表 | 简体中文字幕设置 |
| --- | --- |
| ![播放列表里有三段演示视频](docs/screenshots/playlist.jpg) | ![简体中文字幕设置，显示主副字幕选项](docs/screenshots/subtitles.jpg) |

[欢迎页](docs/screenshots/welcome.png) · [截图说明](docs/screenshots/README.md)

## 下载

[GitHub Releases](https://github.com/atlasju/velune/releases) 提供 Arch Linux、Debian 13 和 Fedora 44 的 x86-64 安装包。Arch 包使用内嵌 Vulkan，DEB 和 RPM 使用系统 libmpv 进行软件渲染。[安装命令和打包说明](docs/packaging.md)

## 在 Linux 上构建

软件渲染版需要 C++20 工具链、CMake 3.22+、Ninja、pkg-config、Qt 6.6+（含 Qt Quick 模块和 Linguist 工具），以及 libmpv、FFmpeg、GIO 的开发包。

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVELUNE_VULKAN=OFF
cmake --build build
ctest --test-dir build --output-on-failure
./build/velune "/path/to/video.mkv"
```

完整依赖见[平台与构建说明](docs/platforms.md#linux-构建与发行)。Arch Linux 可参考 [PKGBUILD](packaging/arch/PKGBUILD) 构建 Vulkan 版。Windows 正在做移植验证。

## 常用快捷键

| 按键 | 操作 |
| --- | --- |
| `Ctrl+O` / `Ctrl+U` | 打开文件 / 打开网址 |
| `空格` / `F` | 暂停或继续 / 切换全屏 |
| `Ctrl+P` | 打开播放列表 |
| `Ctrl+Shift+S` | 打开字幕设置 |

界面支持简体中文、繁體中文、English、日本語和 한국어。更多快捷键、SMB 设置、字幕匹配和渲染选项见[使用与构建手册](docs/guide.zh-CN.md)。

## 许可

[GPL-3.0](LICENSE) · [第三方声明](NOTICE)
