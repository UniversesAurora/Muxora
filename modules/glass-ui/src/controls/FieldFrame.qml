// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The background of anything one types into: glass over a `backdrop`, else plain.
Item {
    id: root
    required property Item field
    property real cornerRadius: 6 * GlassTheme.unit
    property BackdropItem backdrop
    property bool invalid: false
    opacity: field.enabled ? 1 : GlassTheme.disabledFill
    RoundRect {
        anchors.fill: parent
        anchors.margins: -1
        visible: !root.backdrop
        radius: root.cornerRadius + 1
        color: "transparent"
        borderWidth: 1
        borderColor: root.invalid ? GlassTheme.destructive : GlassTheme.fieldBorder
    }
    RoundRect {
        anchors.fill: parent
        radius: root.cornerRadius
        visible: !root.backdrop
        color: GlassTheme.field
    }
    Loader {
        anchors.fill: parent
        active: root.backdrop !== null
        sourceComponent: Glass {
            backdrop: root.backdrop
            radius: root.cornerRadius
            dark: GlassTheme.dark
            opaqueness: GlassTheme.opaqueness
            unit: GlassTheme.unit
            state: Window.active ? GlassMaterial.Active : GlassMaterial.Inactive
        }
    }
    // Fields show the focus however they got it: it is where typing goes.
    FocusRing {
        shown: root.field.activeFocus
        cornerRadius: root.cornerRadius
    }
}
