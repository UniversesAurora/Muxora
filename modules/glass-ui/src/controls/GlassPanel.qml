// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import GlassUi

// What a popup lies on: glass over the backdrop, or a plain panel without
// one.
Item {
    id: root
    property BackdropItem backdrop
    property int material: GlassMaterial.Menu
    property real cornerRadius: 12
    property real formed: 1
    // Of the pointer of a popover; see Glass.
    property var arrowTip: null

    Loader {
        anchors.fill: parent
        active: root.backdrop !== null
        sourceComponent: Glass {
            backdrop: root.backdrop
            material: root.material
            radius: root.cornerRadius
            formed: root.formed
            arrowTip: root.arrowTip
            dark: GlassTheme.dark
            opaqueness: GlassTheme.opaqueness
        }
    }
    Loader {
        anchors.fill: parent
        active: root.backdrop === null
        sourceComponent: Item {
            RectangularShadow {
                anchors.fill: parent
                radius: root.cornerRadius
                blur: 34
                offset.y: 8
                color: Qt.rgba(0, 0, 0, GlassTheme.dark ? 0.4 : 0.2)
            }
            Rectangle {
                anchors.fill: parent
                radius: root.cornerRadius
                color: GlassTheme.panel
                border.width: 1
                border.color: GlassTheme.panelBorder
            }
        }
    }
}
