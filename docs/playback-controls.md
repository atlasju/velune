# 播放控制与快速设置验收

以下为核对项，未列为测试通过的部分仍需实测。视觉基准仅覆盖播放器客户区。

| 交互 | 实现 | 验收方法 |
|---|---|---|
| 悬浮栏 | [Main.qml](../qml/Main.qml) | 常规宽度 580，音量滑块 70，多文件时增加上一项和下一项。调整窗口宽度时确认齿轮不被遮挡 |
| 静置隐藏 | [Main.qml](../qml/Main.qml)、[InputMonitor](../src/InputMonitor.h) | 默认 2.5 秒，拖动时暂停。Linux 版将侧栏也纳入隐藏范围，另提供滑动与无动画。鼠标停在滑块或面板上时保持可见，离开后重新计时 |
| 队列与循环 | [PlaylistPanel](../qml/PlaylistPanel.qml)、[VideoItem](../src/playback/VideoItem.cpp) | 多选、追加、移动、删除、顺序续播、单项重播、列表回绕和随机开关。以 libmpv 队列为准 |
| 章节与预览 | [PlaylistPanel](../qml/PlaylistPanel.qml)、[SeekPreview](../src/SeekPreview.cpp) | 进度条章节线和悬停时间与章节列表一致。本地与 SMB 共享均请求缩略图，检查快速移动、取消、回到相同位置和特殊文件名 |
| 半透明浮层 | Linux Qt Quick Effects | 以高对比度色视频验证模糊遮罩的范围，显示、隐藏或切换侧栏不改变视频尺寸 |
| 设置入口 | [Main.qml](../qml/Main.qml)、[PlaybackSettings](../qml/PlaybackSettings.qml) | 右侧齿轮，四页依次为布局、视频、音频、字幕，初始显示视频。面板内滚轮和点击不能传给视频 |
| 适应屏幕 | [Main.qml](../qml/Main.qml) | 让窗口以固定比例尽可能占满桌面可用区域，保留 Linux 系统装饰。与全屏状态分开验证 |
| 画面缩放 | [Main.qml](../qml/Main.qml)、[VideoItem](../src/playback/VideoItem.cpp) | 16∶9 视频放入正方形窗口。适应保留全部画面，上下有黑边。填满保留比例并裁切两侧。拉伸保留全部画面且不留黑边 |
| 宽高比与裁剪 | [PlaybackSettings](../qml/PlaybackSettings.qml)、[VideoItem](../src/playback/VideoItem.cpp) | 宽高比覆盖改变显示比例，裁剪改变可见源区域。对照 4∶3、16∶9、16∶10、21∶9、5∶4。恢复原始值并在暂停时复测 |
| 旋转与调色 | [PlaybackSettings](../qml/PlaybackSettings.qml) | 用不对称画面检查 0、90、180、270 度和重置。改变亮度后采样实际像素 |
| 音频 | [PlaybackSettings](../qml/PlaybackSettings.qml)、[VideoItem](../src/playback/VideoItem.cpp) | 双音轨切换、外部音频、正负延迟、均衡器及重置，检查 mpv 状态与回放 |
| 字幕 | [PlaybackSettings](../qml/PlaybackSettings.qml)、[TrackPolicy](../src/playback/TrackPolicy.cpp) | 双字幕、外挂、关闭、显示、缩放、位置和延迟。使用不同文字检查主副轨 |
| 网络文件 | Linux GIO、GVfs 和 KIO-FUSE | 用同一地址分别从命令行、打开网址和 Dolphin 拖放进入，覆盖空格、加号、方括号、非 ASCII 和已有百分号编码。切换文件或停止后不允许旧请求覆盖新状态 |

测试样本使用本地生成的色块、双轨及双字幕文件。私有网络地址、凭据和媒体不写入版本库。

## 0.8.0 在线字幕

[SubtitleMatch](../src/playback/SubtitleMatch.cpp) 在后台合并两种指纹的采样，解析季集、年份和版本标签。参考[射手协议](https://github.com/qzane/SPlayerSubDownloader)、[迅雷 CID 分段方式](https://github.com/binux/lixian.xunlei/blob/master/libs/tools.py)和[迅雷字幕查询示例](https://github.com/Vector341/xunlei-subtitle)。[OnlineSubtitles](../src/playback/OnlineSubtitles.cpp) 处理并发查询、取消、候选排序与本地选择缓存。[SubtitleDocument](../src/playback/SubtitleDocument.cpp) 校验并转换下载的文本和时间戳，最后由 VideoItem 再次核对播放项、请求序号和选轨操作。

默认测试使用合成视频和模拟服务，覆盖名称碰撞、误标语言、下载重试、手动取消、过期请求、缓存重播和外挂优先。可选运行 `VELUNE_TEST_PUBLIC_SUBTITLES=1 ./build/velune-playback-smoke onlineSubtitles` 进行联网验证。该测试发送合成色块视频的指纹和公开短片的片名 Sintel 2010，验证检索、下载及 mpv 选轨，不衡量实际对白同步误差。

## 0.5.0 核对记录

| 实现 | Linux 实现与验证 |
|---|---|
| [TrackPolicy](../src/playback/TrackPolicy.cpp) | 音轨与主字幕的语言偏好分别保存。用日语默认、英语可选的双音轨文件验证首选语言与手动换轨。重启后仍按偏好选择。另用 SMB 上两集默认意大利语的双音轨视频验证英语优先、临时换轨、切集后恢复偏好，以及优先选择普通英语字幕 |
| [TrackPolicy](../src/playback/TrackPolicy.cpp)、[MediaIO](../src/platform/MediaIO.h) | 后台匹配同目录外挂。已用挂载的 SMB 共享验证同名 ASS 优先于内封强制字幕，用本地样本验证带语言后缀的 SRT 和 SUP、无外挂时的内封选择、手动关闭以及播放列表自动切片 |

## 0.4.0 核对记录

| 实现 | Linux 实现与验证 |
|---|---|
| [HdrSwapchain](../src/renderer/HdrSwapchain.cpp)、[HdrOutput](../src/playback/HdrOutput.cpp) | 区分片源 PQ / HLG 与实际输出。内嵌 SDR 色调映射，Wayland 原生窗口按目标能力协商。虚拟输出只验证了 SDR 回退，真实 HDR 仍需硬件验收 |
| [VideoItem](../src/playback/VideoItem.cpp)、[PlaybackSettings](../qml/PlaybackSettings.qml) | 硬解偏好与当前解码器分开显示，实测 VAAPI-COPY 和不受支持编码的软解回退 |
| [SeekPreview](../src/SeekPreview.cpp) | 按需定位和解码。设置环境变量 `VELUNE_TEST_SMB_URL` 指向测试共享上的可定位视频，可在 `previewsLocalAndMountedMedia` 中验证真实网络读取 |
| [Main.qml](../qml/Main.qml)、[ExtraControls](../src/playback/ExtraControls.cpp) | 截图、A–B 循环、逐帧、字幕定位、章节、轨道和窗口尺寸。Linux 使用 Ctrl 作为主要修饰键 |
| [PlayerSlider](../qml/PlayerSlider.qml)、[PlaybackSmoke](../tests/PlaybackSmoke.cpp) | 显示缓冲进度及循环标记。可在虚拟 Wayland 环境设置 `VELUNE_TEST_NATIVE_OUTPUT=1` 运行 `hdrAndControls` 检查窗口切换及输出传递函数 |

完整菜单、历史和断点续播、独立音乐模式和系统级媒体控制尚未实现。插件不在本轮范围。
