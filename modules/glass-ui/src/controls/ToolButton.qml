// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// A button in a ToolGroup.
T.ToolButton {
    id: control
    readonly property ToolGroup group: parent?.parent as ToolGroup
    // A line that parts it from the button before.
    property bool separated: false

    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitHeight: group?.buttonHeight ?? 28
    implicitWidth: Math.max(implicitHeight, implicitContentWidth + leftPadding + rightPadding)
    padding: 0
    horizontalPadding: 12
    onDownChanged: {
        if (!group) return
        if (down) group.pressedButton = control
        else if (group.pressedButton === control) group.pressedButton = null
    }

    contentItem: Text {
        text: control.text
        font: control.font
        color: control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Item {
        Rectangle {
            anchors.fill: parent
            anchors.margins: 2
            visible: (control.hovered && control.enabled) || control.checked
            radius: height / 2
            color: control.checked ? GlassTheme.ink(GlassTheme.dark ? 0.1 : 0.07) : GlassTheme.glassHover
        }
        Rectangle {
            y: (parent.height - height) / 2
            visible: control.separated
            width: 1
            height: 20
            color: GlassTheme.ink(GlassTheme.dark ? 0.27 : 0.2)
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: height / 2
        }
    }
}
