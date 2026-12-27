import QtQuick
import QtQuick.Effects

// Sample only the video under this pane. Never feed overlays back into the blur.
Item {
  id: glass
  required property Item video
  required property real sampleX
  required property real sampleY
  property real radius: 20
  property bool panel: false

  ShaderEffectSource {
    id: backdrop
    anchors.fill: parent
    sourceItem: glass.video
    sourceRect: Qt.rect(glass.sampleX, glass.sampleY, glass.width, glass.height)
    textureSize: Qt.size(Math.max(1, Math.ceil(glass.width / 2)), Math.max(1, Math.ceil(glass.height / 2)))
    live: glass.visible
    visible: false
  }
  Loader {
    id: convertedBackdrop
    anchors.fill: parent
    active: glass.video.hdrOutput.embeddedActive
    visible: false

    sourceComponent: ShaderEffect {
      property variant source: backdrop
      fragmentShader: "qrc:/velune/shaders/hdr-backdrop.frag.qsb"
      layer.enabled: true
      layer.textureSize: backdrop.textureSize
    }
  }
  Rectangle {
    id: outline
    anchors.fill: parent
    radius: glass.radius
    layer.enabled: true
    visible: false
  }
  MultiEffect {
    anchors.fill: parent
    source: convertedBackdrop.item || backdrop
    autoPaddingEnabled: false
    blurEnabled: true
    blurMax: 64
    blur: 1.0
    blurMultiplier: 1.25
    saturation: 0.35
    maskEnabled: glass.radius > 0
    maskSource: outline
  }
  Rectangle {
    anchors.fill: parent
    radius: glass.radius
    gradient: Gradient {
      GradientStop { position: 0; color: glass.panel ? "#a02d3142" : "#98313746" }
      GradientStop { position: 0.38; color: glass.panel ? "#a4191d2b" : "#9e181e2b" }
      GradientStop { position: 1; color: glass.panel ? "#b2121520" : "#ad0c101b" }
    }
    border.width: 1
    border.color: "#56ffffff"
  }
  Rectangle {
    anchors.top: parent.top
    anchors.horizontalCenter: parent.horizontalCenter
    width: Math.max(0, parent.width - glass.radius * 2)
    height: 1
    gradient: Gradient {
      orientation: Gradient.Horizontal
      GradientStop { position: 0; color: "transparent" }
      GradientStop { position: 0.23; color: "#88ffffff" }
      GradientStop { position: 1; color: "transparent" }
    }
  }
}
