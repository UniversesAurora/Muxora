// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// A symbol to press, without a border: for the rows of a list.
T.AbstractButton {
    id: control
    property string tip
    property bool filled: false
    property real size: 16 * GlassTheme.unit
    property bool accented: false // On the accent color.
    readonly property color ink: accented ? (down ? GlassTheme.accentLabel : GlassTheme.accentSecondaryLabel)
        : !enabled ? GlassTheme.disabledLabel : down ? GlassTheme.label : GlassTheme.secondaryLabel

    implicitWidth: size + 8 * GlassTheme.unit
    implicitHeight: size + 4 * GlassTheme.unit
    focusPolicy: Qt.NoFocus
    Accessible.name: tip
    ToolTip {
        visible: control.hovered && control.tip !== ""
        text: control.tip
    }
    contentItem: Item {
        Symbol {
            x: (parent.width - width) / 2
            y: (parent.height - height) / 2
            name: control.icon.name
            filled: control.filled
            size: control.size
            color: control.ink
        }
    }
    background: Item {
        FocusRing {
            shown: control.visualFocus
            cornerRadius: 5 * GlassTheme.unit
        }
    }
}
