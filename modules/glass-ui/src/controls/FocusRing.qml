// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Around a control that has the focus and was reached with the keyboard.
RoundRect {
    required property bool shown
    property real cornerRadius: 0
    visible: shown
    anchors.fill: parent
    anchors.margins: -borderWidth
    radius: cornerRadius + borderWidth
    color: "transparent"
    borderWidth: 3
    borderColor: GlassTheme.focusRing
}
