import QtQuick
import QtQuick.Shapes
import QtQuick.Window

Item {
  id: icon

  required property string glyph
  property real glyphSize: 20
  property color foreground: "#f3f3f5"

  implicitWidth: glyphSize
  implicitHeight: glyphSize

  readonly property string gearPath: "M10 2 H14 L14.6 4.5 L16.2 5.2 L18.4 3.8 L20.2 5.6 L18.8 7.8 L19.5 9.4 L22 10 V14 L19.5 14.6 L18.8 16.2 L20.2 18.4 L18.4 20.2 L16.2 18.8 L14.6 19.5 L14 22 H10 L9.4 19.5 L7.8 18.8 L5.6 20.2 L3.8 18.4 L5.2 16.2 L4.5 14.6 L2 14 V10 L4.5 9.4 L5.2 7.8 L3.8 5.6 L5.6 3.8 L7.8 5.2 L9.4 4.5 Z M15.25 12 A3.25 3.25 0 1 0 8.75 12 A3.25 3.25 0 1 0 15.25 12 Z"
  readonly property real pixelRatio: Math.max(1, Screen.devicePixelRatio)
  readonly property real renderedSize: snap(Math.min(glyphSize, width, height))

  function snap(coordinate: real): real {
    return Math.round(coordinate * pixelRatio) / pixelRatio;
  }

  Shape {
    id: drawing
    readonly property real viewBoxScale: icon.renderedSize / 24
    width: 24
    height: 24
    x: icon.snap((icon.width - icon.renderedSize) / 2)
    y: icon.snap((icon.height - icon.renderedSize) / 2)
    scale: viewBoxScale
    transformOrigin: Item.TopLeft
    preferredRendererType: Shape.CurveRenderer

    ShapePath {
      fillColor: icon.foreground
      fillRule: ShapePath.OddEvenFill
      strokeColor: "transparent"

      PathSvg {
        path: {
          switch (icon.glyph) {
          case "more":
            return "M3 12 A2 2 0 1 0 7 12 A2 2 0 1 0 3 12 M10 12 A2 2 0 1 0 14 12 A2 2 0 1 0 10 12 M17 12 A2 2 0 1 0 21 12 A2 2 0 1 0 17 12";
          case "play":
            return "M6 3 L21 12 L6 21 Z";
          case "pause":
            return "M6 4 H10 V20 H6 Z M14 4 H18 V20 H14 Z";
          case "backward":
            return "M11 4 L2 12 L11 20 Z M21 4 L12 12 L21 20 Z";
          case "forward":
            return "M3 4 L12 12 L3 20 Z M13 4 L22 12 L13 20 Z";
          case "previous":
            return "M4 5 H6.5 V19 H4 Z M19 5 L8 12 L19 19 Z";
          case "next":
            return "M17.5 5 H20 V19 H17.5 Z M5 5 L16 12 L5 19 Z";
          case "pip":
            return "M12 11 H19 V16 H12 Z";
          case "volume":
          case "muted":
            return "M2 9 H6 L11 5 V19 L6 15 H2 Z";
          case "gear-filled":
            return icon.gearPath;
          default:
            return "";
          }
        }
      }
    }

    ShapePath {
      fillColor: "transparent"
      strokeColor: icon.foreground
      strokeWidth: drawing.viewBoxScale > 0 ? Math.max(1 / icon.pixelRatio, icon.snap(1.8 * drawing.viewBoxScale)) / drawing.viewBoxScale : 0
      capStyle: ShapePath.RoundCap
      joinStyle: ShapePath.RoundJoin

      PathSvg {
        path: {
          switch (icon.glyph) {
          case "volume":
            return "M15 8 C17 10 17 14 15 16 M18 5 C22 9 22 15 18 19";
          case "muted":
            return "M15 9 L21 15 M21 9 L15 15";
          case "file":
            return "M3 19 V5 H9 L11 8 H21 L19 19 Z";
          case "fullscreen":
            return "M4 9 V4 H9 M15 4 H20 V9 M20 15 V20 H15 M9 20 H4 V15";
          case "windowed":
            return "M4 9 H9 V4 M15 4 V9 H20 M20 15 H15 V20 M9 20 V15 H4";
          case "gear":
            return icon.gearPath;
          case "close":
            return "M6 6 L18 18 M18 6 L6 18";
          case "chevron-down":
            return "M5 9 L12 16 L19 9";
          case "globe":
            return "M12 2 A10 10 0 1 0 12 22 A10 10 0 1 0 12 2 M2 12 H22 M12 2 C5.6 6.6 5.6 17.4 12 22 C18.4 17.4 18.4 6.6 12 2";
          case "reset":
            return "M5 10 A8 8 0 1 1 6 17 M5 5 V10 H10";
          case "playlist":
            return "M8 5 H21 M8 12 H21 M8 19 H21 M3 5 H3.1 M3 12 H3.1 M3 19 H3.1";
          case "chapters":
            return "M5 20 V5 A1 1 0 0 1 6 4 H18 A1 1 0 0 1 19 5 V20 L12 16 Z M9 8 H15";
          case "repeat":
            return "M3 10 V9 A3 3 0 0 1 6 6 H21 M17 2 L21 6 L17 10 M21 14 V15 A3 3 0 0 1 18 18 H3 M7 14 L3 18 L7 22";
          case "repeat-one":
            return "M3 10 V9 A3 3 0 0 1 6 6 H21 M17 2 L21 6 L17 10 M21 14 V15 A3 3 0 0 1 18 18 H3 M7 14 L3 18 L7 22 M11 11 L12.5 10 V14";
          case "shuffle":
            return "M3 6 H6 C11.5 6 12 18 18 18 H21 M17.5 14.5 L21 18 L17.5 21.5 M3 18 H6 C11.5 18 12 6 18 6 H21 M17.5 2.5 L21 6 L17.5 9.5";
          case "sort":
            return "M7 20 V4 M3.5 7.5 L7 4 L10.5 7.5 M17 4 V20 M13.5 16.5 L17 20 L20.5 16.5";
          case "plus":
            return "M12 5 V19 M5 12 H19";
          case "minus":
            return "M5 12 H19";
          case "trash":
            return "M3.5 6 H20.5 M9 6 V3.5 H15 V6 M6 6 L7 20.5 H17 L18 6 M10 10 V16.5 M14 10 V16.5";
          case "grip":
            return "M6 9 H18 M6 15 H18";
          case "pip":
            return "M3 5 H21 V19 H3 Z";
          case "pip-exit":
            return "M3 5 H21 V19 H3 Z M14 13 L8 8 M8 12 V8 H12";
          default:
            return "";
          }
        }
      }
    }
  }
}
