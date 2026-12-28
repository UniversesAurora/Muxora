// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A button in a ToolGroup.
T.ToolButton {
    id: control
    readonly property ToolGroup group: parent?.parent as ToolGroup
    // A line that parts it from the button before.
    property bool separated: false
    // What it does, where it shows only an icon.
    property string tip
    // Whether it is there at all; in a Toolbar it may still go into the menu of
    // what has no room, the essential ones last.
    property bool wanted: true
    property bool essential: false
    visible: wanted && !(group?.parent?.parent as Toolbar)?.crowdedOut.includes(control)

    Accessible.name: tip || text
    ToolTip {
        visible: control.hovered && control.tip !== ""
        text: control.tip
    }
    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitHeight: group?.buttonHeight ?? 28 * GlassTheme.unit
    implicitWidth: Math.max(implicitHeight, implicitContentWidth + leftPadding + rightPadding)
    padding: 0
    horizontalPadding: 12 * GlassTheme.unit
    spacing: 6 * GlassTheme.unit

    contentItem: ButtonFace {
        button: control
        glass: control.group
        color: control.enabled ? GlassTheme.glassLabel : GlassTheme.disabledLabel
    }
    background: Item {
        RoundRect {
            anchors.fill: parent
            anchors.margins: 2 * GlassTheme.unit
            visible: control.checked
            radius: height / 2
            color: GlassTheme.ink(GlassTheme.dark ? 0.1 : 0.07)
        }
        RoundRect {
            anchors.fill: parent
            anchors.margins: 2 * GlassTheme.unit
            // Alone in its glass it is that which is lit and moves.
            readonly property bool shown: control.down ? !control.group?.single || GlassTheme.reduceMotion
                : control.hovered && !control.group?.single && control.enabled && !control.checked
            visible: opacity > 0
            opacity: shown ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: GlassTheme.hoverFade } }
            radius: height / 2
            additive: GlassTheme.dark
            // Blending takes no light away; on light glass this comes close.
            color: GlassTheme.dark ? Qt.rgba(1, 1, 1, control.down ? 0.11 : GlassTheme.glassLight) : Qt.rgba(0, 0, 0, -1.3 * GlassTheme.glassLight)
        }
        Rectangle {
            y: (parent.height - height) / 2
            visible: control.separated
            width: 1
            height: 20 * GlassTheme.unit
            color: GlassTheme.ink(GlassTheme.dark ? 0.27 : 0.2)
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: height / 2
        }
    }
}
