pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs as NativeDialogs
import QtQuick.Layouts
import QtQuick.Window
import Velune.Playback 1.0

ApplicationWindow {
  id: window

  objectName: "mainWindow"
  width: 560
  height: 440
  minimumWidth: 360
  minimumHeight: 240
  visible: true
  title: video.title ? qsTr("%1 — Velune").arg(video.title) : "Velune"
  color: "black"

  palette.window: "#27282e"
  palette.windowText: "#f2f2f4"
  palette.base: "#1c1d22"
  palette.text: "#f2f2f4"
  palette.placeholderText: "#9b9da6"
  palette.button: "#393a42"
  palette.buttonText: "#f2f2f4"
  palette.light: "#5b5c65"
  palette.mid: "#474852"
  palette.dark: "#1c1d22"
  palette.highlight: "#3d8dec"
  palette.highlightedText: "white"

  readonly property bool fullScreen: visibility === Window.FullScreen
  readonly property string operatingSystem: Qt.platform.os === "linux" ? qsTr("Linux")
    : Qt.platform.os === "windows" ? qsTr("Windows") : ""
  // The launcher provides the persistent language preference.
  // qmllint disable unqualified
  readonly property var languageSettings: languageManager
  // qmllint enable unqualified
  readonly property bool dialogVisible: saveDialog.visible || video.hdrOutput.active || playMenu.visible || jumpDialog.visible || inspector.visible || fileDialog.visible || addressDialog.visible || errorDialog.visible || trackDialog.visible || settingsSidebar.colorDialogVisible
  readonly property bool playbackKeys: video.loaded && !dialogVisible && (!(settingsSidebar.activeFocus || playlistPanel.activeFocus) || overlaysHidden) && !cropEditorActive
  readonly property int sidebarWidth: Math.min(width - 16, 360)
  readonly property bool panelOpen: settingsOpen || playlistOpen
  readonly property bool sidebarDocked: width >= sidebarWidth + 376
  readonly property int controlsWidth: width - (panelOpen && sidebarDocked ? sidebarWidth + 12 : 0)
  readonly property bool overlaysHidden: video.loaded && !controlsShown && settingsSidebar.autoHideControls && !dialogVisible && !cropEditorActive
  readonly property int transitionMs: settingsSidebar.hideAnimation === "none" ? 0 : 210
  property bool playlistOpen: false
  property bool miniPlayer: false
  property rect regularGeometry
  property int regularFlags
  property bool regularMaximized
  property bool showRemaining: false

  InputMonitor {
    id: inputMonitor
    onActivity: window.revealControls()
  }

  function toggleMiniPlayer() {
    if (!miniPlayer) {
      leaveFullscreen();
      regularMaximized = visibility === Window.Maximized;
      if (regularMaximized)
        showNormal();
      regularGeometry = Qt.rect(x, y, width, height);
      regularFlags = flags;
      showSettings(false);
      showPlaylist(false);
      miniPlayer = true;
      flags = flags | Qt.WindowStaysOnTopHint;
      width = Math.min(480, Screen.desktopAvailableWidth);
      height = Math.min(Screen.desktopAvailableHeight - 60, Math.max(minimumHeight, width * (sourceHeight || 9) / (sourceWidth || 16)));
    } else {
      miniPlayer = false;
      flags = regularFlags;
      x = regularGeometry.x;
      y = regularGeometry.y;
      width = regularGeometry.width;
      height = regularGeometry.height;
      if (regularMaximized)
        showMaximized();
    }
    revealControls();
  }

  readonly property real playbackSpeed: Number(video.settings.speed || 1)
  readonly property int sourceWidth: Number(video.settings.videoWidth || 0)
  readonly property int sourceHeight: Number(video.settings.videoHeight || 0)
  readonly property real sourcePixelAspect: Number(video.settings.videoPixelAspect || 1)
  readonly property bool canDrawCrop: video.loaded && sourceWidth > 0 && sourceHeight > 0 && (Number(video.settings.videoSourceRotation || 0) + Number(video.settings["video-rotate"] || 0)) % 360 === 0 && String(video.settings["video-aspect-override"]) === "-1" && video.settings.fitMode === "fit" && !video.settings.crop
  property bool settingsOpen: false
  property bool onlineSubtitleFocusPending: false
  property bool cropEditorActive: false
  property bool controlsShown: false
  property bool playbackLayout: false
  property size welcomeSize: Qt.size(560, 440)
  property bool restoreWelcomePending: false
  property bool restoreMaximized: false
  property real unmuteVolume: 100
  property real controlsCenter: 0.5
  property real controlsBottom: 0.1

  function notify(text) {
    notice.text = text;
    noticeTimer.restart();
  }

  function cycleTrack(type, key) {
    const tracks = video.settings.tracks.filter(track => track.type === type);
    if (!tracks.length) return;
    const current = tracks.findIndex(track => track.selected);
    const next = current + 1 === tracks.length && type === "sub" ? null : tracks[(current + 1) % tracks.length];
    video.setOption(key, next ? next.id : "no");
    notify(next ? [next.id, next.title, next.lang, next.codec].filter(Boolean).join(" · ") : qsTr("关闭"));
  }

  function resizeVideo(factor) {
    if (fullScreen || !sourceWidth || !sourceHeight) return;
    if (visibility === Window.Maximized) showNormal();
    const w = sourceWidth * sourcePixelAspect;
    const h = sourceHeight;
    const scale = Math.min(factor, (Screen.desktopAvailableWidth - 32) / w, (Screen.desktopAvailableHeight - 64) / h);
    width = Math.max(minimumWidth, Math.round(w * scale));
    height = Math.max(minimumHeight, Math.round(h * scale));
  }

  function jumpChapter(delta) {
    if (!video.chapters.length)
      return;
    let i = 0;
    while (i + 1 < video.chapters.length && video.chapters[i + 1].time <= video.position + 0.05)
      ++i;
    video.playChapter(Math.max(0, Math.min(video.chapters.length - 1, i + delta)));
  }

  function toggleAB() {
    const oldA = video.extras.loopA;
    const oldB = video.extras.loopB;
    video.extras.toggleAB(video.position);
    if (oldA === video.extras.loopA && oldB === video.extras.loopB)
      return;
    if (video.extras.loopA < 0)
      notify(qsTr("已取消 A–B 循环"));
    else
      notify("A  " + formatTime(video.extras.loopA) + (video.extras.loopB < 0 ? "" : "    B  " + formatTime(video.extras.loopB)));
  }

  function revealControls() {
    if (video.loaded) {
      controlsShown = true;
      hideControls.schedule();
    }
  }

  function enterFullscreen() {
    if (fullScreen)
      return;
    if (miniPlayer)
      toggleMiniPlayer();
    restoreMaximized = visibility === Window.Maximized;
    showFullScreen();
    revealControls();
  }

  function leaveFullscreen() {
    if (!fullScreen)
      return;
    if (restoreMaximized)
      showMaximized();
    else
      showNormal();
    revealControls();
  }

  function showSettings(open, tab = -1) {
    onlineSubtitleFocusPending = false;
    if (tab >= 0)
      settingsSidebar.currentIndex = tab;

    if (open)
      playlistOpen = false;
    settingsOpen = open;
    surface.forceActiveFocus();
    revealControls();
  }

  function showOnlineSubtitles() {
    showSettings(true, 3);
    onlineSubtitleFocusPending = true;
    Qt.callLater(focusOnlineSubtitlesIfReady);
  }

  function focusOnlineSubtitlesIfReady() {
    if (!onlineSubtitleFocusPending || !panel.visible || !panel.enabled)
      return;

    onlineSubtitleFocusPending = false;
    if (settingsOpen && settingsSidebar.currentIndex === 3)
      settingsSidebar.focusOnlineSubtitles();
  }

  function showPlaylist(open) {
    if (open)
      settingsOpen = false;
    playlistOpen = open;
    surface.forceActiveFocus();
    revealControls();
    if (open)
      Qt.callLater(playlistPanel.revealCurrent);
  }

  function closePanel() {
    if (playlistOpen)
      showPlaylist(false);
    else
      showSettings(false);
  }

  function fitWindowToDesktop() {
    if (fullScreen)
      return;

    if (visibility === Window.Maximized)
      showNormal();

    const availableWidth = Screen.desktopAvailableWidth - 32;
    const availableHeight = Screen.desktopAvailableHeight - 64;
    const scale = Math.min(availableWidth / width, availableHeight / height);
    width = Math.max(minimumWidth, Math.round(width * scale));
    height = Math.max(minimumHeight, Math.round(height * scale));
    x = Screen.virtualX + Math.round((Screen.desktopAvailableWidth - width) / 2);
    y = Screen.virtualY + Math.round((Screen.desktopAvailableHeight - height) / 2);
  }

  function startCropEditor() {
    if (!canDrawCrop)
      return;

    showSettings(false);
    cropEditor.origin = Qt.point(0, 0);
    cropEditor.edge = Qt.point(0, 0);
    cropEditorActive = true;
    cropEditor.forceActiveFocus();
  }

  function finishCropEditor(apply) {
    cropEditorActive = false;
    if (apply && cropEditor.hasSelection) {
      const selection = cropEditor.selection;
      video.setCrop(selection.width + "x" + selection.height + "+" + selection.x + "+" + selection.y);
    }
    showSettings(true, 1);
  }

  function changeSpeed(direction) {
    const speeds = [0.03125, 0.0625, 0.125, 0.25, 0.5, 1, 2, 4, 8, 16, 32];
    const speed = playbackSpeed;
    const choices = direction > 0 ? speeds : speeds.slice().reverse();
    const next = (direction > 0 && speed < 1) || (direction < 0 && speed > 1) ? 1 : choices.find(value => direction > 0 ? value > speed : value < speed);

    if (next !== undefined) {
      video.setOption("speed", next);
      if (video.paused)
        video.togglePause();
      revealControls();
    }
  }

  function toggleFullscreen() {
    if (fullScreen)
      leaveFullscreen();
    else
      enterFullscreen();
  }

  function restoreWelcomeSize() {
    if (!restoreWelcomePending || !video.idle || visibility !== Window.Windowed)
      return;

    restoreWelcomePending = false;
    width = welcomeSize.width;
    height = welcomeSize.height;
  }

  function togglePause() {
    video.togglePause();
    revealControls();
  }

  function seekBy(seconds) {
    if (video.duration > 0) {
      video.seek(Math.max(0, Math.min(video.duration, video.position + seconds)));
      revealControls();
    }
  }

  function adjustVolume(delta) {
    video.setVolume(Math.max(0, Math.min(100, video.volume + delta)));
    revealControls();
  }

  function toggleMute() {
    if (video.volume > 0) {
      unmuteVolume = video.volume;
      video.setVolume(0);
    } else {
      video.setVolume(unmuteVolume);
    }
    revealControls();
  }

  function formatTime(seconds) {
    const time = Math.floor(Math.max(0, seconds));
    const hours = Math.floor(time / 3600);
    const minutes = Math.floor(time / 60) % 60;
    const remainder = time % 60;
    const minuteText = hours > 0 && minutes < 10 ? "0" + minutes : minutes;
    return (hours > 0 ? hours + ":" : "") + minuteText + ":" + (remainder < 10 ? "0" : "") + remainder;
  }

  // Keep video in its native encoding. Only UI layers need conversion from sRGB.
  Component {
    id: hdrEffect
    ShaderEffect {
      property var source
      fragmentShader: "qrc:/velune/shaders/hdr-ui.frag.qsb"
    }
  }

  // qmllint disable unqualified
  Component.onCompleted: {
    const popupLayer = Overlay.overlay.layer;
    popupLayer.effect = hdrEffect;
    popupLayer.enabled = Qt.binding(function() { return video.hdrOutput.embeddedActive; });
    if (typeof initialUrls !== "undefined" && initialUrls.length > 0)
      video.openFiles(initialUrls, false);
    else if (typeof initialUrl !== "undefined" && String(initialUrl).length > 0)
      video.open(initialUrl);
  }
  // qmllint enable unqualified

  onDialogVisibleChanged: {
    if (!dialogVisible)
      revealControls();
  }

  onVisibilityChanged: restoreWelcomeSize()

  NativeDialogs.FileDialog {
    id: saveDialog
    fileMode: NativeDialogs.FileDialog.SaveFile
    title: qsTr("保存播放列表…")
    defaultSuffix: "m3u8"
    nameFilters: ["M3U8 (*.m3u8 *.m3u)"]
    onAccepted: window.notify(video.savePlaylist(selectedFile) ? qsTr("播放列表已保存") : qsTr("无法保存播放列表"))
  }

  NativeDialogs.FileDialog {
    id: fileDialog
    objectName: "fileDialog"
    title: qsTr("打开文件")
    acceptLabel: qsTr("打开")
    rejectLabel: qsTr("取消")
    fileMode: NativeDialogs.FileDialog.OpenFiles
    property bool appendMode: false
    onAccepted: {
      video.openUrls(selectedFiles, appendMode);
      appendMode = false;
    }
    onRejected: appendMode = false
  }

  NativeDialogs.FileDialog {
    id: trackDialog
    property string trackType: "subtitle"
    title: trackType === "audio" ? qsTr("载入外部音轨") : qsTr("载入外部字幕")
    acceptLabel: qsTr("载入")
    rejectLabel: qsTr("取消")
    onAccepted: video.addTrack(selectedFile, trackType)
  }

  Dialog {
    id: addressDialog
    property bool appendMode: false
    onRejected: appendMode = false
    objectName: "addressDialog"
    anchors.centerIn: parent
    width: Math.min(420, parent.width - 32)
    title: qsTr("打开链接")
    modal: true

    onOpened: {
      addressField.forceActiveFocus();
      addressField.selectAll();
    }
    onAccepted: {
      const address = addressField.text.replace(/^\s+/, "");
      const source = /^smb:\/\//i.test(address) ? address : address.trim();
      video.openFiles([source], appendMode);
      appendMode = false;
    }

    contentItem: TextField {
      id: addressField
      objectName: "addressField"
      placeholderText: qsTr("输入媒体链接")
      inputMethodHints: Qt.ImhUrlCharactersOnly
      selectByMouse: true
      Accessible.name: qsTr("媒体链接")
      validator: RegularExpressionValidator {
        regularExpression: /\s*[A-Za-z][A-Za-z0-9+.-]*:.+/
      }
      onAccepted: addressDialog.accept()
    }

    footer: DialogButtonBox {
      Button {
        text: qsTr("取消")
        DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
      }
      Button {
        text: qsTr("打开")
        enabled: addressField.acceptableInput
        DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
      }
    }
  }

  Dialog {
    id: errorDialog
    objectName: "errorDialog"
    anchors.centerIn: parent
    width: Math.min(460, parent.width - 32)
    title: qsTr("无法播放媒体")
    modal: true

    contentItem: Label {
      text: video.errorMessage
      textFormat: Text.PlainText
      wrapMode: Text.Wrap
    }

    footer: DialogButtonBox {
      Button {
        text: qsTr("确定")
        DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
      }
    }
  }

  VideoItem {
    id: video
    objectName: "video"
    width: window.width
    height: parent.height

    onLoadedChanged: {
      if (!video.loaded) {
        window.cropEditorActive = false;
        hideControls.stop();
        return;
      }

      if (!window.playbackLayout) {
        window.playbackLayout = true;
        if (window.visibility === Window.Windowed) {
          if (!window.restoreWelcomePending)
            window.welcomeSize = Qt.size(window.width, window.height);
          const newWidth = Math.min(960, window.Screen.desktopAvailableWidth - 48);
          const newHeight = Math.min(540, window.Screen.desktopAvailableHeight - 48);
          window.width = Math.max(window.width, newWidth);
          window.height = Math.max(window.height, newHeight);
        }
        surface.forceActiveFocus();
        window.revealControls();
      } else if (window.controlsShown) {
        hideControls.schedule();
      }
    }

    onIdleChanged: {
      if (!video.idle || !window.playbackLayout)
        return;

      window.playbackLayout = false;
      window.controlsShown = false;
      window.restoreWelcomePending = true;
      window.closePanel();
      if (window.miniPlayer)
        window.toggleMiniPlayer();
      window.leaveFullscreen();
      window.restoreWelcomeSize();
    }

    onErrorMessageChanged: {
      if (video.errorMessage.length > 0)
        errorDialog.open();
      else
        errorDialog.close();
    }
  }

  Rectangle {
    id: welcome
    layer.enabled: video.hdrOutput.embeddedActive
    layer.effect: hdrEffect
    objectName: "welcome"
    anchors.fill: parent
    visible: video.idle

    gradient: Gradient {
      GradientStop {
        position: 0
        color: "#24252b"
      }
      GradientStop {
        position: 1
        color: "#2e2f36"
      }
    }

    Image {
      id: appIcon
      x: 26
      y: 48
      width: 68
      height: 68
      source: "velune.svg"
      sourceSize: Qt.size(Math.round(width * Screen.devicePixelRatio), Math.round(height * Screen.devicePixelRatio))
      fillMode: Image.PreserveAspectFit
      onStatusChanged: {
        if (status === Image.Error && String(source).endsWith("/velune.svg"))
          source = "velune.png";
      }
    }

    Column {
      id: welcomeIdentity
      anchors.left: appIcon.right
      anchors.leftMargin: 12
      anchors.verticalCenter: appIcon.verticalCenter
      spacing: 4

      Label {
        text: "Velune"
        font.pixelSize: 20
        font.bold: true
      }

      Label {
        text: window.operatingSystem && Qt.application.version
          ? qsTr("%1 · %2").arg(window.operatingSystem).arg(Qt.application.version)
          : window.operatingSystem || Qt.application.version
        color: "#acadb6"
        font.pixelSize: 13
      }
    }

    RowLayout {
      id: welcomeActions
      anchors.right: parent.right
      anchors.rightMargin: 32
      anchors.top: parent.top
      anchors.topMargin: welcomeActions.x >= welcomeIdentity.x + welcomeIdentity.width + 20 ? 64 : 132
      spacing: 12

      WelcomeButton {
        objectName: "openFileButton"
        text: qsTr("打开文件…")
        onClicked: fileDialog.open()
      }

      WelcomeButton {
        objectName: "openUrlButton"
        text: qsTr("打开链接…")
        onClicked: addressDialog.open()
      }
    }

    WelcomeButton {
      visible: video.playlist.length > 0
      anchors.bottom: parent.bottom
      anchors.left: parent.left
      anchors.bottomMargin: 25
      anchors.leftMargin: 24
      text: qsTr("播放列表")
      onClicked: {
        video.playIndex(0);
        window.showPlaylist(true);
      }
    }

    LanguagePicker {
      objectName: "welcomeLanguagePicker"
      anchors.right: parent.right
      anchors.bottom: parent.bottom
      anchors.rightMargin: 32
      anchors.bottomMargin: 24
      width: Math.min(implicitWidth, parent.width - 64)
      opensUpward: true
      manager: window.languageSettings
    }
  }

  Item {
    id: surface
    width: window.width
    height: parent.height
    visible: video.loaded && !window.cropEditorActive

    function isMediaTap(eventPoint) {
      return !osc.enabled || !osc.contains(osc.mapFromItem(null, eventPoint.scenePosition));
    }

    HoverHandler {
      cursorShape: window.overlaysHidden ? Qt.BlankCursor : Qt.ArrowCursor
    }

    TapHandler {
      acceptedButtons: Qt.LeftButton
      exclusiveSignals: TapHandler.SingleTap | TapHandler.DoubleTap
      onSingleTapped: function (eventPoint) {
        if (surface.isMediaTap(eventPoint)) {
          if (window.panelOpen) {
            window.closePanel();
            return;
          }
          surface.forceActiveFocus();
          if (settingsSidebar.autoHideControls)
            window.controlsShown = false;
        }
      }
      onDoubleTapped: function (eventPoint) {
        if (surface.isMediaTap(eventPoint))
          window.toggleFullscreen();
      }
    }

    TapHandler {
      acceptedButtons: Qt.RightButton
      onTapped: function (eventPoint) {
        if (surface.isMediaTap(eventPoint))
          window.togglePause();
      }
    }

    WheelHandler {
      acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
      target: null
      onWheel: function (event) {
        if (Math.abs(event.angleDelta.x) > Math.abs(event.angleDelta.y))
          window.seekBy(event.angleDelta.x / 24);
        else if (event.angleDelta.y !== 0)
          window.adjustVolume(event.angleDelta.y / 24);
      }
    }
  }

  DropArea {
    id: dropArea
    anchors.fill: parent
    enabled: !window.dialogVisible && !window.cropEditorActive
    readonly property string kdeUrlMimeType: "application/x-kde4-urilist"

    function mediaDropAction(event) {
      if (event.supportedActions & Qt.CopyAction)
        return Qt.CopyAction;
      if (event.supportedActions & Qt.LinkAction)
        return Qt.LinkAction;
      return Qt.IgnoreAction;
    }

    function acceptMediaDrag(drag) {
      const action = mediaDropAction(drag);
      if (action !== Qt.IgnoreAction)
        drag.accept(action);
      else
        drag.accepted = false;
    }

    onEntered: function (drag) {
      const formats = drag.formats;
      if (formats.includes("text/uri-list") || formats.includes(kdeUrlMimeType))
        acceptMediaDrag(drag);
      else
        drag.accepted = false;
    }
    onPositionChanged: function (drag) { acceptMediaDrag(drag); }
    onDropped: function (drop) {
      drop.accepted = false;
      const action = mediaDropAction(drop);
      if (action === Qt.IgnoreAction)
        return;

      const urls = drop.hasUrls ? drop.urls : [];
      if (urls.length > 0) {
        if (video.openUrls(urls, window.playlistOpen))
          drop.accept(action);
      } else if (drop.formats.includes(kdeUrlMimeType)
                 && video.openKdeUrls(drop.getDataAsArrayBuffer(kdeUrlMimeType), window.playlistOpen)) {
        drop.accept(action);
      }
    }
  }

  Rectangle {
    anchors.fill: parent
    anchors.margins: 4
    layer.enabled: video.hdrOutput.embeddedActive
    layer.effect: hdrEffect
    visible: dropArea.containsDrag
    color: "#233f8eff"
    border.color: "#6ca9ff"
    border.width: 2
    radius: 8
  }

  Item {
    id: osc
    layer.enabled: video.hdrOutput.embeddedActive
    layer.effect: hdrEffect
    objectName: "playbackControls"
    width: settingsSidebar.floatingControls ? Math.min(580, window.controlsWidth - 24) : window.controlsWidth
    height: 70
    x: settingsSidebar.floatingControls ? Math.max(10, Math.min(window.controlsWidth - width - 10, window.controlsWidth * window.controlsCenter - width / 2)) : 0
    y: settingsSidebar.floatingControls ? Math.max(10, parent.height - height - Math.max(10, parent.height * window.controlsBottom)) : parent.height - height
    readonly property bool available: video.loaded && !window.cropEditorActive && (!window.panelOpen || window.sidebarDocked)
    opacity: available && !window.overlaysHidden ? 1 : 0
    visible: video.loaded && opacity > 0
    enabled: available && !window.overlaysHidden
    HoverHandler {
      id: controlsHover
      acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    }
    Behavior on opacity {
      NumberAnimation { duration: window.transitionMs; easing.type: Easing.OutCubic }
    }
    transform: Translate {
      y: settingsSidebar.hideAnimation === "slide" ? (1 - osc.opacity) * 38 : 0
    }

    GlassSurface {
      anchors.fill: parent
      video: video
      sampleX: osc.x
      sampleY: osc.y
      radius: settingsSidebar.floatingControls ? 21 : 0
    }

    Item {
      anchors.fill: parent

      DragHandler {
        id: moveControls
        enabled: settingsSidebar.floatingControls
        target: null
        property real startCenter
        property real startBottom

        onActiveChanged: {
          if (active) {
            startCenter = osc.x + osc.width / 2;
            startBottom = window.height - osc.y - osc.height;
          } else {
            window.revealControls();
          }
        }

        onActiveTranslationChanged: {
          if (!active)
            return;
          const center = startCenter + activeTranslation.x;
          window.controlsCenter = Math.abs(center - window.controlsWidth / 2) <= 5 ? 0.5 : Math.max(0, Math.min(1, center / window.controlsWidth));
          window.controlsBottom = Math.max(10, Math.min(window.height - osc.height - 10, startBottom - activeTranslation.y)) / window.height;
        }
      }
    }

    Item {
      id: controlRow
      anchors.top: parent.top
      anchors.topMargin: 9
      anchors.left: parent.left
      anchors.right: parent.right
      anchors.margins: 10
      height: 31

      RowLayout {
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        spacing: 1

        PlayerButton {
          objectName: "muteButton"
          label: video.volume > 0 ? qsTr("静音") : qsTr("取消静音")
          glyph: video.volume > 0 ? "volume" : "muted"
          glyphSize: 17
          onClicked: window.toggleMute()
        }

        PlayerSlider {
          id: volumeSlider
          objectName: "volumeSlider"
          Accessible.name: qsTr("音量")
          Layout.preferredWidth: osc.width < 430 ? 42 : 70
          modelValue: video.volume
          to: 100
          stepSize: 5
          handleDiameter: 9
          onMoved: {
            video.setVolume(value);
            window.revealControls();
          }
        }
      }

      Row {
        id: transportControls
        anchors.centerIn: parent
        spacing: osc.width < 470 ? 8 : 12

        PlayerButton {
          objectName: "previousButton"
          visible: video.playlist.length > 1 && osc.width >= 470
          width: 22
          height: 24
          label: qsTr("上一项")
          glyph: "previous"
          onClicked: video.previousItem()
        }

        PlayerButton {
          objectName: "slowerButton"
          width: 24
          height: 24
          label: qsTr("减慢播放速度")
          glyph: "backward"
          onClicked: window.changeSpeed(-1)
        }

        PlayerButton {
          objectName: "playPauseButton"
          width: 24
          height: 24
          label: video.paused ? qsTr("播放") : qsTr("暂停")
          glyph: video.paused ? "play" : "pause"
          glyphSize: 24
          onClicked: window.togglePause()
        }

        PlayerButton {
          objectName: "fasterButton"
          width: 24
          height: 24
          label: qsTr("加快播放速度")
          glyph: "forward"
          onClicked: window.changeSpeed(1)
        }
        PlayerButton {
          objectName: "nextButton"
          visible: video.playlist.length > 1 && osc.width >= 470
          width: 22
          height: 24
          label: qsTr("下一项")
          glyph: "next"
          onClicked: video.nextItem()
        }
      }

      Label {
        anchors.right: transportControls.left
        anchors.rightMargin: 7
        anchors.verticalCenter: parent.verticalCenter
        visible: osc.width >= 470 && video.playlist.length <= 1 && window.playbackSpeed < 1
        text: Number(window.playbackSpeed.toPrecision(3)) + "×"
        font.pixelSize: 10
        color: "#c2c5cf"
      }

      Label {
        anchors.left: transportControls.right
        anchors.leftMargin: 7
        anchors.verticalCenter: parent.verticalCenter
        visible: osc.width >= 470 && video.playlist.length <= 1 && window.playbackSpeed > 1
        text: Number(window.playbackSpeed.toPrecision(3)) + "×"
        font.pixelSize: 10
        color: "#c2c5cf"
      }

      Row {
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: 4

        PlayerButton {
          objectName: "playbackOpenFileButton"
          visible: osc.width >= 570
          width: 24
          height: 24
          label: qsTr("打开文件")
          glyph: "file"
          glyphSize: 17
          onClicked: fileDialog.open()
        }

        PlayerButton {
          id: moreButton
          objectName: "moreButton"
          width: 24
          height: 24
          glyph: "more"
          label: qsTr("更多播放操作")
          checked: playMenu.visible || video.extras.loopA >= 0
          onClicked: playMenu.popup(moreButton, moreButton.width - playMenu.width, -playMenu.height - 8)
        }

        PlayerButton {
          objectName: "pipButton"
          visible: osc.width >= 460 || window.miniPlayer
          width: 24
          height: 24
          label: window.miniPlayer ? qsTr("退出画中画") : qsTr("画中画")
          glyph: window.miniPlayer ? "pip-exit" : "pip"
          onClicked: window.toggleMiniPlayer()
        }

        PlayerButton {
          objectName: "fullscreenButton"
          visible: !window.miniPlayer && osc.width >= 395
          width: 24
          height: 24
          label: window.fullScreen ? qsTr("退出全屏") : qsTr("进入全屏")
          glyph: window.fullScreen ? "windowed" : "fullscreen"
          glyphSize: 18
          onClicked: window.toggleFullscreen()
        }

        PlayerButton {
          objectName: "playlistButton"
          width: 24
          height: 24
          label: qsTr("播放列表")
          glyph: "playlist"
          checked: window.playlistOpen
          onClicked: window.showPlaylist(!window.playlistOpen)
        }

        PlayerButton {
          objectName: "settingsButton"
          width: 24
          height: 24
          label: qsTr("播放设置")
          glyph: window.settingsOpen ? "gear-filled" : "gear"
          glyphSize: 20
          checked: window.settingsOpen
          onClicked: window.showSettings(!window.settingsOpen)
        }
      }
    }

    RowLayout {
      anchors.left: parent.left
      anchors.right: parent.right
      anchors.bottom: parent.bottom
      anchors.leftMargin: 12
      anchors.rightMargin: 12
      anchors.bottomMargin: 5
      spacing: 3

      Label {
        Layout.minimumWidth: 34
        text: window.formatTime(seekSlider.pressed ? seekSlider.value : video.position)
        font.family: "monospace"
        font.pixelSize: 11
        color: "#ededf1"
      }

      PlayerSlider {
        id: seekSlider
        objectName: "seekSlider"
        Accessible.name: qsTr("播放进度")
        Layout.fillWidth: true
        modelValue: video.position
        markers: video.chapters
        bufferedUntil: video.bufferedUntil
        Repeater {
          model: [video.extras.loopA, video.extras.loopB]
          Rectangle {
            required property real modelData
            visible: modelData >= 0 && video.duration > 0
            x: seekSlider.leftPadding + Math.round(seekSlider.availableWidth * modelData / seekSlider.to) - 1
            anchors.verticalCenter: parent.verticalCenter
            width: 3
            height: 15
            radius: 1.5
            color: "#70e2ff"
            z: 3
          }
        }
        HoverHandler { id: timelineHover }
        Rectangle {
          readonly property real fraction: Math.min(1, Math.max(0, (timelineHover.point.position.x - seekSlider.leftPadding) / Math.max(1, seekSlider.availableWidth)))
          visible: timelineHover.hovered && !seekSlider.pressed && seekSlider.enabled && osc.visible
          x: Math.max(0, Math.min(seekSlider.width - width, timelineHover.point.position.x - width / 2))
          readonly property var entry: video.playlist[video.playlistIndex]
          readonly property string media: visible && entry ? (entry.previewPath || entry.path) : ""
          readonly property int second: Math.max(0, Math.floor(Math.min(video.duration - 0.1, fraction * video.duration)))
          onMediaChanged: preview.request(media, second)
          onSecondChanged: if (media) preview.request(media, second)
          y: osc.y > height + 10 ? -height - 52 : seekSlider.height + 6
          width: Math.min(seekSlider.width, Math.max(preview.height ? 188 : 0, hoverLabel.implicitWidth + 20))
          height: 26 + (preview.height ? preview.height + 6 : 0)
          SeekPreview {
            id: preview
            anchors.top: parent.top
            anchors.topMargin: 6
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(176, parent.width - 12)
            height: Math.min(implicitHeight, Math.max(0, Math.max(osc.y, window.height - osc.y - osc.height) - 50))
          }
          radius: 13
          color: "#eb151925"
          border.color: "#44ffffff"
          Label {
            id: hoverLabel
            horizontalAlignment: Text.AlignHCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 5
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width - 18
            font.pixelSize: 12
            elide: Text.ElideRight
            textFormat: Text.PlainText
            text: {
              const time = parent.fraction * video.duration;
              let chapter = "";
              for (const entry of video.chapters) {
                if (entry.time > time) break;
                chapter = entry.title;
              }
              return window.formatTime(time) + (chapter ? "   " + chapter : "");
            }
          }
        }
        to: video.duration > 0 ? video.duration : 1
        enabled: video.duration > 0
        stepSize: 1
        onMoved: {
          video.seek(value);
          window.revealControls();
        }
      }

      Label {
        Layout.minimumWidth: 34
        horizontalAlignment: Text.AlignRight
        text: video.duration <= 0 ? "–:––" : window.showRemaining ? "−" + window.formatTime(video.duration - video.position) : window.formatTime(video.duration)
        TapHandler { onTapped: window.showRemaining = !window.showRemaining }
        font.family: "monospace"
        font.pixelSize: 11
        color: "#ededf1"
      }
    }
  }

  Item {
    id: panel
    layer.enabled: video.hdrOutput.embeddedActive
    layer.effect: hdrEffect
    width: window.sidebarWidth
    height: parent.height - 16
    x: parent.width - width - 8
    y: 8
    opacity: video.loaded && window.panelOpen && !window.overlaysHidden && !window.cropEditorActive ? 1 : 0
    visible: opacity > 0
    enabled: video.loaded && window.panelOpen && !window.overlaysHidden && !window.cropEditorActive
    onVisibleChanged: {
      if (visible && window.onlineSubtitleFocusPending)
        Qt.callLater(window.focusOnlineSubtitlesIfReady);
    }
    HoverHandler {
      id: panelHover
      acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    }
    Behavior on opacity {
      NumberAnimation { duration: window.transitionMs; easing.type: Easing.OutCubic }
    }
    transform: Translate {
      x: settingsSidebar.hideAnimation === "slide" ? (1 - panel.opacity) * 48 : 0
    }
    GlassSurface {
      anchors.fill: parent
      video: video
      sampleX: panel.x
      sampleY: panel.y
      panel: true
    }
    MouseArea {
      anchors.fill: parent
      acceptedButtons: Qt.AllButtons
      onWheel: event => event.accepted = true
    }
    PlaybackSettings {
      id: settingsSidebar
      objectName: "settingsSidebar"
      anchors.fill: parent
      visible: window.settingsOpen
      player: video
      settingsFile: inputMonitor.settingsFile
      languageSettings: window.languageSettings
      canFitWindow: !window.fullScreen
      canDrawCrop: window.canDrawCrop
      onCloseRequested: window.showSettings(false)
      onFitWindowRequested: window.fitWindowToDesktop()
      onDrawCropRequested: window.startCropEditor()
      onLoadTrackRequested: trackType => {
        trackDialog.trackType = trackType;
        trackDialog.open();
      }
      onAutoHideControlsChanged: window.revealControls()
      onHideDelayChanged: window.revealControls()
    }
    PlaylistPanel {
      id: playlistPanel
      anchors.fill: parent
      visible: window.playlistOpen
      player: video
      onCloseRequested: window.showPlaylist(false)
      onSaveRequested: saveDialog.open()
      onAddFilesRequested: {
        fileDialog.appendMode = true;
        fileDialog.open();
      }
      onAddUrlRequested: {
        addressDialog.appendMode = true;
        addressDialog.open();
      }
      onSeekRequested: seconds => video.seek(seconds)
    }
  }

  Item {
    id: cropEditor
    layer.enabled: video.hdrOutput.embeddedActive
    layer.effect: hdrEffect
    objectName: "cropEditor"
    anchors.fill: parent
    visible: window.cropEditorActive
    property point origin
    property point edge
    readonly property rect selection: Qt.rect(Math.min(origin.x, edge.x), Math.min(origin.y, edge.y), Math.abs(edge.x - origin.x), Math.abs(edge.y - origin.y))
    readonly property bool hasSelection: selection.width >= 2 && selection.height >= 2
    readonly property rect imageRect: {
      const aspect = window.sourceWidth * window.sourcePixelAspect / Math.max(1, window.sourceHeight);
      if (aspect <= 0)
        return Qt.rect(0, 0, 0, 0);
      const imageWidth = Math.min(width, height * aspect);
      const imageHeight = imageWidth / aspect;
      return Qt.rect((width - imageWidth) / 2, (height - imageHeight) / 2, imageWidth, imageHeight);
    }

    function sourcePoint(x, y) {
      const fx = Math.max(0, Math.min(1, (x - imageRect.x) / imageRect.width));
      const fy = Math.max(0, Math.min(1, (y - imageRect.y) / imageRect.height));
      return Qt.point(Math.round(fx * window.sourceWidth), Math.round(fy * window.sourceHeight));
    }

    Rectangle {
      anchors.fill: parent
      color: "#40000000"
    }

    Rectangle {
      readonly property rect imageRect: cropEditor.imageRect
      readonly property rect selection: cropEditor.selection
      x: imageRect.x + imageRect.width * selection.x / Math.max(1, window.sourceWidth)
      y: imageRect.y + imageRect.height * selection.y / Math.max(1, window.sourceHeight)
      width: imageRect.width * selection.width / Math.max(1, window.sourceWidth)
      height: imageRect.height * selection.height / Math.max(1, window.sourceHeight)
      visible: cropEditor.hasSelection
      color: "#20439eff"
      border.color: "#b7d7ff"
      border.width: 2
    }

    MouseArea {
      anchors.fill: parent
      cursorShape: Qt.CrossCursor
      onPressed: function (event) {
        cropEditor.origin = cropEditor.sourcePoint(event.x, event.y);
        cropEditor.edge = cropEditor.origin;
      }
      onPositionChanged: function (event) {
        if (pressed)
          cropEditor.edge = cropEditor.sourcePoint(event.x, event.y);
      }
    }

    Rectangle {
      anchors.top: parent.top
      anchors.topMargin: 16
      anchors.horizontalCenter: parent.horizontalCenter
      width: cropHint.implicitWidth + 24
      height: 34
      radius: 7
      color: "#e022242c"

      Label {
        id: cropHint
        anchors.centerIn: parent
        text: cropEditor.hasSelection ? cropEditor.selection.width + " × " + cropEditor.selection.height : qsTr("拖动框选裁剪区域")
        color: "#f2f3f6"
      }
    }

    Row {
      anchors.horizontalCenter: parent.horizontalCenter
      anchors.bottom: parent.bottom
      anchors.bottomMargin: 16
      spacing: 8

      WelcomeButton {
        text: qsTr("取消")
        onClicked: window.finishCropEditor(false)
      }

      WelcomeButton {
        objectName: "applyDrawnCropButton"
        text: qsTr("应用裁剪")
        enabled: cropEditor.hasSelection
        onClicked: window.finishCropEditor(true)
      }
    }
  }

  Connections {
    target: video.extras
    function onMessage(text) { window.notify(text); }
  }
  Connections {
    target: video.hdrOutput
    function onMessage(text) { window.notify(text); }
  }
  BusyIndicator {
    layer.enabled: video.hdrOutput.embeddedActive
    layer.effect: hdrEffect
    anchors.centerIn: parent
    running: video.buffering || (!video.loaded && !video.idle && !window.dialogVisible)
    visible: running
  }
  Timer { id: noticeTimer; interval: 2400 }
  Rectangle {
    layer.enabled: video.hdrOutput.embeddedActive
    layer.effect: hdrEffect
    visible: noticeTimer.running && video.loaded
    x: 14
    y: 14
    width: Math.min(window.width - 28, notice.implicitWidth + 28)
    height: notice.height + 16
    color: "#d9171d29"
    border.color: "#42ffffff"
    radius: 14
    Label {
      id: notice
      anchors.centerIn: parent
      width: parent.width - 28
      wrapMode: Text.WrapAnywhere
      textFormat: Text.PlainText
      font.pixelSize: 13
    }
  }

  Menu {
    id: playMenu
    objectName: "playbackMenu"
    width: Math.min(window.width - 20, 290)
    height: Math.min(implicitHeight, window.height - 16)
    margins: 8
    padding: 6
    background: Rectangle { radius: 14; color: "#f11a202c"; border.color: "#48ffffff" }
    MenuItem { text: qsTr("打开文件…") + "    Ctrl+O"; onTriggered: fileDialog.open() }
    MenuItem { text: qsTr("跳转到时间…") + "    Ctrl+J"; onTriggered: jumpDialog.open() }
    MenuItem {
      text: (video.extras.loopA < 0 ? qsTr("设置循环起点 A") : video.extras.loopB < 0 ? qsTr("设置循环终点 B") : qsTr("取消 A–B 循环")) + "    Ctrl+L"
      onTriggered: window.toggleAB()
    }
    MenuItem { text: qsTr("上一帧") + "    Alt+←"; onTriggered: video.extras.stepFrame(true) }
    MenuItem { text: qsTr("下一帧") + "    Alt+→"; onTriggered: video.extras.stepFrame(false) }
    MenuSeparator {}
    MenuItem { text: qsTr("截图") + "    Ctrl+S"; onTriggered: video.extras.screenshot() }
    MenuItem { text: qsTr("媒体信息") + "    Ctrl+I"; onTriggered: inspector.open() }
    MenuItem { text: qsTr("字幕") + "    Ctrl+Shift+S"; onTriggered: window.showSettings(true, 3) }
    MenuItem { text: qsTr("在线字幕") + "    Ctrl+Shift+F"; onTriggered: window.showOnlineSubtitles() }
    MenuItem { text: (window.miniPlayer ? qsTr("退出画中画") : qsTr("画中画")) + "    Ctrl+Shift+P"; onTriggered: window.toggleMiniPlayer() }
    MenuItem { text: (window.fullScreen ? qsTr("退出全屏") : qsTr("进入全屏")) + "    F"; onTriggered: window.toggleFullscreen() }
  }

  Dialog {
    visible: video.hdrOutput.active
    anchors.centerIn: parent
    title: qsTr("原生视频输出")
    modal: true
    closePolicy: Popup.NoAutoClose
    width: Math.min(345, window.width - 20)
    contentItem: Label {
      text: qsTr("输出传递函数 · %1").arg(video.hdrOutput.transfer.toUpperCase() || "…")
      wrapMode: Text.Wrap
    }
    footer: DialogButtonBox {
      Button { text: qsTr("返回内嵌播放"); onClicked: video.hdrOutput.close() }
    }
  }

  Dialog {
    id: jumpDialog
    objectName: "jumpDialog"
    anchors.centerIn: parent
    width: Math.min(320, window.width - 28)
    title: qsTr("跳转到时间…")
    modal: true
    onOpened: {
      jumpText.text = window.formatTime(video.position);
      jumpText.forceActiveFocus();
      jumpText.selectAll();
    }
    onAccepted: video.seek(Math.min(video.duration, jumpText.seconds))
    contentItem: TextField {
      id: jumpText
      readonly property real seconds: text.split(":").reduce((total, part) => total * 60 + Number(part), 0)
      placeholderText: "hh:mm:ss"
      validator: RegularExpressionValidator { regularExpression: /[0-9]{1,7}(:[0-5]?[0-9]){0,2}(\.[0-9]+)?/ }
      onAccepted: jumpDialog.accept()
    }
    footer: DialogButtonBox {
      Button { text: qsTr("取消"); DialogButtonBox.buttonRole: DialogButtonBox.RejectRole }
      Button { text: qsTr("确定"); enabled: jumpText.acceptableInput && video.duration > 0; DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
  }

  Dialog {
    id: inspector
    objectName: "mediaInspector"
    anchors.centerIn: parent
    width: Math.min(410, window.width - 28)
    title: qsTr("媒体信息")
    modal: true
    property var stats: ({})
    onOpened: stats = video.extras.info()
    Timer {
      running: inspector.visible
      repeat: true
      interval: 1000
      onTriggered: inspector.stats = video.extras.info()
    }
    background: Rectangle { radius: 16; color: "#ed161b26"; border.color: "#48ffffff" }
    contentItem: ColumnLayout {
      spacing: 8
      Label {
        Layout.fillWidth: true
        text: video.title
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        font.bold: true
      }
      Repeater {
        model: [
          [qsTr("视频"), [inspector.stats.videoCodec, inspector.stats.width ? inspector.stats.width + " × " + inspector.stats.height : "", inspector.stats.fps ? inspector.stats.fps.toFixed(2) + " fps" : ""].filter(Boolean).join(" · ")],
          [qsTr("音频"), inspector.stats.audioCodec || "—"],
          [qsTr("视频码率"), inspector.stats.videoBitrate ? (inspector.stats.videoBitrate / 1000000).toFixed(2) + " Mb/s" : "—"],
          [qsTr("音频码率"), inspector.stats.audioBitrate ? Math.round(inspector.stats.audioBitrate / 1000) + " kb/s" : "—"],
          [qsTr("解码"), !inspector.stats.width ? "—" : !inspector.stats.hwdec || inspector.stats.hwdec === "no" ? qsTr("软件解码") : inspector.stats.hwdec.toUpperCase()],
          [qsTr("动态范围"), video.settings.hdrSource === "sdr" ? "SDR" : "HDR " + String(video.settings.hdrSource).toUpperCase()]
        ]
        RowLayout {
          required property var modelData
          Layout.fillWidth: true
          Label { text: parent.modelData[0]; color: "#bdc9d7"; font.pixelSize: 12 }
          Label { text: parent.modelData[1] || "—"; Layout.fillWidth: true; horizontalAlignment: Text.AlignRight; elide: Text.ElideRight; font.pixelSize: 12 }
        }
      }
    }
    footer: DialogButtonBox {
      Button { text: qsTr("确定"); DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole }
    }
  }

  Shortcut { sequence: "Ctrl+Alt+A"; enabled: window.playbackKeys; onActivated: window.cycleTrack("audio", "aid") }
  Shortcut { sequence: "Ctrl+Alt+V"; enabled: window.playbackKeys; onActivated: window.cycleTrack("video", "vid") }
  Shortcut { sequence: "Ctrl+Alt+S"; enabled: window.playbackKeys; onActivated: window.cycleTrack("sub", "sid") }
  Shortcut { sequence: "Shift+Left"; enabled: window.playbackKeys; onActivated: video.seekSubtitle(true) }
  Shortcut { sequence: "Shift+Right"; enabled: window.playbackKeys; onActivated: video.seekSubtitle(false) }
  Shortcut { sequence: "Ctrl+0"; enabled: window.playbackKeys; onActivated: window.resizeVideo(0.5) }
  Shortcut { sequence: "Ctrl+1"; enabled: window.playbackKeys; onActivated: window.resizeVideo(1) }
  Shortcut { sequence: "Ctrl+2"; enabled: window.playbackKeys; onActivated: window.resizeVideo(2) }
  Shortcut { sequence: "Alt+Up"; enabled: window.playbackKeys; onActivated: window.adjustVolume(1) }
  Shortcut { sequence: "Alt+Down"; enabled: window.playbackKeys; onActivated: window.adjustVolume(-1) }
  Shortcut { sequence: "Ctrl+I"; enabled: window.playbackKeys; onActivated: inspector.open() }
  Shortcut { sequence: "Ctrl+J"; enabled: window.playbackKeys; onActivated: jumpDialog.open() }
  Shortcut { sequence: "Ctrl+L"; enabled: window.playbackKeys; onActivated: window.toggleAB() }
  Shortcut { sequence: "Ctrl+S"; enabled: window.playbackKeys; onActivated: video.extras.screenshot() }
  Shortcut { sequences: ["Alt+Left", ","]; enabled: window.playbackKeys; onActivated: video.extras.stepFrame(true) }
  Shortcut { sequences: ["Alt+Right", "."]; enabled: window.playbackKeys; onActivated: video.extras.stepFrame(false) }
  Shortcut { sequence: "Ctrl+Shift+C"; enabled: window.playbackKeys; onActivated: { playlistPanel.currentIndex = 1; window.showPlaylist(true); } }
  Shortcut { sequence: "PgUp"; enabled: window.playbackKeys; onActivated: window.jumpChapter(-1) }
  Shortcut { sequence: "PgDown"; enabled: window.playbackKeys; onActivated: window.jumpChapter(1) }
  Shortcut { sequence: "Ctrl+["; enabled: window.playbackKeys; onActivated: window.changeSpeed(-1) }
  Shortcut { sequence: "Ctrl+]"; enabled: window.playbackKeys; onActivated: window.changeSpeed(1) }
  Shortcut { sequence: "Ctrl+\\"; enabled: window.playbackKeys; onActivated: video.setOption("speed", 1) }
  Shortcut { sequence: "V"; enabled: window.playbackKeys; onActivated: video.setOption("sub-visibility", !video.settings["sub-visibility"]) }
  Shortcut { sequence: "Alt+V"; enabled: window.playbackKeys; onActivated: video.setOption("secondary-sub-visibility", !video.settings["secondary-sub-visibility"]) }
  Shortcut { sequence: "Z"; enabled: window.playbackKeys; onActivated: video.setOption("sub-delay", video.settings["sub-delay"] - 0.5) }
  Shortcut { sequence: "X"; enabled: window.playbackKeys; onActivated: video.setOption("sub-delay", video.settings["sub-delay"] + 0.5) }
  Shortcut { sequence: "C"; enabled: window.playbackKeys; onActivated: video.setOption("sub-delay", 0) }

  Timer {
    id: hideControls
    interval: Math.max(250, settingsSidebar.hideDelay * 1000)
    readonly property bool heldOpen: (osc.enabled && controlsHover.hovered)
                                     || (panel.enabled && panelHover.hovered)
                                     || settingsSidebar.onlineSubtitleQueryFocused
                                     || settingsSidebar.popupVisible || playlistPanel.popupVisible
    onHeldOpenChanged: schedule()

    function schedule() {
      if (heldOpen || !video.loaded || !window.controlsShown || !settingsSidebar.autoHideControls)
        stop();
      else
        restart();
    }

    onTriggered: {
      if (heldOpen || !settingsSidebar.autoHideControls)
        return;

      if (window.dialogVisible || window.cropEditorActive || inputMonitor.pointerHeld()
          || moveControls.active || seekSlider.pressed || volumeSlider.pressed) {
        restart();
      } else {
        surface.forceActiveFocus();
        window.controlsShown = false;
      }
    }
  }

  Shortcut {
    sequence: "Ctrl+P"
    enabled: video.loaded && !window.dialogVisible && !window.cropEditorActive
    onActivated: window.showPlaylist(!window.playlistOpen)
  }
  Shortcut {
    sequence: "Ctrl+Shift+P"
    enabled: video.loaded && !window.dialogVisible && !window.cropEditorActive
    onActivated: window.toggleMiniPlayer()
  }
  Shortcut {
    sequences: ["Ctrl+Right", "Media Next"]
    enabled: window.playbackKeys
    onActivated: video.nextItem()
  }
  Shortcut {
    sequences: ["Ctrl+Left", "Media Previous"]
    enabled: window.playbackKeys
    onActivated: video.previousItem()
  }

  Shortcut {
    sequences: [StandardKey.Open]
    enabled: !window.dialogVisible
    onActivated: fileDialog.open()
  }
  Shortcut {
    sequence: "Ctrl+U"
    enabled: !window.dialogVisible
    onActivated: addressDialog.open()
  }
  Shortcut {
    sequences: [StandardKey.Close]
    enabled: !window.dialogVisible
    onActivated: window.close()
  }
  Shortcut {
    sequence: "Ctrl+."
    enabled: window.playbackKeys
    onActivated: video.stop()
  }
  Shortcut {
    sequence: "Ctrl+3"
    enabled: video.loaded && !window.dialogVisible && !window.fullScreen
    onActivated: window.fitWindowToDesktop()
  }
  Shortcut {
    sequence: "Ctrl+,"
    enabled: video.loaded && !window.dialogVisible && !window.cropEditorActive
    onActivated: window.showSettings(!window.settingsOpen)
  }
  Shortcut {
    sequence: "Ctrl+Shift+L"
    enabled: video.loaded && !window.dialogVisible && !window.cropEditorActive
    onActivated: window.showSettings(true, 0)
  }
  Shortcut {
    sequence: "Ctrl+Shift+V"
    enabled: video.loaded && !window.dialogVisible && !window.cropEditorActive
    onActivated: window.showSettings(true, 1)
  }
  Shortcut {
    sequence: "Ctrl+Shift+A"
    enabled: video.loaded && !window.dialogVisible && !window.cropEditorActive
    onActivated: window.showSettings(true, 2)
  }
  Shortcut {
    sequence: "Ctrl+Shift+S"
    enabled: video.loaded && !window.dialogVisible && !window.cropEditorActive
    onActivated: window.showSettings(true, 3)
  }
  Shortcut {
    sequence: "Ctrl+Shift+F"
    enabled: video.loaded && !window.dialogVisible && !window.cropEditorActive
    onActivated: window.showOnlineSubtitles()
  }
  Shortcut {
    sequences: ["Space", "P", "Media Play", "Media Pause", "Toggle Media Play/Pause"]
    enabled: window.playbackKeys || (video.loaded && playlistPanel.activeFocus && !window.dialogVisible && !playlistPanel.popupVisible)
    onActivated: window.togglePause()
  }
  Shortcut {
    sequence: "Left"
    enabled: window.playbackKeys && !seekSlider.activeFocus && !volumeSlider.activeFocus
    onActivated: window.seekBy(-5)
  }
  Shortcut {
    sequence: "Right"
    enabled: window.playbackKeys && !seekSlider.activeFocus && !volumeSlider.activeFocus
    onActivated: window.seekBy(5)
  }
  Shortcut {
    sequence: "Up"
    enabled: window.playbackKeys
    onActivated: window.adjustVolume(5)
  }
  Shortcut {
    sequence: "Down"
    enabled: window.playbackKeys
    onActivated: window.adjustVolume(-5)
  }
  Shortcut {
    sequences: ["M", "Ctrl+/", "Volume Mute"]
    enabled: window.playbackKeys
    onActivated: window.toggleMute()
  }
  Shortcut {
    sequence: "O"
    enabled: window.playbackKeys
    onActivated: window.revealControls()
  }
  Shortcut {
    sequences: ["F", "Ctrl+F"]
    enabled: window.playbackKeys
    onActivated: window.toggleFullscreen()
  }
  Shortcut {
    sequences: ["Return", "Enter"]
    enabled: window.playbackKeys
    onActivated: window.enterFullscreen()
  }
  Shortcut {
    sequence: "Escape"
    enabled: (window.cropEditorActive || window.panelOpen || window.fullScreen || window.miniPlayer) && !window.dialogVisible
    onActivated: {
      if (window.cropEditorActive)
        window.finishCropEditor(false);
      else if (window.panelOpen)
        window.closePanel();
      else if (window.miniPlayer)
        window.toggleMiniPlayer();
      else
        window.leaveFullscreen();
    }
  }

  component WelcomeButton: Button {
    id: button
    implicitHeight: 31
    leftPadding: 12
    rightPadding: 12
    font.pixelSize: 13
    hoverEnabled: true

    background: Rectangle {
      radius: 6
      color: button.down ? "#51525b" : button.hovered ? "#454650" : "#393a43"
      border.color: button.visualFocus ? "#83bdff" : "#51525b"
    }
  }
}
