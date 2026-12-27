import QtQuick
import QtQuick.Controls.Basic

Button {
  id: control

  required property string label
  required property string glyph
  property real glyphSize: 20

  implicitWidth: 30
  implicitHeight: 30
  padding: 0
  focusPolicy: Qt.TabFocus
  hoverEnabled: true
  Accessible.name: label
  ToolTip.text: label
  ToolTip.visible: hovered && enabled && visible
  ToolTip.delay: 650

  background: Rectangle {
    radius: 9
    color: control.down ? "#34ffffff" : control.checked ? "#30a5c9ff" : control.hovered ? "#20ffffff" : "transparent"
    border.width: control.visualFocus ? 1 : 0
    border.color: "#83bdff"
  }

  contentItem: PlayerIcon {
    glyph: control.glyph
    glyphSize: control.glyphSize
    opacity: control.enabled ? 1 : 0.4
  }
}
