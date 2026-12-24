// SPDX-License-Identifier: MIT
import QtQuick

// The bar over a page: `leading` tool groups, its title, and more groups at
// the end. The title gives way to them.
Item {
    id: root
    property alias title: label.text
    property alias leading: before.data
    default property alias groups: after.data
    readonly property alias ground: ground // What the glass of the groups lies over.

    implicitHeight: 52 * GlassTheme.unit

    GlassBackdrop {
        id: ground
        anchors.fill: parent
        Rectangle {
            anchors.fill: parent
            color: GlassTheme.window
        }
    }
    Row {
        id: before
        x: 12 * GlassTheme.unit
        anchors.verticalCenter: parent.verticalCenter
        spacing: 8 * GlassTheme.unit
    }
    Label {
        id: label
        x: before.width > 0 ? before.x + before.width + 12 * GlassTheme.unit : 20 * GlassTheme.unit
        width: Math.max(0, after.x - x - 12 * GlassTheme.unit)
        height: parent.height
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        font.pixelSize: 15 * GlassTheme.unit
        font.weight: Font.DemiBold
        opacity: 0.83
    }
    Row {
        id: after
        x: parent.width - width - 12 * GlassTheme.unit
        anchors.verticalCenter: parent.verticalCenter
        spacing: 8 * GlassTheme.unit
    }
}
