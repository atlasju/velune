pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

FocusScope {
  id: panel

  objectName: "playlistPanel"

  required property var player
  property alias currentIndex: tabs.currentIndex
  readonly property bool popupVisible: addMenu.visible || sortMenu.visible || rowMenu.visible
  signal closeRequested()
  signal saveRequested()
  signal addFilesRequested()
  signal addUrlRequested()
  signal seekRequested(real seconds)

  readonly property color primaryText: "#f3f3f6"
  readonly property color secondaryText: "#b3b6c0"
  readonly property color accent: "#91c2ff"
  readonly property color divider: "#22ffffff"
  readonly property int playingIndex: player ? player.playlistIndex : -1
  readonly property int playingChapter: {
    const chapters = player ? player.chapters : [];
    const position = player ? player.position : 0;
    for (let i = chapters.length - 1; i >= 0; --i) {
      if (position >= chapters[i].time)
        return i;
    }
    return -1;
  }
  property int selectedRow: -1
  property int draggedRow: -1
  property int dropRow: -1
  property real dragY: 0

  function formatTime(seconds: real): string {
    const wholeSeconds = Math.max(0, Math.floor(seconds));
    const hours = Math.floor(wholeSeconds / 3600);
    const minutes = Math.floor(wholeSeconds / 60) % 60;
    const remainder = wholeSeconds % 60;
    return (hours ? hours + ":" + String(minutes).padStart(2, "0") : minutes) + ":" + String(remainder).padStart(2, "0");
  }

  function revealCurrent() {
    if (!visible)
      return;
    if (tabs.currentIndex === 0 && playingIndex >= 0 && playingIndex < playlistView.count)
      playlistView.positionViewAtIndex(playingIndex, ListView.Contain);
    if (tabs.currentIndex === 1 && playingChapter >= 0 && playingChapter < chapterView.count)
      chapterView.positionViewAtIndex(playingChapter, ListView.Contain);
  }

  function selectRow(index: int) {
    if (index < 0 || index >= playlistView.count)
      return;
    selectedRow = index;
    playlistView.forceActiveFocus();
    playlistView.positionViewAtIndex(index, ListView.Contain);
  }

  function moveRow(from: int, to: int) {
    if (from < 0 || from >= playlistView.count || to < 0 || to >= playlistView.count || from === to)
      return;
    player.moveItem(from, to);
    selectedRow = to;
  }

  function removeSelected() {
    if (selectedRow >= 0 && selectedRow < playlistView.count)
      player.removeItem(selectedRow);
  }

  function seekChapter(index: int) {
    const chapter = player.chapters[index];
    if (chapter)
      seekRequested(Number(chapter.time));
  }

  function updateDropRow() {
    if (draggedRow < 0)
      return;
    const row = rowAtY(dragY);
    dropRow = Math.max(0, Math.min(playlistView.count - 1, row));
  }

  function rowAtY(y: real): int {
    const contentOffset = playlistView.contentY - playlistView.originY + y;
    return Math.floor(contentOffset / (playlistView.rowHeight + playlistView.spacing));
  }

  function cycleLoop() {
    const mode = player.loopMode;
    player.setLoopMode(mode === "off" ? "file" : mode === "file" ? "playlist" : "off");
  }

  function dismissMenus() {
    addMenu.dismiss();
    sortMenu.dismiss();
    rowMenu.dismiss();
  }

  onVisibleChanged: {
    if (visible)
      Qt.callLater(panel.revealCurrent);
    else
      dismissMenus();
  }
  onEnabledChanged: {
    if (!enabled)
      dismissMenus();
  }
  onPlayingIndexChanged: Qt.callLater(panel.revealCurrent)
  onPlayingChapterChanged: {
    if (tabs.currentIndex === 1)
      Qt.callLater(panel.revealCurrent);
  }
  Keys.onEscapePressed: closeRequested()

  MouseArea {
    anchors.fill: parent
    acceptedButtons: Qt.AllButtons
  }

  ColumnLayout {
    anchors.fill: parent
    spacing: 0

    RowLayout {
      Layout.fillWidth: true
      Layout.leftMargin: 12
      Layout.rightMargin: 10
      Layout.topMargin: 10
      Layout.bottomMargin: 8
      spacing: 6

      TabBar {
        id: tabs

        objectName: "playlistTabs"
        currentIndex: 0
        Layout.fillWidth: true
        Layout.preferredHeight: 34
        padding: 3
        spacing: 2

        onCurrentIndexChanged: Qt.callLater(panel.revealCurrent)

        background: Rectangle {
          color: "#26000000"
          border.color: panel.divider
          radius: 8
        }

        MediaTab {
          objectName: "playlistTabItems"
          text: qsTr("播放列表")
        }
        MediaTab {
          objectName: "playlistTabChapters"
          text: qsTr("章节")
        }
      }

      PlayerButton {
        objectName: "playlistCloseButton"
        glyph: "close"
        label: qsTr("关闭播放列表")
        glyphSize: 16
        ToolTip.visible: enabled && hovered
        onClicked: panel.closeRequested()
      }
    }

    Rectangle {
      Layout.fillWidth: true
      implicitHeight: 1
      color: panel.divider
    }

    StackLayout {
      id: pages

      Layout.fillWidth: true
      Layout.fillHeight: true
      currentIndex: tabs.currentIndex

      Item {
        ListView {
          id: playlistView

          readonly property int rowHeight: 35
          objectName: "playlistList"
          anchors.fill: parent
          anchors.leftMargin: 8
          anchors.rightMargin: 8
          anchors.topMargin: 6
          anchors.bottomMargin: 6
          model: panel.player ? panel.player.playlist : []
          activeFocusOnTab: true
          clip: true
          focus: true
          interactive: panel.draggedRow < 0
          keyNavigationEnabled: false
          boundsBehavior: Flickable.StopAtBounds
          spacing: 2
          Accessible.name: qsTr("播放列表")

          ScrollBar.vertical: ScrollBar {}

          onCountChanged: {
            if (panel.selectedRow >= count)
              panel.selectedRow = count - 1;
            Qt.callLater(panel.revealCurrent);
          }

          Keys.onPressed: event => {
            if (count === 0)
              return;
            const selected = panel.selectedRow;
            switch (event.key) {
            case Qt.Key_Up:
            case Qt.Key_Down: {
              const step = event.key === Qt.Key_Up ? -1 : 1;
              if (event.modifiers === Qt.AltModifier) {
                if (selected >= 0)
                  panel.moveRow(selected, selected + step);
              } else if (event.modifiers === Qt.NoModifier) {
                const start = panel.playingIndex >= 0 ? panel.playingIndex : 0;
                panel.selectRow(selected < 0 ? start : Math.max(0, Math.min(count - 1, selected + step)));
              } else {
                return;
              }
              break;
            }
            case Qt.Key_Home:
              panel.selectRow(0);
              break;
            case Qt.Key_End:
              panel.selectRow(count - 1);
              break;
            case Qt.Key_Enter:
            case Qt.Key_Return:
              if (selected < 0)
                return;
              panel.player.playIndex(selected);
              break;
            case Qt.Key_Delete:
              if (selected < 0)
                return;
              panel.removeSelected();
              break;
            case Qt.Key_Menu:
            case Qt.Key_F10: {
              if (selected < 0 || (event.key === Qt.Key_F10 && event.modifiers !== Qt.ShiftModifier))
                return;
              const row = itemAtIndex(selected);
              if (!row)
                return;
              rowMenu.popup(row, 20, row.height);
              break;
            }
            default:
              return;
            }
            event.accepted = true;
          }

          delegate: MediaRow {
            id: playlistRow

            required property int index
            required property var modelData
            readonly property bool dragging: panel.draggedRow === index
            readonly property bool dropTarget: panel.dropRow === index && panel.draggedRow !== index

            width: playlistView.width - 4
            height: playlistView.rowHeight
            title: modelData.title || modelData.path
            marker: String(index + 1)
            playing: index === panel.playingIndex
            chosen: index === panel.selectedRow
            trailingPadding: 28
            opacity: dragging ? 0.65 : 1
            Accessible.description: modelData.path || ""

            onClicked: panel.selectRow(index)
            onDoubleClicked: panel.player.playIndex(index)

            TapHandler {
              acceptedButtons: Qt.RightButton
              onTapped: point => {
                panel.selectRow(playlistRow.index);
                rowMenu.popup(playlistRow, point.position.x, point.position.y);
              }
            }

            PlayerIcon {
              anchors.right: parent.right
              anchors.rightMargin: 8
              anchors.verticalCenter: parent.verticalCenter
              visible: playlistView.count > 1 && (playlistRow.hovered || playlistRow.chosen || dragStrip.hoveredRow === playlistRow.index)
              glyph: "grip"
              glyphSize: 16
              foreground: panel.secondaryText
            }

            Rectangle {
              visible: playlistRow.dropTarget
              anchors.left: parent.left
              anchors.right: parent.right
              y: panel.draggedRow < playlistRow.index ? parent.height - height : 0
              height: 2
              radius: 1
              color: panel.accent
            }
          }
        }

        Item {
          id: dragStrip

          readonly property int hoveredRow: dragHover.hovered ? panel.rowAtY(dragHover.point.position.y) : -1
          anchors.right: playlistView.right
          anchors.rightMargin: 8
          anchors.top: playlistView.top
          anchors.bottom: playlistView.bottom
          width: 24
          visible: playlistView.count > 1

          HoverHandler {
            id: dragHover

            cursorShape: panel.draggedRow >= 0 ? Qt.ClosedHandCursor
                         : dragStrip.hoveredRow >= 0 && dragStrip.hoveredRow < playlistView.count ? Qt.OpenHandCursor
                         : Qt.ArrowCursor
          }

          DragHandler {
            id: dragHandler

            target: null
            xAxis.enabled: false
            onActiveChanged: {
              if (active) {
                const source = panel.rowAtY(centroid.pressPosition.y);
                if (source < 0 || source >= playlistView.count)
                  return;
                panel.selectedRow = source;
                panel.draggedRow = source;
                updateTarget();
              } else if (panel.draggedRow >= 0) {
                const source = panel.draggedRow;
                const destination = panel.dropRow;
                panel.draggedRow = -1;
                panel.dropRow = -1;
                panel.moveRow(source, destination);
              }
            }
            onActiveTranslationChanged: {
              if (active)
                updateTarget();
            }
            onCanceled: {
              panel.draggedRow = -1;
              panel.dropRow = -1;
            }

            function updateTarget() {
              panel.dragY = centroid.position.y;
              panel.updateDropRow();
            }
          }
        }

        EmptyState {
          anchors.centerIn: parent
          visible: playlistView.count === 0
          glyph: "playlist"
          label: qsTr("播放列表为空")
        }

        Timer {
          interval: 32
          repeat: true
          running: panel.draggedRow >= 0
          onTriggered: {
            const edge = 24;
            const minY = playlistView.originY;
            const maxY = minY + Math.max(0, playlistView.contentHeight - playlistView.height);
            if (panel.dragY < edge)
              playlistView.contentY = Math.max(minY, playlistView.contentY - 8);
            else if (panel.dragY > playlistView.height - edge)
              playlistView.contentY = Math.min(maxY, playlistView.contentY + 8);
            panel.updateDropRow();
          }
        }
      }

      Item {
        ListView {
          id: chapterView

          objectName: "chapterList"
          anchors.fill: parent
          anchors.leftMargin: 8
          anchors.rightMargin: 8
          anchors.topMargin: 6
          anchors.bottomMargin: 6
          activeFocusOnTab: true
          clip: true
          boundsBehavior: Flickable.StopAtBounds
          spacing: 2
          model: panel.player ? panel.player.chapters : []
          Accessible.name: qsTr("章节")

          ScrollBar.vertical: ScrollBar {}

          Keys.onReturnPressed: panel.seekChapter(currentIndex)
          Keys.onEnterPressed: panel.seekChapter(currentIndex)

          delegate: MediaRow {
            required property int index
            required property var modelData

            width: chapterView.width - 4
            height: 35
            title: modelData.title || qsTr("章节 %1").arg(index + 1)
            marker: String(index + 1)
            detail: panel.formatTime(Number(modelData.time))
            playing: index === panel.playingChapter
            chosen: chapterView.activeFocus && index === chapterView.currentIndex

            onClicked: {
              chapterView.currentIndex = index;
              chapterView.forceActiveFocus();
              panel.seekChapter(index);
            }
          }
        }

        EmptyState {
          anchors.centerIn: parent
          visible: chapterView.count === 0
          glyph: "chapters"
          label: qsTr("此媒体没有章节")
        }
      }
    }

    Rectangle {
      Layout.fillWidth: true
      implicitHeight: 1
      color: panel.divider
      visible: tabs.currentIndex === 0
    }

    RowLayout {
      Layout.fillWidth: true
      Layout.leftMargin: 9
      Layout.rightMargin: 9
      Layout.topMargin: 6
      Layout.bottomMargin: 7
      spacing: 4
      visible: tabs.currentIndex === 0

      ToolbarButton {
        objectName: "playlistLoopButton"
        glyph: panel.player.loopMode === "file" ? "repeat-one" : "repeat"
        label: panel.player.loopMode === "file" ? qsTr("单曲循环") : panel.player.loopMode === "playlist" ? qsTr("列表循环") : qsTr("关闭循环")
        checked: panel.player.loopMode !== "off"
        onClicked: panel.cycleLoop()
      }

      ToolbarButton {
        objectName: "playlistShuffleButton"
        glyph: "shuffle"
        label: checked ? qsTr("关闭随机播放") : qsTr("开启随机播放")
        checked: panel.player.shuffled
        enabled: playlistView.count > 1 || checked
        Accessible.checkable: true
        Accessible.checked: checked
        onClicked: panel.player.toggleShuffle()
      }

      ToolbarButton {
        id: sortButton

        objectName: "playlistSortButton"
        glyph: "sort"
        label: qsTr("排序播放列表")
        enabled: playlistView.count > 1
        onClicked: sortMenu.popup(sortButton, 0, -sortMenu.height - 4)
      }

      Label {
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        color: panel.secondaryText
        font.pixelSize: 11
        elide: Text.ElideRight
        text: qsTr("%1 项").arg(playlistView.count)
      }

      ToolbarButton {
        id: addButton

        objectName: "playlistAddButton"
        glyph: "plus"
        label: qsTr("添加到播放列表")
        onClicked: addMenu.popup(addButton, addButton.width - addMenu.width, -addMenu.height - 4)
      }

      ToolbarButton {
        objectName: "playlistRemoveButton"
        glyph: "minus"
        label: qsTr("移除所选项目")
        enabled: panel.selectedRow >= 0 && panel.selectedRow < playlistView.count
        onClicked: panel.removeSelected()
      }

      ToolbarButton {
        objectName: "playlistClearButton"
        glyph: "trash"
        label: qsTr("清空播放列表")
        enabled: playlistView.count > 0
        onClicked: {
          panel.selectedRow = -1;
          panel.player.clearPlaylist();
        }
      }
    }
  }

  PanelMenu {
    id: addMenu

    MenuItem {
      text: qsTr("添加文件…")
      onTriggered: panel.addFilesRequested()
    }
    MenuItem {
      text: qsTr("添加网址…")
      onTriggered: panel.addUrlRequested()
    }
    MenuItem {
      text: qsTr("保存播放列表…")
      enabled: playlistView.count > 0
      onTriggered: panel.saveRequested()
    }
  }

  PanelMenu {
    id: sortMenu

    MenuItem {
      text: qsTr("按名称升序")
      onTriggered: panel.player.sortPlaylist(false)
    }
    MenuItem {
      text: qsTr("按名称降序")
      onTriggered: panel.player.sortPlaylist(true)
    }
  }

  PanelMenu {
    id: rowMenu

    MenuItem {
      text: qsTr("播放")
      enabled: panel.selectedRow >= 0 && panel.selectedRow < playlistView.count
      onTriggered: panel.player.playIndex(panel.selectedRow)
    }
    MenuItem {
      objectName: "playlistPlayNextMenuItem"
      text: qsTr("设为下一项播放")
      enabled: panel.selectedRow >= 0 && panel.selectedRow < playlistView.count && panel.selectedRow !== panel.playingIndex
      onTriggered: {
        panel.player.playNext(panel.selectedRow);
        panel.selectedRow = -1;
      }
    }
    MenuItem {
      text: qsTr("上移")
      enabled: panel.selectedRow > 0
      onTriggered: panel.moveRow(panel.selectedRow, panel.selectedRow - 1)
    }
    MenuItem {
      text: qsTr("下移")
      enabled: panel.selectedRow >= 0 && panel.selectedRow + 1 < playlistView.count
      onTriggered: panel.moveRow(panel.selectedRow, panel.selectedRow + 1)
    }
    MenuItem {
      text: qsTr("移除所选项目")
      enabled: panel.selectedRow >= 0 && panel.selectedRow < playlistView.count
      onTriggered: panel.removeSelected()
    }
    MenuItem {
      text: qsTr("定位当前播放项目")
      enabled: panel.playingIndex >= 0 && panel.playingIndex < playlistView.count
      onTriggered: panel.selectRow(panel.playingIndex)
    }
  }

  component MediaTab: TabButton {
    id: tab

    hoverEnabled: true

    background: Rectangle {
      radius: 5
      color: tab.checked ? "#30a5c9ff" : tab.hovered ? "#12ffffff" : "transparent"
      border.color: tab.visualFocus ? panel.accent : tab.checked ? "#2c91c2ff" : "transparent"
    }

    contentItem: Label {
      text: tab.text
      color: tab.checked ? "#e4efff" : panel.secondaryText
      font.pixelSize: 12
      font.weight: tab.checked ? Font.DemiBold : Font.Normal
      horizontalAlignment: Text.AlignHCenter
      verticalAlignment: Text.AlignVCenter
      elide: Text.ElideRight
    }
  }

  component MediaRow: ItemDelegate {
    id: row

    required property string title
    required property string marker
    property string detail: ""
    property bool playing: false
    property bool chosen: false
    property int trailingPadding: 9

    text: title
    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    leftPadding: 7
    rightPadding: trailingPadding
    topPadding: 0
    bottomPadding: 0
    ToolTip.text: title
    ToolTip.visible: enabled && hovered && rowTitle.truncated && panel.draggedRow < 0 && !panel.popupVisible
    ToolTip.delay: 750

    background: Rectangle {
      radius: 6
      color: row.playing ? (row.chosen ? "#3d77afff" : "#2877afff")
                         : row.chosen ? "#24ffffff"
                         : row.hovered ? "#12ffffff" : "transparent"
      border.color: row.chosen ? "#408cb9fa" : "transparent"

      Rectangle {
        visible: row.playing
        x: 1
        width: 2
        height: 15
        anchors.verticalCenter: parent.verticalCenter
        radius: 1
        color: panel.accent
      }
    }

    contentItem: RowLayout {
      spacing: 5

      Item {
        Layout.preferredWidth: 23
        Layout.preferredHeight: 20

        Label {
          anchors.centerIn: parent
          visible: !row.playing
          text: row.marker
          color: panel.secondaryText
          font.pixelSize: 10
        }

        PlayerIcon {
          anchors.centerIn: parent
          visible: row.playing
          glyph: "play"
          glyphSize: 11
          foreground: panel.accent
        }
      }

      Label {
        id: rowTitle

        Layout.fillWidth: true
        text: row.title
        textFormat: Text.PlainText
        color: row.playing ? "#e7f2ff" : panel.primaryText
        font.pixelSize: 12
        font.weight: row.playing ? Font.DemiBold : Font.Normal
        elide: Text.ElideMiddle
      }

      Label {
        visible: row.detail.length > 0
        Layout.alignment: Qt.AlignRight
        text: row.detail
        color: row.playing ? panel.accent : panel.secondaryText
        font.pixelSize: 11
      }
    }
  }

  component EmptyState: ColumnLayout {
    id: empty

    required property string glyph
    required property string label

    spacing: 7

    PlayerIcon {
      Layout.alignment: Qt.AlignHCenter
      glyph: empty.glyph
      glyphSize: 27
      foreground: panel.secondaryText
      opacity: 0.65
    }

    Label {
      Layout.alignment: Qt.AlignHCenter
      text: empty.label
      color: panel.secondaryText
      font.pixelSize: 12
    }
  }

  component ToolbarButton: PlayerButton {
    implicitWidth: 28
    implicitHeight: 28
    glyphSize: 16
    ToolTip.visible: enabled && hovered && !panel.popupVisible
  }

  component PanelMenu: Menu {
    id: menu

    width: 190
    padding: 4

    palette.buttonText: panel.primaryText
    palette.highlight: "#3269abf5"
    palette.highlightedText: panel.primaryText

    background: Rectangle {
      radius: 8
      color: "#f9272a32"
      border.color: "#565e6b"
    }
  }
}
