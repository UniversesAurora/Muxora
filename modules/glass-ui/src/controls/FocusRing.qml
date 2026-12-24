// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Around a control that has the focus and was reached with the keyboard. It
// closes in as a wide pale band, whose inner edge stays on the control, and
// leaves at once. The figures are of a recording of macOS 27.
RoundRect {
    id: root
    required property bool shown
    property real cornerRadius: 0
    property real spread: 0 // beyond its width at rest
    anchors.fill: parent
    anchors.margins: -borderWidth
    radius: cornerRadius + borderWidth
    color: "transparent"
    borderWidth: 3 * GlassTheme.unit + spread
    borderColor: GlassTheme.focusRing
    visible: shown
    onShownChanged: if (shown && !GlassTheme.reduceMotion) appear.restart()
    ParallelAnimation {
        id: appear
        NumberAnimation {
            target: root
            property: "spread"
            from: 30 * GlassTheme.unit
            to: 0
            duration: 267
            easing.type: Easing.OutQuad
        }
        NumberAnimation { target: root; property: "opacity"; from: 0; to: 1; duration: 267; easing.type: Easing.InQuad }
    }
}
