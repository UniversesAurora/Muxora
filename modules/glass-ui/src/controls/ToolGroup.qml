// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A glass capsule with the tool buttons put into it. A press on any of them
// moves the whole capsule.
Glass {
    id: root
    default property alias buttons: row.data
    // Over the bar that it is in, if any.
    backdrop: (parent?.parent as Toolbar)?.ground ?? null
    property real buttonHeight: 36 * GlassTheme.unit

    // The button that a press began on, until the release.
    readonly property T.ToolButton heldButton: {
        const button = hold.held ? row.childAt(hold.start.x, hold.start.y) as T.ToolButton : null
        return button?.enabled ? button : null
    }
    readonly property bool single: row.visibleChildren.length === 1

    implicitWidth: row.implicitWidth
    implicitHeight: buttonHeight
    dark: GlassTheme.dark
    opaqueness: GlassTheme.opaqueness
    unit: GlassTheme.unit
    state: Window.active ? GlassMaterial.Active : GlassMaterial.Inactive
    pressed: heldButton !== null && !GlassTheme.reduceMotion
    pressPoint: hold.position
    Row {
        id: row
        height: parent.height
    }
    // Above the buttons: the one that takes the press ends its way.
    Item {
        anchors.fill: parent
        PressHold { id: hold }
    }
}
