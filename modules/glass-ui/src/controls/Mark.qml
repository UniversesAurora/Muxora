// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Shapes

// A small sign made of lines, such as a check mark. `path` is in units of
// the item's size.
Shape {
    id: root
    required property string path
    property color color: GlassTheme.label
    property real thickness: 1.5 * GlassTheme.unit
    preferredRendererType: Shape.CurveRenderer
    ShapePath {
        strokeColor: root.color
        strokeWidth: root.thickness
        fillColor: "transparent"
        capStyle: ShapePath.RoundCap
        joinStyle: ShapePath.RoundJoin
        scale: Qt.size(root.width, root.height)
        PathSvg { path: root.path }
    }
}
