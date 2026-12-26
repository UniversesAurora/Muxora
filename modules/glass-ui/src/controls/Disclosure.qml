// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// Shows or hides what is below it; `checked` is open.
T.AbstractButton {
    id: control
    checkable: true
    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: implicitContentWidth
    implicitHeight: Math.max(16 * GlassTheme.unit, implicitContentHeight)
    contentItem: Label {
        leftPadding: 16 * GlassTheme.unit
        text: control.text
        font: control.font
        verticalAlignment: Text.AlignVCenter
    }
    indicator: Item {
        y: (control.height - height) / 2
        width: 12 * GlassTheme.unit
        height: 12 * GlassTheme.unit
        Mark {
            anchors.centerIn: parent
            anchors.alignWhenCentered: false
            anchors.horizontalCenterOffset: 0.5 * GlassTheme.unit
            width: 3.5 * GlassTheme.unit
            height: 7 * GlassTheme.unit
            thickness: 1.4 * GlassTheme.unit
            path: "M 0 0 L 1 0.5 L 0 1"
            readonly property bool dark: control.down || turning.running
            color: GlassTheme.dark ? (dark ? "#e6e6e6" : "#808080") : (dark ? "#7f7f7f" : "#bfbfbf")
        }
        rotation: control.checked ? 90 : 0
        // Not smooth on macOS either: one picture halfway, drawn as pressed.
        Behavior on rotation {
            enabled: !GlassTheme.reduceMotion
            SequentialAnimation {
                id: turning
                PauseAnimation { duration: 80 }
                PropertyAction { value: 45 }
                PauseAnimation { duration: 75 }
                PropertyAction {}
            }
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: 3 * GlassTheme.unit
        }
    }
}
