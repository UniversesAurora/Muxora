// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import GlassUi

// The card of a sheet, for one that is a window of its own. See Sheet.
Item {
    // That the shadow needs around the card.
    readonly property real room: 64 * GlassTheme.unit

    RectangularShadow {
        anchors.fill: parent
        radius: 16 * GlassTheme.unit
        blur: 40 * GlassTheme.unit
        offset.y: 21.5 * GlassTheme.unit
        color: Qt.rgba(0, 0, 0, GlassTheme.dark ? 0.45 : 0.219)
    }
    RoundRect {
        anchors.fill: parent
        radius: 16 * GlassTheme.unit
        color: GlassTheme.window
        borderWidth: 0.5
        borderColor: GlassTheme.panelBorder
    }
}
