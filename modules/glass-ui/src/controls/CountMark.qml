// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// How many tabs come along, at the corner as on all that is dragged on macOS.
RoundRect {
    id: root
    required property int count
    visible: count > 1
    anchors { right: parent.right; top: parent.top; margins: -4 * GlassTheme.unit }
    width: Math.max(height, number.implicitWidth + 8 * GlassTheme.unit)
    height: 16 * GlassTheme.unit
    radius: height / 2
    color: GlassTheme.destructive
    Text {
        id: number
        anchors.centerIn: parent
        text: root.count
        color: "white"
        font: ControlFont.sized(GlassTheme.baseFont, 11 * GlassTheme.unit)
    }
}
