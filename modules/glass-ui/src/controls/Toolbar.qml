// SPDX-License-Identifier: MIT
import QtQuick

// The bar over a page: `leading` tool groups, its title with a line below it,
// and more groups at the end. The title gives way to them. It has to lie over
// the view below, which goes on under it as ScrollEdge says.
Item {
    id: root
    property alias title: label.text
    property alias subtitle: below.text
    property alias leading: before.data
    default property alias groups: after.data
    readonly property alias ground: ground // What the glass of the groups lies over.
    // What scrolls under it, and the height of a header between the two.
    property Flickable view: null
    property real headerHeight: 0

    implicitHeight: 52 * GlassTheme.unit
    z: view ? 1 : 0

    GlassBackdrop {
        id: ground
        width: parent.width
        height: parent.height + (root.view?.visible ? root.headerHeight : 0)
        Rectangle {
            anchors.fill: parent
            color: GlassTheme.window
        }
        ScrollEdge {
            anchors.fill: parent
            view: root.view
            strong: root.headerHeight > 0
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
        // Dots alone say nothing.
        visible: width >= Math.min(implicitWidth, 48 * GlassTheme.unit)
        height: below.text ? 30 * GlassTheme.unit : parent.height
        bottomPadding: below.text ? -8 * GlassTheme.unit : 0
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        font.pixelSize: (below.text ? 13 : 15) * GlassTheme.unit
        font.weight: Font.DemiBold
        opacity: 0.83
    }
    Label {
        id: below
        x: label.x
        y: 27 * GlassTheme.unit
        width: label.width
        visible: label.visible
        elide: Text.ElideRight
        font: GlassTheme.fontOf(GlassTheme.Small)
        color: GlassTheme.secondaryLabel
    }
    Row {
        id: after
        x: parent.width - width - 12 * GlassTheme.unit
        anchors.verticalCenter: parent.verticalCenter
        spacing: 8 * GlassTheme.unit
    }
}
