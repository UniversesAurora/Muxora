// SPDX-License-Identifier: MIT
import QtQuick

// A column of a Table. Widths are in points of macOS.
QtObject {
    property string title
    // What it shows: a role of the model or a key of its objects. It also
    // names the column when the table is to be sorted by it.
    property string role
    property real width: 100
    property real minimumWidth: 48
    // Computed by the owning Table in pixels relative to the table inset.
    property real displayX: 0
    property real displayWidth: 0
    property bool shown: true
    // Whether the column applies here at all (and appears in the header menu).
    property bool available: true
    // Whether the user chose to show it; may still be hidden when there is no room.
    property bool wanted: true
    // Whether it can be turned off in the header menu.
    property bool hidable: true
    // Whether it can be dragged to another place; fixed ones stay first.
    property bool movable: true
    property bool sortable: true
    property bool secondary: false // Fainter than the rest.
    property bool alignRight: false // For amounts.
    // More than the text of the role: a TableCell.
    property Component cell: null
    // Turns a row entry into the text shown in this column, when it is not
    // simply `entry[role]`. Used by both TableCell and row accessibility.
    property var format: null
    function textFor(entry: var): string {
        if (entry === null || entry === undefined) return ""
        return String((format ? format(entry) : entry[role]) ?? "")
    }
}
