// SPDX-License-Identifier: MIT
import QtQuick

// Around a control that has the focus and was reached with the keyboard.
Rectangle {
    required property bool shown
    property real cornerRadius: 0
    visible: shown
    anchors.fill: parent
    anchors.margins: -border.width
    radius: cornerRadius + border.width
    color: "transparent"
    border.width: 3
    border.color: GlassTheme.focusRing
}
