// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A white symbol on a colored tile, as in the sidebar of System Settings.
RoundRect {
    id: root
    required property string name

    width: 20 * GlassTheme.unit
    height: width
    radius: 0.27 * width
    // A little light from above.
    RoundRect {
        anchors.fill: parent
        radius: parent.radius
        color: "transparent"
        borderWidth: 0.5 * GlassTheme.unit
        borderColor: Qt.rgba(1, 1, 1, 0.14)
    }
    Symbol {
        x: (parent.width - width) / 2
        y: (parent.height - height) / 2
        name: root.name
        filled: true
        size: 0.7 * root.width
        color: "white"
    }
}
