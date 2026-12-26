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
            color: GlassTheme.dark ? (control.down ? "#e6e6e6" : "#808080") : (control.down ? "#7f7f7f" : "#bfbfbf")
        }
        rotation: control.checked ? 90 : 0
        // As long as the rows below take to come out in the lists of SwiftUI.
        Behavior on rotation {
            enabled: !GlassTheme.reduceMotion
            NumberAnimation { duration: 250; easing.type: Easing.BezierSpline; easing.bezierCurve: [0.25, 0.1, 0.25, 1, 1, 1] }
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: 3 * GlassTheme.unit
        }
    }
}
