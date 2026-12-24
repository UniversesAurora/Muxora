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
    spacing: 4

    contentItem: Text {
        text: control.text
        font: control.font
        color: !control.enabled ? GlassTheme.disabledLabel
             : control.accented ? GlassTheme.accentLabel
             : control.destructive ? GlassTheme.destructive : GlassTheme.label
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Item {
        Rectangle {
            anchors.fill: parent
            visible: !control.backdrop && (!control.flat || control.down || control.accented)
            opacity: control.enabled ? 1 : GlassTheme.disabledFill
            radius: control.cornerRadius
            color: control.accented ? (control.destructive ? GlassTheme.destructive : GlassTheme.accent) : GlassTheme.fill
            Rectangle {
                anchors.fill: parent
                visible: control.down
                radius: parent.radius
                color: GlassTheme.pressed
            }
        }
        Loader {
            anchors.fill: parent
            active: control.backdrop !== null
            sourceComponent: Glass {
                backdrop: control.backdrop
                material: control.material
                dark: GlassTheme.dark
                opaqueness: GlassTheme.opaqueness
                state: control.Window.active ? GlassMaterial.Active : GlassMaterial.Inactive
                tint: control.accented ? (control.destructive ? GlassTheme.destructive : GlassTheme.accent) : "transparent"
                flexItem: control
                pressed: control.down && !GlassTheme.reduceMotion
                pressPoint: Qt.point(control.pressX, control.pressY)
                Rectangle {
                    anchors.fill: parent
                    visible: control.hovered && control.enabled && !control.accented
                    radius: height / 2
                    color: GlassTheme.glassHover
                }
            }
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: control.cornerRadius
        }
    }
}
