// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A glass capsule with the tool buttons put into it. A press on any of them
// moves the whole capsule.
Glass {
    id: root
    default property alias buttons: row.data
    property real buttonHeight: 36
    // The button pressed, by itself.
    property Item pressedButton: null

    implicitWidth: row.implicitWidth
    implicitHeight: buttonHeight
    dark: GlassTheme.dark
    opaqueness: GlassTheme.opaqueness
    state: Window.active ? GlassMaterial.Active : GlassMaterial.Inactive
    pressed: pressedButton !== null && !GlassTheme.reduceMotion
    pressPoint: pressedButton ? pressedButton.mapToItem(root, pressedButton.pressX, pressedButton.pressY) : Qt.point(0, 0)
    Row {
        id: row
        height: parent.height
    }
}
