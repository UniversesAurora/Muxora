// SPDX-License-Identifier: MIT
import QtQuick

// What a Table shows in one column of a row: the text of the column's role,
// after `leading` and before `trailing`.
Item {
    id: root
    // Set by the table.
    property var entry: null // The row in the model.
    property string role
    property bool accented: false // On the accent color.

    property alias text: label.text
    property alias label: label
    property alias leading: before.data
    property alias trailing: after.data

    Row {
        id: before
        height: parent.height
        rightPadding: width > 0 ? 6 * GlassTheme.unit : 0
    }
    Label {
        id: label
        x: before.width
        width: Math.min(implicitWidth, root.width - before.width - after.width)
        height: parent.height
        text: String(root.entry?.[root.role] ?? "")
        color: root.accented ? "white" : enabled ? GlassTheme.label : GlassTheme.disabledLabel
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    Row {
        id: after
        x: label.x + label.width
        height: parent.height
    }
}
