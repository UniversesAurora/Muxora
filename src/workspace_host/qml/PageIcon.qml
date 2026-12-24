import QtQuick
import QtQuick.Shapes

// A line drawing by name, square, as wide as it is told.
Item {
    id: icon
    required property string name
    required property color color
    readonly property var drawings: ({
        play: "M5 3 L13 8 L5 13 Z",
        stop: "M4 4 H12 V12 H4 Z",
        copy: "M6 6 H13 V13.5 H6 Z M10 6 V2.5 H3 V10 H6",
        browser: "M14 8 A6 6 0 1 1 2 8 A6 6 0 1 1 14 8 M2 8 H14 M8 2 C4.5 5.5 4.5 10.5 8 14 C11.5 10.5 11.5 5.5 8 2",
        renew: "M13 8 A5 5 0 1 1 11.2 4.2 M11.5 1.8 V4.6 H8.7",
        up: "M4.5 9.5 L8 6 L11.5 9.5",
        close: "M4.5 4.5 L11.5 11.5 M11.5 4.5 L4.5 11.5",
        down: "M4.5 6.5 L8 10 L11.5 6.5",
        file: "M4 2 H9.5 L12.5 5 V14 H4 Z M9.5 2 V5 H12.5",
        folder: "M2 4 H6.5 L8 5.5 H14 V13 H2 Z",
        forward: "M6.5 3.5 L11 8 L6.5 12.5",
        pause: "M5.5 4 V12 M10.5 4 V12",
        upward: "M8 13 V3.5 M4 7.5 L8 3.5 L12 7.5",
        downward: "M8 3 V12.5 M4 8.5 L8 12.5 L12 8.5",
        toRight: "M3 8 H12.5 M8.5 4 L12.5 8 L8.5 12",
        toLeft: "M13 8 H3.5 M7.5 4 L3.5 8 L7.5 12",
        nothing: "M5 8 H11",
        back: "M9.5 3.5 L5 8 L9.5 12.5",
        check: "M3.5 8.5 L6.5 11.5 L12.5 4.5"
    })
    implicitHeight: width
    Shape {
        width: 16
        height: 16
        preferredRendererType: Shape.CurveRenderer
        transform: Scale { xScale: icon.width / 16; yScale: icon.width / 16 }
        ShapePath {
            fillColor: "transparent"
            strokeColor: icon.color
            strokeWidth: 1.2
            joinStyle: ShapePath.RoundJoin
            capStyle: ShapePath.RoundCap
            PathSvg { path: icon.drawings[icon.name] }
        }
    }
}
