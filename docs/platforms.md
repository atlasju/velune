# Velune 0.8.2 跨平台架构

Linux 和 Windows 使用同一份 C++20 播放逻辑、QML 控件、翻译及资源。CMake 按目标系统选择 `src/platform/linux` 或 `src/platform/windows`。Linux 继续发布 Arch 包。Windows 当前目标是验证编译和接口，暂未提供安装程序。

| 接口 | Linux | Windows |
|---|---|---|
| [Desktop](../src/platform/Desktop.h) | 桌面入口、Wayland 内嵌 HDR10、X11 Vulkan、桌面防锁屏 | 系统窗口、D3D11 原生输出配置、可选 Vulkan |
| [MediaIO](../src/platform/MediaIO.h) | GIO、GVfs、KIO-FUSE 路径及可取消的流读取 | UNC、盘符、UTF-8 文件名、QFile 流、尝试取消阻塞 I/O |
| [NativeDisplay](../src/platform/NativeDisplay.h) | 提供 Qt 管理的 X11 或 Wayland 连接 | 无额外显示连接 |
| [Preferences](../src/Preferences.h) | 沿用 Velune/velune.conf | 使用 Velune/velune.ini，供 C++ 和 QML 共同读写 |

## Linux 构建与发行

默认的 `VELUNE_VULKAN=AUTO` 由 CMake 检查已安装的开发包。指定 `ON` 时需要满足完整依赖。指定 `OFF` 可用 Qt 6.6+、libmpv 客户端 API 2.x、FFmpeg 5+ 和 GIO 构建软件渲染版本，适合缺少新版 Vulkan SDK 的发行版。请为每个目标发行版独立构建。不同版本的 Qt 私有接口、FFmpeg 和 libplacebo 有各自的二进制兼容性要求。升级这些库后应重新构建安装包。

- Arch 的依赖及打包步骤见 [PKGBUILD](../packaging/arch/PKGBUILD)。构建 Arch 包会强制启用 Vulkan。
- Debian、Ubuntu 的基础开发包包括 `qt6-base-dev qt6-declarative-dev qt6-tools-dev-tools libglib2.0-dev libmpv-dev libavformat-dev libavcodec-dev libavutil-dev libswscale-dev`。按具体版本另外安装 Qt Quick Controls、Dialogs、Effects、Layouts、Window、QtCore 等 QML 运行模块。
- Fedora 系发行版使用相应的 `-devel` 包。按 Qt 主次版本匹配私有开发包，并确保 FFmpeg 的编解码器满足影片需要。各发行版可使用同一份源码和 CMake 命令。
- 完整构建的版本要求见[构建说明](guide.zh-CN.md#linux-构建)。Wayland 原生协议支持需要 wayland-client、wayland-scanner 和 wayland-protocols。按目标桌面安装 PipeWire、PulseAudio 或 ALSA 开发文件，硬解按需安装 libva、libdrm 和 ffnvcodec 头文件。检查构建输出里的 mpv 功能列表。
- Linux 的应用与专用播放库不直接链接 GL、EGL 或 Qt OpenGL。系统 Qt Quick 和其他共享库仍可能自带 OpenGL 依赖，不能据此卸载系统组件。

## 视频渲染

[VideoItem](../src/playback/VideoItem.cpp) 管理会话和轨道。Linux 的 [VulkanVideoItem](../src/renderer/VulkanVideoItem.cpp) 通过设备 UUID 让 Qt 和 gpu-next 选择同一块显卡。预检未找到可用的 Vulkan 设备时，切换到 [SoftwareVideoItem](../src/renderer/SoftwareVideoItem.cpp)。Windows 暂时保留原有实现。

1. [专用输出接口](../third_party/mpv/context_velune.c) 基于随附的 mpv 源码构建，关闭 OpenGL 和 EGL。gpu-next 在独立视频输出线程中使用 libplacebo 将图像、字幕和滤镜渲染到应用提供的 Vulkan 纹理。Qt 的原生显示连接用于 VA-API 互操作。
2. [VulkanMailbox](../src/renderer/VulkanMailbox.cpp) 通过外部内存、二值信号量和队列所有权转换交接三张循环使用的图像。Qt 只采样最新完成的帧。生产者销毁后仍可显示最后一帧。缺少 FD 共享时使用内存中转，可设置 `VELUNE_VULKAN_STAGING=1` 验证该路径。
3. [HdrSwapchain](../src/renderer/HdrSwapchain.cpp) 在窗口创建前检测 Wayland 和驱动提供的格式。以 Qt 实际选中的交换链确定输出。HDR10 使用 10 位 BT.2020/PQ 图像，界面单独从 sRGB 转换到 203 尼特参考白。玻璃背景先转换到 SDR，再参与模糊及混合。运行中更换显示器或开启 HDR 需要重启。
4. [HdrOutput](../src/playback/HdrOutput.cpp) 保留独立原生输出。主窗口的 HDR 路径无需打开该窗口。

[PlaybackInhibitor](../src/platform/linux/PlaybackInhibitor.cpp) 使用独立 D-Bus 连接申请桌面空闲抑制，按服务所有者归还请求。具备匹配 Qt 私有头文件及协议定义时，[WaylandIdle](../src/platform/linux/WaylandIdle.cpp) 也会为当前可见的 Wayland 表面创建临时抑制对象。两者都遵循实际播放和暂停状态。桌面服务或合成器保留是否批准请求的决定权。

## Windows 开发构建

在 MSYS2 UCRT64 终端安装开发依赖，在项目根目录运行以下命令。

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,pkgconf,qt6-base,qt6-declarative,qt6-svg,qt6-tools,qt6-translations,ffmpeg,mpv}
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win
ctest --test-dir build-win --output-on-failure
./build-win/velune.exe
```

以上为预期真机构建步骤。交叉编译用的 Qt 工具和目标库需保持版本一致。单独复制 EXE 会缺少运行库、平台插件及 QML 模块。后续应在 Windows 验证 DLL 部署、显示缩放、双显卡、WASAPI 和真实 HDR 输出。

SMB 优先沿用系统登录。可传入 UNC 路径或标准 SMB URL，URL 中的井号使用 `%23`。Windows 解析器拒绝包含凭据、非标准端口、路径穿越或编码分隔符的地址。缩略图在后台按限额读取，取消网络文件调用是否立即生效取决于文件系统驱动。

## 回归测试

- `idle-inhibit` 在隔离 D-Bus 中测试真实全屏视频的播放、暂停、继续、停止、释放及服务重启。
- 完整构建可在有显示服务器和 GPU 的测试机开启 `-DVELUNE_GPU_TESTS=ON`。在提供 HDR10 的 Wayland 显示上运行 `VELUNE_TEST_VULKAN=1 VELUNE_TEST_HDR10=1 ./build/velune-playback-smoke hdrAndControls`，验证交换链和 PQ、HLG 片源的实际目标传递函数。

- `platform-smoke` 不需要显示服务器，检查配置文件、Unicode 路径、UNC 转换、流定位以及超时取消。
- `playback-smoke` 检查窗口、画面、播放列表、音轨、字幕和预览。Linux 可用 Xvfb。设置 `VELUNE_TEST_SMB_URL` 可额外检查已挂载共享的缩略图，避免把私人地址或凭据写进仓库。
- 在支持共享的真实图形会话运行 `VELUNE_TEST_VULKAN=1 ./build/velune-playback-smoke`，检查内嵌渲染、取色、定位、全屏和实际后端标识。该测试要求启用 Vulkan 成功。
- `kde-drop` 使用独立 D-Bus 会话和模拟 KIO-FUSE 服务，覆盖标准及 KDE 专用拖放数据、外挂、预览、追加列表和服务不可用的场景。需要 `dbus-run-session`。
- 具备 Vulkan 支持的图形会话可运行 `VELUNE_NATIVE_VULKAN=1 VELUNE_TEST_NATIVE_OUTPUT=1 ./build/velune-playback-smoke hdrAndControls`。检查 PQ 和 HLG 片源能打开原生窗口并恢复内嵌播放。虚拟 SDR 屏幕上的测试无法验证真实 HDR 亮度和色彩。
