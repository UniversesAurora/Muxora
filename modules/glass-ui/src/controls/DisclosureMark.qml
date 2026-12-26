// SPDX-License-Identifier: MIT
import QtQuick

// The arrow of what can be opened. It turns down as that opens.
Item {
    id: root
    property bool open: false
    property alias color: mark.color
    property real unit: GlassTheme.unit
    implicitWidth: 12 * unit
    implicitHeight: 12 * unit
    rotation: open ? 90 : 0
    // As long as the rows below take to come out in the lists of SwiftUI.
    Behavior on rotation {
        enabled: !GlassTheme.reduceMotion
        NumberAnimation { duration: 250; easing.type: Easing.BezierSpline; easing.bezierCurve: [0.25, 0.1, 0.25, 1, 1, 1] }
    }
    Mark {
        id: mark
        anchors.centerIn: parent
        anchors.alignWhenCentered: false
        anchors.horizontalCenterOffset: 0.5 * root.unit
        width: 3.5 * root.unit
        height: 7 * root.unit
        thickness: 1.4 * root.unit
        path: "M 0 0 L 1 0.5 L 0 1"
    }
}
