// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// Shows or hides what is below it; `checked` is open.
T.AbstractButton {
    id: control
    checkable: true
    Accessible.expandable: true
    Accessible.expanded: checked
    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: implicitContentWidth
    implicitHeight: Math.max(16 * GlassTheme.unit, implicitContentHeight)
    contentItem: Label {
        leftPadding: 16 * GlassTheme.unit
        text: control.text
        font: control.font
        verticalAlignment: Text.AlignVCenter
    }
    indicator: DisclosureMark {
        y: (control.height - height) / 2
        open: control.checked
        color: GlassTheme.dark ? (control.down ? "#e6e6e6" : "#808080") : (control.down ? "#7f7f7f" : "#bfbfbf")
        FocusRing {
            shown: control.visualFocus
            cornerRadius: 3 * GlassTheme.unit
        }
    }
}
