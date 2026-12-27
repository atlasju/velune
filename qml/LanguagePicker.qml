pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ComboBox {
  id: picker

  required property var manager
  property bool opensUpward: false
  readonly property string systemLabel: qsTr("跟随系统")
  readonly property var nativeNames: ({
      en: "English",
      zh_CN: "简体中文",
      zh_TW: "繁體中文",
      ja: "日本語",
      ko: "한국어"
    })

  Accessible.name: qsTr("语言")
  implicitWidth: Math.max(142, contentItem.implicitWidth + leftPadding + rightPadding)
  implicitHeight: 34
  padding: 9
  rightPadding: padding + 19
  hoverEnabled: true
  textRole: "label"
  valueRole: "code"
  model: [
    {
      code: "system",
      label: systemLabel
    },
    {
      code: "en",
      label: nativeNames.en
    },
    {
      code: "zh_CN",
      label: nativeNames.zh_CN
    },
    {
      code: "zh_TW",
      label: nativeNames.zh_TW
    },
    {
      code: "ja",
      label: nativeNames.ja
    },
    {
      code: "ko",
      label: nativeNames.ko
    }
  ]
  currentIndex: Math.max(0, model.findIndex(choice => choice.code === manager.language))
  displayText: manager.language === "system" ? systemLabel + " · " + (nativeNames[manager.effectiveLanguage] || nativeNames.en) : currentText
  onActivated: manager.language = currentValue

  background: Rectangle {
    radius: 7
    color: picker.down ? "#384454" : picker.hovered ? "#333a46" : "#2b303a"
    border.color: picker.visualFocus ? "#8bb9ff" : "#474f5f"
  }

  contentItem: RowLayout {
    spacing: 7

    PlayerIcon {
      Layout.preferredWidth: 17
      Layout.preferredHeight: 17
      Layout.alignment: Qt.AlignVCenter
      glyph: "globe"
      glyphSize: 17
      foreground: "#a9caff"
    }

    Label {
      Layout.fillWidth: true
      Layout.alignment: Qt.AlignVCenter
      text: picker.displayText
      elide: Text.ElideRight
      color: "#f1f3f7"
      font.pixelSize: 13
    }
  }

  indicator: PlayerIcon {
    x: picker.width - width - picker.padding
    y: (picker.height - height) / 2
    glyph: "chevron-down"
    glyphSize: 14
    foreground: "#abb6c8"
  }

  delegate: ItemDelegate {
    id: choice
    required property int index
    required property var modelData
    width: ListView.view.width
    implicitHeight: 30
    leftPadding: 10
    rightPadding: 10
    hoverEnabled: true
    text: modelData.label
    highlighted: index === picker.highlightedIndex

    contentItem: Label {
      text: choice.text
      elide: Text.ElideRight
      verticalAlignment: Text.AlignVCenter
      color: choice.index === picker.currentIndex ? "#bdd6ff" : "#f1f3f7"
      font.pixelSize: 13
      font.weight: choice.index === picker.currentIndex ? Font.DemiBold : Font.Normal
    }

    background: Rectangle {
      radius: 4
      color: choice.highlighted || choice.hovered ? "#3b4d69" : "transparent"
    }
  }

  popup: Popup {
    y: picker.opensUpward ? -height - 5 : picker.height + 5
    width: picker.width
    padding: 4
    topMargin: 4
    bottomMargin: 4

    contentItem: ListView {
      clip: true
      implicitHeight: contentHeight
      model: picker.delegateModel
      currentIndex: picker.highlightedIndex
      ScrollIndicator.vertical: ScrollIndicator {}
    }

    background: Rectangle {
      radius: 8
      color: "#232731"
      border.color: "#555f70"
    }
  }
}
