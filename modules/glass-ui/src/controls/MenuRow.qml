// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The highlight and the check mark of a row in a menu.
RoundRect {
    id: root
    required property bool lit
    property bool checked: false
    radius: 6 * GlassTheme.unit
    color: lit ? GlassTheme.accent : "transparent"
    Mark {
        x: 8.5 * GlassTheme.unit
        y: (root.height - height) / 2
        visible: root.checked
        width: 8.5 * GlassTheme.unit
        height: 8.5 * GlassTheme.unit
        thickness: 1.7 * GlassTheme.unit
        color: root.lit ? GlassTheme.accentLabel : GlassTheme.label
        path: "M 0 0.58 L 0.34 1 L 1 0"
    }
}
