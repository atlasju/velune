import QtQuick
import QtQuick.Controls.Basic

Slider {
  id: control

  required property real modelValue
  property int handleDiameter: 11
  property var markers: []
  property real bufferedUntil: 0

  implicitHeight: 24
  padding: handleDiameter / 2
  focusPolicy: Qt.TabFocus
  hoverEnabled: true
  wheelEnabled: false

  Binding on value {
    when: !control.pressed
    value: control.modelValue
    restoreMode: Binding.RestoreNone
  }

  background: Rectangle {
    x: control.leftPadding
    y: (control.height - height) / 2
    width: control.availableWidth
    height: 4
    radius: height / 2
    color: "#45ffffff"

    Rectangle {
      visible: control.bufferedUntil > control.value
      width: Math.min(1, control.bufferedUntil / Math.max(1, control.to)) * parent.width
      height: parent.height
      radius: parent.radius
      color: "#65badfff"
    }

    Rectangle {
      width: control.visualPosition * parent.width
      height: parent.height
      radius: parent.radius
      color: "#e7e7eb"
    }
  }

  Repeater {
    model: control.markers
    Rectangle {
      required property var modelData
      visible: modelData.time > 0 && modelData.time < control.to
      x: control.leftPadding + Math.round(control.availableWidth * modelData.time / Math.max(0.001, control.to))
      anchors.verticalCenter: parent.verticalCenter
      width: 2
      height: 5
      color: "#b20b0f16"
    }
  }
  handle: Rectangle {
    x: control.leftPadding + control.visualPosition * control.availableWidth - width / 2
    y: (control.height - height) / 2
    width: control.handleDiameter
    height: width
    radius: width / 2
    color: control.pressed || control.hovered ? "white" : "#e7e7eb"
    opacity: control.enabled ? 1 : 0.45
    border.width: control.visualFocus ? 1 : 0
    border.color: "#74b3ff"
  }
}
