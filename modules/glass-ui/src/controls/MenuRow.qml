// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The highlight and the check mark of a row in a menu.
RoundRect {
    id: root
    required property bool lit
    property bool checked: false
    radius: 6
    color: lit ? GlassTheme.accent : "transparent"
    Mark {
        x: 8.5
        y: (root.height - height) / 2
        visible: root.checked
        width: 8.5
        height: 8.5
        thickness: 1.7
        color: root.lit ? "white" : GlassTheme.label
        path: "M 0 0.58 L 0.34 1 L 1 0"
    }
}
