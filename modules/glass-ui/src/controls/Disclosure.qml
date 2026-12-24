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
            width: 4.5 * GlassTheme.unit
            height: 8 * GlassTheme.unit
            path: "M 0 0 L 1 0.5 L 0 1"
            color: control.down ? GlassTheme.label : GlassTheme.secondaryLabel
        }
        rotation: control.checked ? 90 : 0
        Behavior on rotation {
            enabled: !GlassTheme.reduceMotion
            NumberAnimation { duration: 200; easing.type: Easing.InOutQuad }
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: 3 * GlassTheme.unit
        }
    }
}
