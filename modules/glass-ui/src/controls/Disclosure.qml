// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// Shows or hides what is below it; `checked` is open.
T.AbstractButton {
    id: control
    checkable: true
    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: implicitContentWidth
    implicitHeight: Math.max(16, implicitContentHeight)
    contentItem: Label {
        leftPadding: 16
        text: control.text
        font: control.font
        verticalAlignment: Text.AlignVCenter
    }
    indicator: Item {
        y: (control.height - height) / 2
        width: 12
        height: 12
        Mark {
            anchors.centerIn: parent
            anchors.alignWhenCentered: false
            width: 4.5
            height: 8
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
            cornerRadius: 3
        }
    }
}
