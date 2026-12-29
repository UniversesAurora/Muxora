// SPDX-License-Identifier: MIT
import QtQuick

// What a Table shows in one column of a row: the text of the column's role,
// after `leading` and before `trailing`.
Item {
    id: root
    // Set by the table.
    property var entry: null // The row in the model.
    property TableColumn column: null
    property bool accented: false // On the accent color.

    readonly property color ink: accented ? (column?.secondary ? GlassTheme.accentSecondaryLabel : GlassTheme.accentLabel)
        : !enabled ? GlassTheme.disabledLabel : column?.secondary ? GlassTheme.secondaryLabel : GlassTheme.label
    property alias text: label.text
    property alias label: label
    property alias leading: before.data
    property alias trailing: after.data
    // Drawn width of icon, text and trailing mark (for hit testing).
    readonly property real contentWidth: before.width + label.width + after.width
    // Width needed without eliding (for auto-fitting the column).
    readonly property real naturalWidth: before.width + label.implicitWidth + after.width

    Row {
        id: before
        x: root.column?.alignRight ? root.width - after.width - label.width - width : 0
        height: parent.height
        rightPadding: width > 0 ? 6 * GlassTheme.unit : 0
    }
    Label {
        id: label
        x: before.x + before.width
        width: Math.max(0, Math.min(implicitWidth, root.width - before.width - after.width))
        height: parent.height
        text: root.column ? root.column.textFor(root.entry) : ""
        color: root.ink
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    Row {
        id: after
        x: label.x + label.width
        height: parent.height
    }
}
