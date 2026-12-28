// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

Rectangle {
    id: root
    color: GlassTheme.window
    property real scroll: 0
    readonly property var names: ["Archive.zip", "Budget.xlsx", "Cover.png", "Design.md", "Invoice.pdf", "Keys.txt", "Letter.docx", "Notes.md"]
    readonly property var files: Array.from({length: 5 * names.length}, (none, index) => {
        const name = names[index % names.length]
        return { name: name.replace(".", " " + (1 + index % 5) + "."), size: (index * 37 % 11 + 1) * 128, kind: name.split(".")[1].toUpperCase(), symbol: index % 3 ? "file" : "star" }
    })

    Toolbar {
        id: bar
        width: parent.width
        title: "Documents"
        subtitle: table.count + " items"
        leading: ToolGroup {
            ToolButton { icon.name: "back" }
            ToolButton { icon.name: "forward"; separated: true }
        }
        SearchField { width: 180; placeholderText: "Search" }
    }
    Table {
        id: table
        bar: bar
        anchors.fill: parent
        anchors.topMargin: bar.height
        anchors.bottomMargin: 64
        Component.onCompleted: Qt.callLater(() => bar.view.contentY += root.scroll)
        focus: true
        columns: [
            TableColumn {
                title: "Name"; role: "name"; width: 240; minimumWidth: 100; fills: true
                cell: TableCell {
                    id: cell
                    leading: Symbol {
                        name: cell.entry?.symbol ?? "file"
                        y: (parent.height - height) / 2
                        color: cell.accented ? GlassTheme.accentLabel : GlassTheme.accent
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
