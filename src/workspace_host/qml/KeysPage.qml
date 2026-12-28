import QtQuick
import GlassUi

// The private keys that the user may log in with.
Page {
    id: root
    required property QtObject keys
    property string selected // Its reference.
    readonly property bool renames: selected.startsWith("muxora-key:") // Can have another name.

    onVisibleChanged: if (visible) keys.read()
    Connections {
        target: root.keys
        function onUpdated() {
            table.currentIndex = root.keys.rowOf(root.selected)
            if (table.currentIndex < 0) root.selected = ""
        }
    }

    Toolbar {
        id: bar
        width: parent.width
        title: qsTranslate("Muxora", "Private keys")
        ToolGroup {
            ToolButton {
                objectName: "KeyNew"
                enabled: !root.keys.generating
                icon.name: "add"
                tip: root.keys.generating ? qsTranslate("Muxora", "Creating key…") : qsTranslate("Muxora", "New key…")
                onClicked: root.keys.create()
            }
            ToolButton {
                objectName: "KeyImport"
                separated: true
                icon.name: "download"
                tip: qsTranslate("Muxora", "Import…")
                onClicked: root.keys.import()
            }
        }
        ToolGroup {
            enabled: root.selected !== ""
            ToolButton {
                objectName: "KeyCopy"
                icon.name: "copy"
                tip: qsTranslate("Muxora", "Copy the public key")
                onClicked: root.keys.copyPublicKey(root.selected)
            }
            ToolButton {
                objectName: "KeyRename"
                separated: true
                enabled: root.renames
                icon.name: "edit"
                tip: qsTranslate("Muxora", "Rename…")
                onClicked: root.keys.rename(root.selected)
            }
            ToolButton {
                objectName: "KeyMove"
                separated: true
                icon.name: "move"
                tip: qsTranslate("Muxora", "Move…")
                onClicked: root.keys.move(root.selected)
            }
            ToolButton {
                objectName: "KeyRemove"
                separated: true
                icon.name: "trash"
                tip: qsTranslate("Muxora", "Delete…")
                onClicked: root.keys.remove(root.selected)
            }
        }
    }
    Table {
        id: table
        objectName: "KeysList"
        bar: bar
        y: bar.height
        width: parent.width
        height: parent.height - y
        visible: count > 0
        focus: true
        model: root.keys
        onSelectionRequested: root.selected = currentEntry?.reference ?? ""
        onActivated: if (root.renames) root.keys.rename(root.selected)
        Keys.onDeletePressed: if (root.selected) root.keys.remove(root.selected)
        columns: [
            TableColumn {
                title: qsTranslate("Muxora", "Name")
                role: "name"
                width: 150
                fills: true
                sortable: false
                cell: TableCell {
                    id: name
                    leading: Symbol {
                        name: "key"
                        shaded: true
                        y: (parent.height - height) / 2
                        color: name.accented ? GlassTheme.accentLabel : GlassTheme.accent
                    }
                }
            },
            TableColumn {
                title: qsTranslate("Muxora", "Type")
                role: "type"
                width: 110
                sortable: false
                secondary: true
            },
            TableColumn {
                title: qsTranslate("Muxora", "Fingerprint")
                role: "fingerprint"
                width: 190
                fills: true
                sortable: false
                secondary: true
                shown: table.width > 640 * GlassTheme.unit
            },
            TableColumn {
                title: qsTranslate("Muxora", "Place")
                role: "where"
                width: 120
                fills: true
                sortable: false
                secondary: true
                shown: table.width > 480 * GlassTheme.unit
            },
            TableColumn {
                title: qsTranslate("Muxora", "Used by")
                role: "sessions"
                width: 120
                fills: true
                sortable: false
                secondary: true
                shown: table.width > 360 * GlassTheme.unit
            },
            TableColumn {
                title: qsTranslate("Muxora", "Last used by others")
                role: "used"
                width: 160
                fills: true
                sortable: false
                secondary: true
                shown: table.width > 820 * GlassTheme.unit
            }
        ]
        menu: Menu {
            MenuItem {
                text: qsTranslate("Muxora", "Copy the public key")
                onTriggered: root.keys.copyPublicKey(root.selected)
            }
            MenuSeparator {}
            MenuItem {
                text: qsTranslate("Muxora", "Rename…")
                enabled: root.renames
                onTriggered: root.keys.rename(root.selected)
            }
            MenuItem {
                text: qsTranslate("Muxora", "Move…")
                onTriggered: root.keys.move(root.selected)
            }
            MenuSeparator {}
            MenuItem {
                text: qsTranslate("Muxora", "Delete…")
                onTriggered: root.keys.remove(root.selected)
            }
        }
    }
    EmptyNote {
        visible: table.count === 0
        symbol: "key"
        title: qsTranslate("Muxora", "No private keys")
        detail: qsTranslate("Muxora", "With one you log in without a password.")
        Button {
            enabled: !root.keys.generating
            text: root.keys.generating ? qsTranslate("Muxora", "Creating key…") : qsTranslate("Muxora", "New key…")
            onClicked: root.keys.create()
        }
    }
}
