// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The background of anything one types into.
Item {
    id: root
    required property Item field
    property real cornerRadius: 6 * GlassTheme.unit
    opacity: field.enabled ? 1 : GlassTheme.disabledFill
    RoundRect {
        anchors.fill: parent
        anchors.margins: -1
        radius: root.cornerRadius + 1
        color: "transparent"
        borderWidth: 1
        borderColor: GlassTheme.fieldBorder
    }
    RoundRect {
        anchors.fill: parent
        radius: root.cornerRadius
        color: GlassTheme.field
    }
    // Fields show the focus however they got it: it is where typing goes.
    FocusRing {
        shown: root.field.activeFocus
        cornerRadius: root.cornerRadius
    }
}
