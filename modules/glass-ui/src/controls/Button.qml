// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A push button. `highlighted` marks the one the Enter key presses. With a
// `backdrop` it is a glass capsule that gives way under the pointer.
T.Button {
    id: control
    property int controlSize: GlassTheme.Regular
    property BackdropItem backdrop
    property int material: GlassMaterial.Regular
    // Deletes something, or cannot be undone.
    property bool destructive: false

    readonly property bool accented: (highlighted || checked) && Window.active
    readonly property real cornerRadius: backdrop ? height / 2 : Math.min(height / 2, GlassTheme.radiusOf(controlSize))

    font: GlassTheme.fontOf(controlSize)
    implicitHeight: GlassTheme.heightOf(controlSize)
    implicitWidth: Math.max(implicitHeight, implicitContentWidth + leftPadding + rightPadding)
    padding: 0
    horizontalPadding: GlassTheme.bySize(controlSize, 8, 10, 12, 14)
    spacing: 4 * GlassTheme.unit

    PressHold { id: hold }

    Keys.onPressed: event => {
        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
            && (event.modifiers & ~Qt.KeypadModifier) === Qt.NoModifier) {
            event.accepted = true
            if (!event.isAutoRepeat || control.autoRepeat) control.click()
        }
    }

    contentItem: ButtonFace {
        button: control
        glass: pane.item as Glass
        color: !control.enabled ? GlassTheme.disabledLabel
             : control.accented ? (control.destructive ? GlassTheme.onColor(GlassTheme.destructive) : GlassTheme.accentLabel)
             : control.backdrop && !control.Window.active ? GlassTheme.inactiveGlassLabel
             : control.destructive ? GlassTheme.destructive : control.backdrop ? GlassTheme.glassLabel : GlassTheme.label
    }

    background: Item {
        RoundRect {
            anchors.fill: parent
            visible: !control.backdrop && (!control.flat || control.down || control.accented)
            opacity: control.enabled ? 1 : GlassTheme.disabledFill
            radius: control.cornerRadius
            color: control.accented ? (control.destructive ? GlassTheme.destructive : GlassTheme.accent) : GlassTheme.fill
            RoundRect {
                anchors.fill: parent
                visible: control.down
                radius: parent.radius
                color: GlassTheme.pressed
            }
        }
        Loader {
            id: pane
            anchors.fill: parent
            active: control.backdrop !== null
            sourceComponent: Glass {
                backdrop: control.backdrop
                material: control.material
                dark: GlassTheme.dark
                opaqueness: GlassTheme.opaqueness
                unit: GlassTheme.unit
                state: control.Window.active ? GlassMaterial.Active : GlassMaterial.Inactive
                tint: control.accented ? (control.destructive ? GlassTheme.destructive : GlassTheme.accent) : "transparent"
                flexItem: control
                pressed: hold.held && !GlassTheme.reduceMotion
                pressPoint: hold.position
                brightness: control.hovered && !hold.held && control.enabled && !control.accented ? GlassTheme.glassLight : 0
                Behavior on brightness { NumberAnimation { duration: GlassTheme.hoverFade } }
            }
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: control.cornerRadius
        }
    }
}
