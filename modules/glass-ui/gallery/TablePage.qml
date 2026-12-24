// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

Rectangle {
    id: root
    color: GlassTheme.window
    readonly property var files: ["Archive.zip", "Budget.xlsx", "Cover.png", "Design.md", "Invoice.pdf", "Keys.txt", "Letter.docx", "Notes.md"]
        .map((name, index) => ({ name: name, size: (index * 37 % 11 + 1) * 128, kind: name.split(".")[1].toUpperCase(), symbol: index % 3 ? "file" : "star" }))

    Table {
        id: table
        anchors.fill: parent
        anchors.bottomMargin: 64
        focus: true
        columns: [
            TableColumn {
                title: "Name"; role: "name"; width: 240; minimumWidth: 100; fills: true
                cell: TableCell {
                    id: cell
                    leading: Symbol {
                        name: cell.entry?.symbol ?? "file"
                        y: (parent.height - height) / 2
                        color: cell.accented ? "white" : GlassTheme.accent
                    }
                }
            },
            TableColumn { title: "Size"; role: "size"; width: 90 },
            TableColumn { title: "Kind"; role: "kind"; width: 90 }
        ]
        sortRole: "name"
        model: root.files.slice().sort((a, b) => {
            const left = a[sortRole], right = b[sortRole]
            return (left < right ? -1 : left > right ? 1 : 0) * (sortDescending ? -1 : 1)
        })
        onSortRequested: (role, descending) => { sortRole = role; sortDescending = descending }
        menu: Menu {
            MenuItem { text: "Open"; icon.name: "folder" }
            MenuItem { text: "Delete"; icon.name: "trash" }
        }
    }
}
