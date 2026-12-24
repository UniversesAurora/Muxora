import QtQuick
import GlassUi

// The private keys that the user may log in with.
FocusScope {
    id: root
    required property QtObject keys
    readonly property string selected: table.currentEntry?.reference ?? ""
    readonly property bool renames: selected.startsWith("muxora-key:") // Can have another name.

    onVisibleChanged: if (visible) keys.read()
    // The same key again after the list was read anew.
    property string kept
    Connections {
        target: root.keys
        function onModelAboutToBeReset() { root.kept = root.selected }
        function onModelReset() { table.currentIndex = root.keys.rowOf(root.kept) }
    }

    Rectangle {
        anchors.fill: parent
        color: GlassTheme.window
    }
    Toolbar {
        id: bar
        width: parent.width
        title: qsTranslate("Muxora", "Private keys")
        ToolGroup {
            ToolButton {
                objectName: "KeyNew"
                icon.name: "add"
                tip: qsTranslate("Muxora", "New key…")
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
        y: bar.height
        width: parent.width
        height: parent.height - y
        visible: count > 0
        focus: true
        model: root.keys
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
            text: qsTranslate("Muxora", "New key…")
            onClicked: root.keys.create()
        }
    }
}
