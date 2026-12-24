// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A glass capsule with the tool buttons put into it. A press on any of them
// moves the whole capsule.
Glass {
    id: root
    default property alias buttons: row.data
    property real buttonHeight: 36

    implicitWidth: row.implicitWidth
    implicitHeight: buttonHeight
    dark: GlassTheme.dark
    opaqueness: GlassTheme.opaqueness
    state: Window.active ? GlassMaterial.Active : GlassMaterial.Inactive
    pressed: hold.held && (row.childAt(hold.start.x, hold.start.y)?.enabled ?? false) && !GlassTheme.reduceMotion
    pressPoint: hold.position
    PressHold { id: hold }
    Row {
        id: row
        height: parent.height
    }
}
