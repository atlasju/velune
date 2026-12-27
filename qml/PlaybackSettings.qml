pragma ComponentBehavior: Bound

import QtQuick
import QtCore
import QtQuick.Controls.Basic
import QtQuick.Dialogs as NativeDialogs
import QtQuick.Layouts

FocusScope {
  id: sidebar

  required property var player
  readonly property string transfer: option("hdrSource", "sdr")
  readonly property bool hdr: transfer === "pq" || transfer === "hlg"
  readonly property bool nativeOutputOffered: player.hdrOutput.available
    && (hdr || (player.hdrOutput.experimentalVulkan && option("videoWidth", 0) > 0))
  required property var languageSettings
  property alias currentIndex: tabs.currentIndex
  readonly property alias colorDialogVisible: colorDialog.visible
  required property url settingsFile
  property alias autoHideControls: preferences.autoHideControls
  property alias floatingControls: preferences.floatingControls
  property alias hideDelay: preferences.hideDelay
  property alias hideAnimation: preferences.hideAnimation
  property int openSelectors: 0
  readonly property bool popupVisible: languagePicker.popup.visible || openSelectors > 0
  readonly property var onlineSubtitles: player.onlineSubtitles
  readonly property bool onlineSubtitleQueryFocused: onlineSubtitleQuery.activeFocus
  Settings {
    id: preferences
    location: sidebar.settingsFile
    category: "overlays"
    property bool autoHideControls: true
    property bool floatingControls: true
    property real hideDelay: 2.5
    property string hideAnimation: "fade"
  }
  property bool canFitWindow: true
  property bool canDrawCrop: false
  signal closeRequested
  signal fitWindowRequested
  signal drawCropRequested
  signal loadTrackRequested(string trackType)

  readonly property color textColor: "#f0f1f5"
  readonly property color quietColor: "#d1d6e0"
  readonly property color lineColor: "#24ffffff"
  readonly property color accentColor: "#8bb9ff"
  readonly property var aspectChoices: [
    {
      label: qsTr("默认"),
      value: "-1"
    },
    {
      label: "4:3",
      value: "4:3"
    },
    {
      label: "16:9",
      value: "16:9"
    },
    {
      label: "16:10",
      value: "16:10"
    },
    {
      label: "21:9",
      value: "21:9"
    },
    {
      label: "5:4",
      value: "5:4"
    }
  ]
  readonly property var cropChoices: [
    {
      label: qsTr("无"),
      value: ""
    },
    {
      label: "4:3",
      value: "4:3"
    },
    {
      label: "16:9",
      value: "16:9"
    },
    {
      label: "16:10",
      value: "16:10"
    },
    {
      label: "21:9",
      value: "21:9"
    },
    {
      label: "5:4",
      value: "5:4"
    }
  ]
  readonly property var frequencies: ["32", "64", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"]

  function option(key, fallback) {
    const value = player.settings[key];
    return value === undefined || value === null ? fallback : value;
  }

  function aspectNumber(aspect) {
    const parts = String(aspect).split(":");
    return parts.length === 2 ? Number(parts[0]) / Number(parts[1]) : Number(aspect);
  }

  function matchingAspect(value) {
    const aspect = aspectNumber(value);
    for (const preset of aspectChoices) {
      if (Math.abs(aspect - aspectNumber(preset.value)) < 0.001)
        return preset.value;
    }
    return value;
  }

  function trackChoices(type) {
    const choices = [
      {
        label: qsTr("关闭"),
        value: "no"
      },
      {
        label: qsTr("自动"),
        value: "auto"
      }
    ];
    for (const track of option("tracks", [])) {
      if (track.type !== type)
        continue;
      const external = track.external && track["external-filename"];
      const filename = external ? String(external).split("/").pop() : "";
      const online = external && /^Velune-[0-9a-f]{64}\./.test(filename);
      const details = (online ? [qsTr("在线字幕"), track.lang, track.codec] : external ? [qsTr("外挂"), track.lang, filename] : [track.title, track.lang, track.codec]).filter(Boolean).join(" · ");
      choices.push({
        label: details ? track.id + " · " + details : String(track.id),
        value: track.id
      });
    }
    return choices;
  }

  function setBand(index, gain) {
    const gains = Array.from(option("audioEq", frequencies.map(() => 0)));
    gains[index] = gain;
    player.setAudioEq(gains);
  }

  function focusOnlineSubtitles() {
    onlineSubtitleQuery.forceActiveFocus(Qt.ShortcutFocusReason);
    revealOnlineSubtitleQuery();
  }

  function revealOnlineSubtitleQuery() {
    if (onlineSubtitleQueryFocused)
      subtitlePage.revealOnlineSubtitleItem(onlineSubtitleQuery, onlineSubtitleCard);
  }

  function searchOnlineSubtitles() {
    if (onlineSubtitles.available && !onlineSubtitles.busy)
      onlineSubtitles.search(onlineSubtitleQuery.text.trim());
  }

  NativeDialogs.ColorDialog {
    id: colorDialog
    property var activeSwatch: null
    title: activeSwatch ? activeSwatch.description : ""
    options: NativeDialogs.ColorDialog.ShowAlphaChannel
    onAccepted: sidebar.player.setOption(activeSwatch.key, selectedColor)
  }

  MouseArea {
    anchors.fill: parent
    acceptedButtons: Qt.AllButtons
  }

  ColumnLayout {
    anchors.fill: parent
    spacing: 0

    RowLayout {
      Layout.fillWidth: true
      Layout.leftMargin: 16
      Layout.rightMargin: 12
      Layout.topMargin: 9
      Layout.bottomMargin: 6

      Label {
        text: qsTr("播放设置")
        Layout.fillWidth: true
        color: sidebar.textColor
        font.pixelSize: 15
        font.weight: Font.DemiBold
      }

      PlayerButton {
        objectName: "settingsCloseButton"
        glyph: "close"
        label: qsTr("关闭播放设置")
        glyphSize: 16
        onClicked: sidebar.closeRequested()
      }
    }

    TabBar {
      id: tabs
      objectName: "settingsTabs"
      Layout.fillWidth: true
      Layout.leftMargin: 12
      Layout.rightMargin: 12
      Layout.bottomMargin: 10
      currentIndex: 1
      padding: 3
      spacing: 2

      background: Rectangle {
        radius: 8
        color: "#48040913"
        border.color: "#29ffffff"
      }

      SettingsTab {
        objectName: "settingsTabLayout"
        text: qsTr("布局")
      }
      SettingsTab {
        objectName: "settingsTabVideo"
        text: qsTr("视频")
      }
      SettingsTab {
        objectName: "settingsTabAudio"
        text: qsTr("音频")
      }
      SettingsTab {
        objectName: "settingsTabSubtitles"
        text: qsTr("字幕")
      }
    }

    Rectangle {
      Layout.fillWidth: true
      implicitHeight: 1
      color: "#353741"
    }

    StackLayout {
      currentIndex: tabs.currentIndex
      Layout.fillWidth: true
      Layout.fillHeight: true

      SettingsPage {
        SettingsCard {
          title: qsTr("画面适配")
          FitChoices {
            namePrefix: "fitMode"
          }
          ActionButton {
            objectName: "fitWindowButton"
            text: qsTr("窗口适应屏幕")
            enabled: sidebar.canFitWindow
            onClicked: sidebar.fitWindowRequested()
          }
        }

        SettingsCard {
          title: qsTr("屏幕控制器")
          Segments {
            selected: sidebar.floatingControls
            choices: [
              {
                label: qsTr("浮动"),
                value: true
              },
              {
                label: qsTr("底部"),
                value: false
              }
            ]
            onChosen: value => sidebar.floatingControls = value
          }
          OptionToggle {
            text: qsTr("自动隐藏")
            checked: sidebar.autoHideControls
            onToggled: sidebar.autoHideControls = checked
          }
          RowLayout {
            visible: sidebar.autoHideControls
            Layout.fillWidth: true
            Label {
              id: delayLabel
              text: qsTr("隐藏延时")
              color: sidebar.textColor
              font.pixelSize: 12
            }
            PlayerSlider {
              objectName: "hideDelaySlider"
              Accessible.name: delayLabel.text
              Layout.fillWidth: true
              from: 1
              to: 10
              stepSize: 0.5
              snapMode: Slider.SnapAlways
              modelValue: sidebar.hideDelay
              onMoved: sidebar.hideDelay = value
            }
            Label {
              text: sidebar.hideDelay.toFixed(1) + " s"
              font.pixelSize: 12
              color: sidebar.textColor
            }
          }
          Label {
            visible: sidebar.autoHideControls
            text: qsTr("隐藏动画")
            font.pixelSize: 12
            color: sidebar.textColor
          }
          Segments {
            visible: sidebar.autoHideControls
            selected: sidebar.hideAnimation
            choices: [
              {label: qsTr("淡出"), value: "fade"},
              {label: qsTr("滑动"), value: "slide"},
              {label: qsTr("无动画"), value: "none"}
            ]
            onChosen: value => sidebar.hideAnimation = value
          }
        }

        SettingsCard {
          title: qsTr("语言")
          LanguagePicker {
            id: languagePicker
            objectName: "settingsLanguagePicker"
            Layout.fillWidth: true
            manager: sidebar.languageSettings
          }
        }
      }

      SettingsPage {
        SettingsCard {
          title: qsTr("视频轨道")
          TrackSelector {
            objectName: "videoTrackSelector"
            trackType: "video"
            optionKey: "vid"
            Accessible.name: qsTr("视频轨道")
          }
        }

        SettingsCard {
          title: qsTr("解码与显示")
          OptionToggle {
            objectName: "hardwareDecodingToggle"
            text: qsTr("优先硬件解码")
            checked: sidebar.option("hwdec", "auto-safe") !== "no"
            onToggled: sidebar.player.setOption("hwdec", checked ? "auto-safe" : "no")
          }
          Label {
            objectName: "activeDecoder"
            readonly property string decoder: sidebar.option("hwdecCurrent", "no")
            Layout.fillWidth: true
            font.pixelSize: 12
            color: sidebar.quietColor
            wrapMode: Text.Wrap
            text: (sidebar.option("videoWidth", 0) ? (decoder === "no" ? qsTr("软件解码") : qsTr("硬件解码 · %1").arg(decoder.toUpperCase())) : qsTr("无视频轨道"))
              + "   ·   " + (sidebar.hdr ? "HDR " + sidebar.transfer.toUpperCase() : "SDR")
              + (sidebar.player.hdrOutput.embeddedActive ? "   →   HDR10" : "   →   SDR")
              + (GraphicsInfo.api === GraphicsInfo.Vulkan ? "   ·   Vulkan"
                 : GraphicsInfo.api === GraphicsInfo.OpenGL ? "   ·   OpenGL" : "   ·   CPU")
          }
          Label {
            visible: sidebar.hdr && !sidebar.player.hdrOutput.embeddedActive
            text: qsTr("HDR 转 SDR 色调映射")
            font.pixelSize: 12
            color: sidebar.textColor
          }
          Segments {
            visible: sidebar.hdr && !sidebar.player.hdrOutput.embeddedActive
            selected: sidebar.option("tone-mapping", "auto")
            choices: [
              { label: qsTr("自动"), value: "auto" },
              { label: "BT.2390", value: "bt.2390" },
              { label: "Hable", value: "hable" },
              { label: "Reinhard", value: "reinhard" }
            ]
            onChosen: value => sidebar.player.setOption("tone-mapping", value)
          }
          ActionButton {
            visible: sidebar.nativeOutputOffered
            text: sidebar.player.hdrOutput.active ? qsTr("返回内嵌播放") : qsTr("打开原生播放窗口")
            onClicked: sidebar.player.hdrOutput.active ? sidebar.player.hdrOutput.close() : sidebar.player.hdrOutput.open()
          }
          Label {
            visible: sidebar.hdr || sidebar.nativeOutputOffered
            Layout.fillWidth: true
            font.pixelSize: 12
            wrapMode: Text.Wrap
            color: sidebar.quietColor
            text: !sidebar.player.hdrOutput.available ? qsTr("当前窗口以 SDR 显示。此会话未启用原生视频输出。")
              : sidebar.player.hdrOutput.active ? qsTr("输出传递函数 · %1").arg(sidebar.player.hdrOutput.transfer.toUpperCase() || "…")
              : qsTr("原生窗口根据显示器能力选择输出。按 Q 返回。")
          }
        }

        SettingsCard {
          title: qsTr("画面适配")
          FitChoices {
            namePrefix: "videoFitMode"
          }
        }

        SettingsCard {
          title: qsTr("宽高比")
          Segments {
            selected: sidebar.matchingAspect(sidebar.option("video-aspect-override", "-1"))
            choices: sidebar.aspectChoices
            onChosen: value => sidebar.player.setOption("video-aspect-override", value)
          }
          ValueField {
            fieldName: "aspectRatioField"
            description: qsTr("自定义宽高比")
            placeholder: qsTr("自定义，例如 1.85:1")
            matching: /(?:\d+(?:\.\d+)?)(?::\d+(?:\.\d+)?)?/
            current: {
              const value = String(sidebar.option("video-aspect-override", "-1"));
              return sidebar.aspectChoices.some(preset => preset.value === sidebar.matchingAspect(value)) ? "" : value;
            }
            onApplied: value => sidebar.player.setOption("video-aspect-override", value)
          }
        }

        SettingsCard {
          title: qsTr("裁剪")
          Segments {
            selected: sidebar.option("crop", "")
            choices: sidebar.cropChoices
            onChosen: value => sidebar.player.setCrop(value)
          }
          ValueField {
            fieldName: "cropField"
            description: qsTr("自定义裁剪")
            placeholder: qsTr("宽高比或 1280x720+0+0")
            matching: /(?:\d+(?:\.\d+)?:\d+(?:\.\d+)?|\d+x\d+(?:\+\d+\+\d+)?)/
            current: {
              const value = String(sidebar.option("crop", ""));
              return sidebar.cropChoices.some(preset => preset.value === value) ? "" : value;
            }
            onApplied: value => sidebar.player.setCrop(value)
          }
          ActionButton {
            objectName: "drawCropButton"
            text: qsTr("框选裁剪区域…")
            enabled: sidebar.canDrawCrop
            onClicked: sidebar.drawCropRequested()
          }
        }

        SettingsCard {
          title: qsTr("旋转")
          Segments {
            selected: Number(sidebar.option("video-rotate", 0))
            choices: [
              {
                label: "0°",
                value: 0
              },
              {
                label: "90°",
                value: 90
              },
              {
                label: "180°",
                value: 180
              },
              {
                label: "270°",
                value: 270
              }
            ]
            onChosen: value => sidebar.player.setOption("video-rotate", value)
          }
        }

        SettingsCard {
          title: qsTr("播放速度")
          NumericOption {
            sliderName: "speedSlider"
            description: qsTr("速度")
            key: "speed"
            minValue: 0.03125
            maxValue: 32
            step: 0.05
            digits: 2
            defaultValue: 1
            suffix: "×"
          }

          Segments {
            selected: Number(sidebar.option("speed", 1))
            choices: [
              {
                label: "0.5×",
                value: 0.5
              },
              {
                label: "1×",
                value: 1
              },
              {
                label: "1.5×",
                value: 1.5
              },
              {
                label: "2×",
                value: 2
              }
            ]
            onChosen: value => sidebar.player.setOption("speed", value)
          }
        }

        SettingsCard {
          title: qsTr("视频均衡器")
          Repeater {
            model: [
              {
                key: "brightness",
                label: qsTr("亮度")
              },
              {
                key: "contrast",
                label: qsTr("对比度")
              },
              {
                key: "saturation",
                label: qsTr("饱和度")
              },
              {
                key: "gamma",
                label: qsTr("伽马")
              },
              {
                key: "hue",
                label: qsTr("色调")
              }
            ]
            NumericOption {
              required property var modelData
              description: modelData.label
              key: modelData.key
              minValue: -100
              maxValue: 100
            }
          }
        }
      }

      SettingsPage {
        SettingsCard {
          title: qsTr("音轨")
          MediaPreference { subtitles: false }
          TrackSelector {
            objectName: "audioTrackSelector"
            trackType: "audio"
            optionKey: "aid"
            Accessible.name: qsTr("音轨")
          }
          ActionButton {
            text: qsTr("载入外部音轨…")
            onClicked: sidebar.loadTrackRequested("audio")
          }
        }

        SettingsCard {
          title: qsTr("音量与同步")
          NumericOption {
            description: qsTr("音量")
            key: "volume"
            current: sidebar.player.volume
            maxValue: 100
            defaultValue: 100
            suffix: "%"
          }
          NumericOption {
            description: qsTr("音频延迟")
            key: "audio-delay"
            minValue: -5
            maxValue: 5
            step: 0.05
            digits: 2
            suffix: "s"
          }
        }

        SettingsCard {
          title: qsTr("音频均衡器")
          RowLayout {
            Layout.fillWidth: true
            spacing: 0
            Repeater {
              model: sidebar.frequencies
              ColumnLayout {
                id: band
                required property int index
                required property string modelData
                readonly property var gains: sidebar.option("audioEq", [])
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: 4

                Label {
                  Layout.alignment: Qt.AlignHCenter
                  text: Number(band.gains[band.index] || 0).toFixed(0)
                  color: sidebar.quietColor
                  font.pixelSize: 10
                }
                Slider {
                  id: bandSlider
                  Layout.alignment: Qt.AlignHCenter
                  Layout.preferredWidth: 23
                  Layout.preferredHeight: 104
                  orientation: Qt.Vertical
                  Accessible.name: qsTr("%1 Hz 增益").arg(band.modelData)
                  padding: 5
                  from: -12
                  to: 12
                  stepSize: 1
                  value: Number(band.gains[band.index] || 0)
                  onMoved: sidebar.setBand(band.index, value)

                  background: Rectangle {
                    x: (bandSlider.width - width) / 2
                    y: bandSlider.topPadding
                    width: 3
                    height: bandSlider.availableHeight
                    radius: 2
                    color: "#4c4f5b"

                    Rectangle {
                      y: Math.min(parent.height / 2, parent.height * bandSlider.visualPosition)
                      width: parent.width
                      height: Math.abs(parent.height / 2 - parent.height * bandSlider.visualPosition)
                      radius: 2
                      color: sidebar.accentColor
                    }
                  }

                  handle: Rectangle {
                    x: (bandSlider.width - width) / 2
                    y: bandSlider.topPadding + bandSlider.visualPosition * (bandSlider.availableHeight - height)
                    implicitWidth: 11
                    implicitHeight: 11
                    radius: width / 2
                    color: bandSlider.pressed ? sidebar.accentColor : "#e6e9f1"
                    border.color: bandSlider.visualFocus ? sidebar.accentColor : "transparent"
                  }
                }
                Label {
                  Layout.alignment: Qt.AlignHCenter
                  text: band.modelData
                  color: sidebar.quietColor
                  font.pixelSize: 10
                }
              }
            }
          }
          ActionButton {
            text: qsTr("重置均衡器")
            onClicked: sidebar.player.setAudioEq(sidebar.frequencies.map(() => 0))
          }
        }
      }

      SettingsPage {
        id: subtitlePage
        objectName: "subtitleSettingsPage"
        onHeightChanged: Qt.callLater(sidebar.revealOnlineSubtitleQuery)

        function revealOnlineSubtitleItem(item, first = item) {
          const view = contentItem as Flickable;
          const top = first.mapToItem(view.contentItem, 0, -8).y;
          const bottom = item.mapToItem(view.contentItem, 0, item.height + 8).y;
          const offset = first === item ? Math.min(top, Math.max(view.contentY, bottom - view.height))
            : Math.max(top, bottom - view.height);
          view.contentY = Math.max(view.originY, Math.min(offset, view.originY + view.contentHeight - view.height));
        }

        SettingsCard {
          title: qsTr("主字幕")
          MediaPreference { subtitles: true }
          Label {
            Layout.fillWidth: true
            font.pixelSize: 12
            color: sidebar.quietColor
            wrapMode: Text.Wrap
            text: qsTr("优先使用同目录的匹配外挂字幕。没有外挂时，按首选语言选择内封字幕。")
          }
          TrackSelector {
            objectName: "subtitleTrackSelector"
            trackType: "sub"
            optionKey: "sid"
            Accessible.name: qsTr("主字幕轨道")
          }
          OptionToggle {
            text: qsTr("显示主字幕")
            checked: Boolean(sidebar.option("sub-visibility", true))
            onToggled: sidebar.player.setOption("sub-visibility", checked)
          }
        }

        SettingsCard {
          id: onlineSubtitleCard
          objectName: "onlineSubtitleCard"
          title: qsTr("在线字幕")
          onYChanged: Qt.callLater(sidebar.revealOnlineSubtitleQuery)

          OptionToggle {
            objectName: "onlineSubtitleAutomaticToggle"
            text: qsTr("自动匹配在线字幕")
            checked: sidebar.onlineSubtitles.automatic
            onToggled: sidebar.onlineSubtitles.automatic = checked
          }
          Label {
            Layout.fillWidth: true
            text: qsTr("无合适的本地字幕时，自动匹配仅向射手和迅雷发送视频指纹。")
            color: sidebar.quietColor
            font.pixelSize: 12
            wrapMode: Text.Wrap
          }
          Label {
            Layout.fillWidth: true
            text: qsTr("手动搜索会向射手和迅雷发送视频指纹，并向迅雷发送下方片名。")
            color: sidebar.quietColor
            font.pixelSize: 12
            wrapMode: Text.Wrap
          }
          RowLayout {
            Layout.fillWidth: true
            spacing: 5
            onYChanged: Qt.callLater(sidebar.revealOnlineSubtitleQuery)

            TextField {
              id: onlineSubtitleQuery
              objectName: "onlineSubtitleQueryField"
              Accessible.name: qsTr("在线字幕搜索片名")
              Layout.fillWidth: true
              Layout.minimumWidth: 0
              implicitHeight: 29
              leftPadding: 8
              rightPadding: 8
              font.pixelSize: 12
              placeholderText: sidebar.onlineSubtitles.query || qsTr("片名、年份或季集")
              text: sidebar.onlineSubtitles.query
              readOnly: !sidebar.onlineSubtitles.available
              selectByMouse: true
              onAccepted: sidebar.searchOnlineSubtitles()
              onActiveFocusChanged: {
                if (activeFocus && (focusReason === Qt.TabFocusReason || focusReason === Qt.BacktabFocusReason))
                  subtitlePage.revealOnlineSubtitleItem(onlineSubtitleQuery);
              }

              background: Rectangle {
                radius: 5
                color: "#26040915"
                border.color: onlineSubtitleQuery.activeFocus ? sidebar.accentColor : sidebar.lineColor
              }
            }
            ActionButton {
              objectName: "onlineSubtitleSearchButton"
              text: sidebar.onlineSubtitles.busy ? qsTr("取消") : qsTr("搜索")
              enabled: sidebar.onlineSubtitles.busy || sidebar.onlineSubtitles.available
              highlightedChoice: enabled && !sidebar.onlineSubtitles.busy
              focusPolicy: Qt.TabFocus
              onClicked: {
                if (sidebar.onlineSubtitles.busy)
                  sidebar.onlineSubtitles.cancel();
                else
                  sidebar.searchOnlineSubtitles();
              }
            }
          }
          Label {
            objectName: "onlineSubtitleStatus"
            Layout.fillWidth: true
            visible: text.length > 0
            text: sidebar.onlineSubtitles.status || (sidebar.onlineSubtitles.available ? ""
              : qsTr("在线字幕适用于本地视频和已挂载 SMB 共享中的视频。"))
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
            font.pixelSize: 12
            color: sidebar.quietColor
          }
          Repeater {
            model: Array.from(sidebar.onlineSubtitles.results).slice(0, 12)

            ItemDelegate {
              id: candidate
              required property int index
              required property var modelData
              objectName: "onlineSubtitleCandidate" + index
              Layout.fillWidth: true
              implicitHeight: 42
              padding: 6
              hoverEnabled: true
              enabled: sidebar.onlineSubtitles.available && !sidebar.onlineSubtitles.busy
              highlighted: Boolean(modelData.current)
              Accessible.name: modelData.title
              Accessible.description: modelData.detail
              Accessible.selected: highlighted
              onClicked: sidebar.onlineSubtitles.choose(index)
              onVisualFocusChanged: {
                if (visualFocus)
                  subtitlePage.revealOnlineSubtitleItem(candidate);
              }

              contentItem: ColumnLayout {
                spacing: 1

                Label {
                  id: candidateTitle
                  Layout.fillWidth: true
                  text: candidate.modelData.title
                  textFormat: Text.PlainText
                  elide: Text.ElideMiddle
                  color: candidate.highlighted ? sidebar.accentColor : sidebar.textColor
                  font.pixelSize: 12
                  font.weight: candidate.highlighted ? Font.DemiBold : Font.Normal
                }
                Label {
                  id: candidateDetail
                  Layout.fillWidth: true
                  visible: text.length > 0
                  text: candidate.modelData.detail
                  textFormat: Text.PlainText
                  elide: Text.ElideRight
                  color: sidebar.quietColor
                  font.pixelSize: 11
                }
              }
              background: Rectangle {
                radius: 5
                color: candidate.down ? "#48546a" : candidate.highlighted ? "#454787df" : candidate.hovered ? "#25ffffff" : "#10000000"
                border.color: candidate.visualFocus ? sidebar.accentColor : sidebar.lineColor
              }
              ToolTip {
                x: 0
                width: candidate.width
                margins: 8
                padding: 8
                delay: 550
                visible: (candidate.hovered || candidate.visualFocus) && (candidateTitle.truncated || candidateDetail.truncated)
                contentItem: Label {
                  text: candidateTitle.text + (candidateDetail.text ? "\n" + candidateDetail.text : "")
                  textFormat: Text.PlainText
                  wrapMode: Text.WrapAnywhere
                  color: sidebar.textColor
                  font.pixelSize: 12
                }
                background: Rectangle {
                  radius: 5
                  color: "#fa202631"
                  border.color: "#55ffffff"
                }
              }
            }
          }
        }

        SettingsCard {
          title: qsTr("第二字幕")
          TrackSelector {
            objectName: "secondarySubtitleTrackSelector"
            trackType: "sub"
            optionKey: "secondary-sid"
            Accessible.name: qsTr("第二字幕轨道")
          }
          OptionToggle {
            text: qsTr("显示第二字幕")
            checked: Boolean(sidebar.option("secondary-sub-visibility", true))
            onToggled: sidebar.player.setOption("secondary-sub-visibility", checked)
          }
          ActionButton {
            text: qsTr("载入外部字幕…")
            onClicked: sidebar.loadTrackRequested("subtitle")
          }
        }

        SettingsCard {
          id: subtitleTiming
          title: qsTr("位置、大小与同步")
          property bool secondary: false
          Segments {
            selected: subtitleTiming.secondary
            choices: [
              {
                label: qsTr("主字幕"),
                value: false
              },
              {
                label: qsTr("第二字幕"),
                value: true
              }
            ]
            onChosen: value => subtitleTiming.secondary = value
          }
          NumericOption {
            description: qsTr("位置")
            key: subtitleTiming.secondary ? "secondary-sub-pos" : "sub-pos"
            maxValue: 100
            defaultValue: subtitleTiming.secondary ? 0 : 100
            suffix: "%"
          }
          NumericOption {
            description: qsTr("缩放")
            key: subtitleTiming.secondary ? "secondary-sub-scale" : "sub-scale"
            minValue: 0.1
            maxValue: 3
            step: 0.05
            digits: 2
            defaultValue: 1
            suffix: "×"
          }
          NumericOption {
            description: qsTr("字幕延迟")
            key: subtitleTiming.secondary ? "secondary-sub-delay" : "sub-delay"
            minValue: -5
            maxValue: 5
            step: 0.05
            digits: 2
            suffix: "s"
          }
        }

        SettingsCard {
          title: qsTr("文字样式")
          Label {
            text: qsTr("字幕字体")
            color: sidebar.quietColor
            font.pixelSize: 12
          }
          MediaCombo {
            id: fontPicker
            objectName: "subtitleFontSelector"
            Accessible.name: qsTr("字幕字体")
            readonly property string selected: String(sidebar.option("sub-font", "sans-serif"))
            property var families: []
            property string sample: ""
            readonly property string caption: sample || qsTr("星光照亮了回家的路。")
            delegate: ItemDelegate {
              id: fontRow
              required property var modelData
              required property int index
              objectName: "subtitleFontRow" + index
              width: ListView.view.width
              implicitHeight: 59
              padding: 7
              hoverEnabled: true
              highlighted: fontPicker.highlightedIndex === index
              Accessible.name: modelData.label
              contentItem: Column {
                spacing: 2
                Label {
                  width: parent.width
                  text: fontRow.modelData.label
                  textFormat: Text.PlainText
                  font.pixelSize: 11
                  color: fontPicker.currentIndex === fontRow.index ? sidebar.accentColor : sidebar.quietColor
                  elide: Text.ElideMiddle
                }
                Text {
                  objectName: "subtitleFontSample" + fontRow.index
                  width: parent.width
                  height: 28
                  text: fontPicker.caption
                  textFormat: Text.PlainText
                  elide: Text.ElideRight
                  verticalAlignment: Text.AlignVCenter
                  font.family: fontRow.modelData.value
                  font.pixelSize: 19
                  font.bold: Boolean(sidebar.option("sub-bold", false))
                  font.italic: Boolean(sidebar.option("sub-italic", false))
                  color: sidebar.textColor
                }
              }
              background: Rectangle {
                radius: 5
                color: fontRow.highlighted || fontRow.hovered ? "#45507aae" : "transparent"
              }
            }
            model: [{ label: qsTr("自动"), value: "sans-serif" }].concat(
              families.map(name => ({ label: name, value: name })))
            currentIndex: selected === "sans-serif" ? 0 : families.indexOf(selected) + 1
            displayText: selected === "sans-serif" ? qsTr("自动") : selected
            onActivated: index => sidebar.player.setOption("sub-font", model[index].value)
            Connections {
              target: fontPicker.popup
              function onAboutToShow() {
                // Snapshot the cue so every family shows the same line while scrolling.
                fontPicker.sample = sidebar.player.subtitlePreview();
                fontPicker.families = sidebar.player.subtitleFonts();
              }
            }
          }
          Rectangle {
            Layout.fillWidth: true
            implicitHeight: 54
            radius: 6
            clip: true
            gradient: Gradient {
              orientation: Gradient.Horizontal
              GradientStop { position: 0; color: "#213045" }
              GradientStop { position: 1; color: "#778799" }
            }
            Text {
              readonly property real offset: Number(sidebar.option("sub-shadow-offset", 0))
              x: styledCaption.x + offset
              y: styledCaption.y + offset
              width: styledCaption.width
              height: styledCaption.height
              visible: offset > 0
              text: styledCaption.text
              textFormat: Text.PlainText
              font: styledCaption.font
              color: sidebar.option("sub-shadow-color", "#af000000")
              horizontalAlignment: Text.AlignHCenter
              verticalAlignment: Text.AlignVCenter
              elide: Text.ElideRight
            }
            Text {
              id: styledCaption
              objectName: "subtitleStyleSample"
              anchors.fill: parent
              anchors.margins: 7
              text: fontPicker.caption
              textFormat: Text.PlainText
              horizontalAlignment: Text.AlignHCenter
              verticalAlignment: Text.AlignVCenter
              elide: Text.ElideRight
              font.family: fontPicker.selected
              font.pixelSize: Math.max(12, Math.min(30, Number(sidebar.option("sub-font-size", 38)) / 2))
              font.letterSpacing: Number(sidebar.option("sub-spacing", 0)) / 2
              font.bold: Boolean(sidebar.option("sub-bold", false))
              font.italic: Boolean(sidebar.option("sub-italic", false))
              color: sidebar.option("sub-color", "#ffffff")
              style: Number(sidebar.option("sub-outline-size", 1.65)) > 0 ? Text.Outline : Text.Normal
              styleColor: sidebar.option("sub-outline-color", "#000000")
            }
          }
          Label {
            text: qsTr("ASS / SSA 样式")
            color: sidebar.quietColor
            font.pixelSize: 12
          }
          MediaCombo {
            id: assStylePicker
            objectName: "assStyleSelector"
            Accessible.name: qsTr("ASS / SSA 样式")
            model: [
              { label: qsTr("保留原样"), value: "scale" },
              { label: qsTr("仅替换字体"), value: "font" },
              { label: qsTr("使用播放器样式"), value: "force" },
              { label: qsTr("强制使用播放器样式（纯文本）"), value: "strip" }
            ]
            currentIndex: model.findIndex(item => item.value === sidebar.option("assStyle", "scale"))
            onActivated: index => sidebar.player.setAssStyle(model[index].value)
          }
          Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            font.pixelSize: 11
            color: sidebar.quietColor
            text: qsTr("行内标签可能指定其他字体。纯文本模式会移除原有的定位和特效。")
          }
          NumericOption {
            description: qsTr("字号")
            key: "sub-font-size"
            minValue: 12
            maxValue: 96
            defaultValue: 38
          }
          OptionToggle {
            text: qsTr("粗体")
            checked: Boolean(sidebar.option("sub-bold", false))
            onToggled: sidebar.player.setOption("sub-bold", checked)
          }
          OptionToggle {
            text: qsTr("斜体")
            checked: Boolean(sidebar.option("sub-italic", false))
            onToggled: sidebar.player.setOption("sub-italic", checked)
          }
          NumericOption {
            description: qsTr("字间距")
            key: "sub-spacing"
            minValue: -10
            maxValue: 10
            step: 0.1
            digits: 1
          }
          NumericOption {
            description: qsTr("边缘模糊")
            key: "sub-blur"
            maxValue: 20
            step: 0.1
            digits: 1
          }
          ColorOption {
            description: qsTr("文字颜色")
            key: "sub-color"
            defaultColor: "#ffffffff"
          }
          ColorOption {
            description: qsTr("描边颜色")
            key: "sub-outline-color"
            defaultColor: "#ff000000"
          }
          NumericOption {
            description: qsTr("描边宽度")
            key: "sub-outline-size"
            maxValue: 5
            step: 0.05
            digits: 2
            defaultValue: 1.65
          }
          ColorOption {
            description: qsTr("阴影颜色")
            key: "sub-shadow-color"
            defaultColor: "#af000000"
          }
          NumericOption {
            description: qsTr("阴影偏移")
            key: "sub-shadow-offset"
            maxValue: 10
            step: 0.1
            digits: 1
          }
        }
      }
    }
  }

  component SettingsTab: TabButton {
    id: tab
    implicitHeight: 31
    padding: 4
    hoverEnabled: true

    contentItem: Text {
      text: tab.text
      color: tab.checked ? "#e7f1ff" : sidebar.quietColor
      horizontalAlignment: Text.AlignHCenter
      verticalAlignment: Text.AlignVCenter
      font.pixelSize: 13
      font.weight: tab.checked ? Font.DemiBold : Font.Normal
    }

    background: Rectangle {
      radius: 5
      color: tab.checked ? "#334762" : tab.hovered ? "#2a2c34" : "transparent"
      border.color: tab.visualFocus ? sidebar.accentColor : "transparent"
    }
  }

  component SettingsPage: ScrollView {
    id: page
    default property alias sections: cards.data
    clip: true
    contentWidth: availableWidth
    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

    ColumnLayout {
      id: cards
      x: 12
      y: 10
      width: page.availableWidth - 24
      spacing: 9

      Item {
        implicitHeight: 2
        Layout.fillWidth: true
      }
    }

    contentHeight: cards.implicitHeight + 20
  }

  component SettingsCard: Control {
    id: card
    required property string title
    default property alias rows: fields.data
    Layout.fillWidth: true
    padding: 10

    background: Rectangle {
      radius: 9
      color: "#18ffffff"
      border.color: "#24ffffff"
    }

    contentItem: ColumnLayout {
      spacing: 7

      Label {
        text: card.title
        Layout.fillWidth: true
        color: sidebar.textColor
        font.pixelSize: 13
        font.weight: Font.DemiBold
      }

      ColumnLayout {
        id: fields
        Layout.fillWidth: true
        spacing: 6
      }
    }
  }

  component ActionButton: Button {
    id: action
    property bool highlightedChoice: false
    implicitHeight: 29
    hoverEnabled: true
    padding: 6

    contentItem: Text {
      text: action.text
      horizontalAlignment: Text.AlignHCenter
      verticalAlignment: Text.AlignVCenter
      elide: Text.ElideRight
      color: action.enabled ? action.highlightedChoice ? "#e5f0ff" : sidebar.textColor : "#787b86"
      font.pixelSize: 12
    }

    background: Rectangle {
      radius: 5
      color: action.down ? "#48546a" : action.highlightedChoice ? "#644787df" : action.hovered ? "#3b3e49" : "#16ffffff"
      border.color: action.visualFocus ? sidebar.accentColor : action.highlightedChoice ? "#5378ac" : sidebar.lineColor
    }
  }

  component Segments: RowLayout {
    id: segments
    required property var choices
    required property var selected
    signal chosen(var value)
    Layout.fillWidth: true
    spacing: 4

    Repeater {
      model: segments.choices

      ActionButton {
        required property var modelData
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        objectName: modelData.name || ""
        text: modelData.label
        highlightedChoice: modelData.value === segments.selected
        Accessible.selected: highlightedChoice
        onClicked: segments.chosen(modelData.value)
      }
    }
  }

  component FitChoices: Segments {
    id: fitChoices
    required property string namePrefix
    selected: sidebar.option("fitMode", "fit")
    choices: [
      {
        label: qsTr("适应屏幕"),
        value: "fit",
        name: namePrefix + "Fit"
      },
      {
        label: qsTr("填满"),
        value: "fill",
        name: namePrefix + "Fill"
      },
      {
        label: qsTr("拉伸"),
        value: "stretch",
        name: namePrefix + "Stretch"
      }
    ]
    onChosen: value => sidebar.player.setFitMode(value)
  }

  component OptionToggle: Switch {
    id: toggle
    Layout.fillWidth: true
    implicitHeight: 29
    spacing: 8
    padding: 0
    font.pixelSize: 12

    indicator: Rectangle {
      implicitWidth: 31
      implicitHeight: 17
      x: toggle.mirrored ? toggle.width - width : 0
      y: (toggle.height - height) / 2
      radius: height / 2
      color: toggle.checked ? "#4b77b3" : "#40434e"
      border.color: toggle.visualFocus ? sidebar.accentColor : toggle.checked ? "#6896d6" : "#555866"

      Rectangle {
        x: 2 + toggle.visualPosition * (parent.width - width - 4)
        anchors.verticalCenter: parent.verticalCenter
        width: 13
        height: 13
        radius: width / 2
        color: toggle.down ? sidebar.accentColor : "#f1f3f7"
      }
    }
  }

  component MediaPreference: RowLayout {
    id: row
    required property bool subtitles
    readonly property string preference: subtitles ? sidebar.player.preferredSubtitleLanguage : sidebar.player.preferredAudioLanguage
    Layout.fillWidth: true
    spacing: 10

    Label {
      id: preferenceLabel
      text: row.subtitles ? qsTr("首选字幕语言") : qsTr("首选音轨语言")
      font.pixelSize: 12
      color: sidebar.quietColor
      Layout.maximumWidth: 144
      wrapMode: Text.Wrap
    }

    MediaCombo {
      objectName: row.subtitles ? "preferredSubtitleLanguage" : "preferredAudioLanguage"
      Accessible.name: preferenceLabel.text
      model: [
        { value: "", label: qsTr("自动") },
        { value: "en", label: qsTr("英语") },
        { value: row.subtitles ? "zh-Hans" : "zh", label: row.subtitles ? qsTr("简体中文") : qsTr("普通话") },
        { value: "zh-Hant", label: qsTr("繁体中文") },
        { value: "yue", label: qsTr("粤语") },
        { value: "ja", label: qsTr("日语") },
        { value: "ko", label: qsTr("韩语") },
        { value: "fr", label: qsTr("法语") },
        { value: "es", label: qsTr("西班牙语") },
        { value: "de", label: qsTr("德语") },
        { value: "it", label: "Italiano" },
        { value: "pt", label: "Português" },
        { value: "ru", label: "Русский" },
        { value: "ar", label: "العربية" },
        { value: "hi", label: "हिन्दी" },
        { value: "th", label: "ไทย" },
        { value: "vi", label: "Tiếng Việt" },
        { value: "id", label: "Bahasa Indonesia" },
        { value: "ms", label: "Bahasa Melayu" },
        { value: "nl", label: "Nederlands" },
        { value: "sv", label: "Svenska" },
        { value: "pl", label: "Polski" },
        { value: "tr", label: "Türkçe" },
        { value: "uk", label: "Українська" },
        { value: "fi", label: "Suomi" },
        { value: "da", label: "Dansk" },
        { value: "no", label: "Norsk" },
        { value: "cs", label: "Čeština" },
        { value: "hu", label: "Magyar" },
        { value: "el", label: "Ελληνικά" },
        { value: "he", label: "עברית" }
      ].filter(choice => row.subtitles || choice.value !== "zh-Hant")
      currentIndex: Math.max(0, model.findIndex(choice => choice.value === row.preference))
      onActivated: {
        if (row.subtitles)
          sidebar.player.preferredSubtitleLanguage = currentValue;
        else
          sidebar.player.preferredAudioLanguage = currentValue;
      }
    }
  }

  component TrackSelector: MediaCombo {
    required property string trackType
    required property string optionKey
    model: sidebar.trackChoices(trackType)
    currentIndex: {
      const selected = String(sidebar.option(optionKey, "auto"));
      return model.findIndex(track => String(track.value) === selected);
    }
    onActivated: sidebar.player.setOption(optionKey, currentValue)
  }

  component MediaCombo: ComboBox {
    id: picker
    Layout.fillWidth: true
    Layout.minimumWidth: 70
    Layout.preferredWidth: 140
    implicitHeight: 31
    textRole: "label"
    valueRole: "value"
    leftPadding: 10
    rightPadding: 27
    contentItem: Label {
      text: picker.displayText
      textFormat: Text.PlainText
      font.pixelSize: 12
      verticalAlignment: Text.AlignVCenter
      elide: Text.ElideMiddle
      color: sidebar.textColor
    }
    delegate: ItemDelegate {
      id: entry
      required property var modelData
      required property int index
      width: ListView.view.width
      implicitHeight: 31
      hoverEnabled: true
      highlighted: picker.highlightedIndex === index
      contentItem: Label {
        text: entry.modelData.label
        textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideMiddle
        font.pixelSize: 12
        color: picker.currentIndex === entry.index ? sidebar.accentColor : sidebar.textColor
      }
      background: Rectangle {
        radius: 5
        color: entry.highlighted || entry.hovered ? "#45507aae" : "transparent"
      }
    }
    popup: Popup {
      onVisibleChanged: sidebar.openSelectors += visible ? 1 : -1
      y: picker.height + 4
      width: picker.width
      padding: 4
      margins: 6
      contentItem: ListView {
        implicitHeight: Math.min(contentHeight, 248, Math.max(90, sidebar.height - 62))
        clip: true
        model: picker.delegateModel
        currentIndex: picker.highlightedIndex
        ScrollBar.vertical: ScrollBar {}
      }
      background: Rectangle {
        radius: 9
        color: "#fa202631"
        border.color: "#55ffffff"
      }
    }

    indicator: PlayerIcon {
      x: picker.mirrored ? picker.padding : picker.width - width - picker.padding
      anchors.verticalCenter: parent.verticalCenter
      glyph: "chevron-down"
      glyphSize: 14
      foreground: sidebar.quietColor
    }

    background: Rectangle {
      radius: 5
      color: picker.hovered ? "#393c47" : "#26040915"
      border.color: picker.visualFocus ? sidebar.accentColor : sidebar.lineColor
    }
  }

  component ColorOption: RowLayout {
    id: setting
    required property string key
    required property string description
    required property color defaultColor
    Layout.fillWidth: true

    Label {
      text: setting.description
      Layout.fillWidth: true
      color: sidebar.quietColor
      font.pixelSize: 12
    }

    Button {
      id: swatch
      objectName: setting.key + "Swatch"
      Accessible.name: setting.description
      implicitWidth: 36
      implicitHeight: 23
      padding: 3
      hoverEnabled: true
      background: Rectangle {
        radius: 5
        color: swatch.hovered ? "#454958" : "#353843"
        border.color: swatch.visualFocus ? sidebar.accentColor : sidebar.lineColor
      }
      contentItem: Rectangle {
        radius: 3
        color: "#889098"

        Rectangle {
          id: swatchColor
          anchors.fill: parent
          radius: 3
          color: sidebar.option(setting.key, setting.defaultColor)
        }
      }
      onClicked: {
        colorDialog.activeSwatch = setting;
        colorDialog.selectedColor = swatchColor.color;
        colorDialog.open();
      }
    }
  }

  component ValueField: RowLayout {
    id: edit
    required property string description
    required property string placeholder
    required property string fieldName
    required property var matching
    property string current: ""
    signal applied(string value)
    Layout.fillWidth: true
    spacing: 5

    function apply() {
      if (!field.acceptableInput)
        return;
      applied(field.text.trim());
      sidebar.forceActiveFocus();
    }

    TextField {
      id: field
      objectName: edit.fieldName
      Accessible.name: edit.description
      Layout.fillWidth: true
      implicitHeight: 29
      placeholderText: edit.placeholder
      selectByMouse: true
      font.pixelSize: 12
      validator: RegularExpressionValidator {
        regularExpression: edit.matching
      }
      onAccepted: edit.apply()

      Binding on text {
        value: edit.current
        when: !field.activeFocus
        restoreMode: Binding.RestoreNone
      }
    }

    ActionButton {
      text: qsTr("应用")
      enabled: field.acceptableInput && field.text !== edit.current
      onClicked: edit.apply()
      focusPolicy: Qt.TabFocus
    }
  }

  component NumericOption: ColumnLayout {
    id: numeric
    required property string key
    required property string description
    property string sliderName: ""
    property real minValue: 0
    property real maxValue: 100
    property real step: 1
    property real defaultValue: 0
    property int digits: 0
    property string suffix: ""
    property real current: Number(sidebar.option(key, defaultValue))
    Layout.fillWidth: true
    spacing: 0

    function apply(value) {
      if (key === "volume")
        sidebar.player.setVolume(value);
      else
        sidebar.player.setOption(key, value);
    }

    RowLayout {
      Layout.fillWidth: true
      spacing: 2

      Label {
        Layout.fillWidth: true
        text: numeric.description
        font.pixelSize: 12
        color: sidebar.quietColor
      }
      TextField {
        id: amount
        Layout.preferredWidth: numeric.digits ? 53 : 42
        implicitHeight: 24
        padding: 2
        horizontalAlignment: Text.AlignHCenter
        Accessible.name: numeric.description
        inputMethodHints: Qt.ImhFormattedNumbersOnly
        font.pixelSize: 12
        validator: DoubleValidator {
          bottom: numeric.minValue
          top: numeric.maxValue
          decimals: numeric.digits
          notation: DoubleValidator.StandardNotation
          locale: "C"
        }
        Binding on text {
          value: (slider.pressed ? slider.value : numeric.current).toFixed(numeric.digits)
          when: !amount.activeFocus
          restoreMode: Binding.RestoreNone
        }
        onAccepted: {
          numeric.apply(Number(text));
          sidebar.forceActiveFocus();
        }
      }
      Label {
        visible: numeric.suffix.length > 0
        text: numeric.suffix
        color: sidebar.quietColor
      }
      PlayerButton {
        glyph: "reset"
        glyphSize: 17
        label: qsTr("重置%1").arg(numeric.description)
        implicitWidth: 26
        implicitHeight: 24
        Layout.leftMargin: 4
        enabled: Math.abs(numeric.current - numeric.defaultValue) > 0.001
        onClicked: numeric.apply(numeric.defaultValue)
      }
    }

    PlayerSlider {
      id: slider
      objectName: numeric.sliderName
      Accessible.name: numeric.description
      Layout.fillWidth: true
      implicitHeight: 20
      handleDiameter: 9
      from: numeric.minValue
      to: numeric.maxValue
      stepSize: numeric.step
      modelValue: numeric.current
      onMoved: numeric.apply(value)
    }
  }
}
