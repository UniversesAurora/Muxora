import QtQuick
import GlassUi

// Two folders and what differs between them. A click on what is to be done
// changes it.
Page {
    id: root
    required property QtObject comparison
    readonly property real unit: GlassTheme.unit
    readonly property bool locked: comparison.busy || comparison.keeping
    readonly property var actions: ({
        right: {text: qsTranslate("Muxora", "Copy to the right"), symbol: "toRight"},
        left: {text: qsTranslate("Muxora", "Copy to the left"), symbol: "toLeft"},
        remove: {text: qsTranslate("Muxora", "Delete"), symbol: "trash"},
        none: {text: qsTranslate("Muxora", "Leave as it is"), symbol: "remove"}
    })

    Connections {
        target: root.comparison
        function onColumnsChanged() { table.restoreColumns(root.comparison.columns) }
    }

    Toolbar {
        id: bar
        width: parent.width
        title: qsTranslate("Muxora", "Comparison")
        subtitle: table.count === 0 ? "" : qsTranslate("Muxora", "%1 differences").arg(table.count)
        ToolGroup {
            ToolButton {
                objectName: "CompareStart"
                enabled: !root.comparison.keeping
                icon.name: root.comparison.busy ? "stop" : "compare"
                text: root.comparison.busy ? qsTranslate("Muxora", "Stop") : qsTranslate("Muxora", "Compare")
                onClicked: root.comparison.busy ? root.comparison.stop() : root.comparison.compare()
            }
        }
        Button {
            objectName: "CompareApply"
            anchors.verticalCenter: parent.verticalCenter
            controlSize: GlassTheme.Large
            visible: table.count > 0
            enabled: root.comparison.chosen > 0
            highlighted: true
            text: qsTranslate("Muxora", "Carry out %1").arg(root.comparison.chosen)
            onClicked: root.comparison.apply()
        }
    }

    // Which folder becomes like the other.
    component Folder: Row {
        id: folder
        required property string where
        property bool taken: false // Its files are the ones that count.
        spacing: 6 * root.unit
        Symbol {
            name: "folder"
            shaded: true
            color: folder.taken ? GlassTheme.accent : GlassTheme.secondaryLabel
        }
        Label {
            width: Math.min(implicitWidth, folder.parent.width / 2 - 45 * root.unit)
            elide: Text.ElideMiddle
            text: folder.where
        }
    }
    Column {
        id: options
        x: 20 * root.unit
        y: bar.height + 4 * root.unit
        width: parent.width - 2 * x
        spacing: 12 * root.unit
        bottomPadding: 12 * root.unit
        Row {
            id: folders
            width: parent.width
            spacing: 12 * root.unit
            Folder {
                where: root.comparison.leftText
                taken: root.comparison.direction !== 1
            }
            Symbol {
                name: ["toRight", "toLeft", "transfers"][root.comparison.direction]
                rotation: root.comparison.direction === 2 ? 90 : 0
                color: GlassTheme.secondaryLabel
            }
            Folder {
                where: root.comparison.rightText
                taken: root.comparison.direction !== 0
            }
        }
        Flow {
            width: parent.width
            spacing: 12 * root.unit
            SegmentedControl {
                objectName: "CompareDirection"
                enabled: !root.locked
                width: Math.min(implicitWidth, parent.width)
                segments: [qsTranslate("Muxora", "Update the right"), qsTranslate("Muxora", "Update the left"), qsTranslate("Muxora", "Update both")]
                currentIndex: root.comparison.direction
                onActivated: index => root.comparison.direction = index
            }
            ComboBox {
                objectName: "CompareBy"
                enabled: !root.locked
                Accessible.name: qsTranslate("Muxora", "Compare")
                model: [qsTranslate("Muxora", "By time"), qsTranslate("Muxora", "By size"), qsTranslate("Muxora", "By time and size")]
                currentIndex: root.comparison.by
                onActivated: index => root.comparison.by = index
            }
        }
        CheckBox {
            objectName: "CompareRemoveExtra"
            enabled: !root.locked && root.comparison.direction !== 2
            text: qsTranslate("Muxora", "Delete what is only on the side that is updated")
            checked: root.comparison.removeExtra
            onToggled: root.comparison.removeExtra = checked
        }
        CheckBox {
            objectName: "CompareKeep"
            visible: root.comparison.canKeep || root.comparison.keeping
            enabled: !root.comparison.busy
            text: qsTranslate("Muxora", "Keep it up to date from now on")
            checked: root.comparison.keeping
            // Set once the user has confirmed it.
            onToggled: {
                const wanted = checked
                checked = Qt.binding(() => root.comparison.keeping)
                root.comparison.setKeeping(wanted)
            }
        }
    }

    Table {
        id: table
        objectName: "CompareList"
        y: options.y + options.height
        width: parent.width
        height: parent.height - y
        visible: count > 0
        focus: true
        model: root.comparison
        sortRole: root.comparison.sortRole
        sortDescending: root.comparison.sortDescending
        onSortRequested: (role, descending) => root.comparison.sortBy(role, descending)
        onColumnsEdited: root.comparison.setColumns(table.columnState())
        Component.onCompleted: table.restoreColumns(root.comparison.columns)
        Keys.onSpacePressed: if (currentIndex >= 0) root.comparison.change(currentIndex)
        columns: [
            TableColumn {
                title: qsTranslate("Muxora", "Name")
                role: "path"
                width: 220
                minimumWidth: 100
                cell: TableCell {
                    id: cell
                    label.elide: Text.ElideMiddle
                    leading: FileIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: cell.entry?.path ?? ""
                        folder: cell.entry?.folder ?? false
                        localPath: cell.entry?.localPath ?? ""
                        accented: cell.accented
                    }
                }
            },
            TableColumn {
                title: qsTranslate("Muxora", "Left")
                role: "left"
                secondary: true
                width: 150
                minimumWidth: 60
            },
            TableColumn {
                title: qsTranslate("Muxora", "Action")
                role: "action"
                width: 130
                format: entry => (root.actions[entry.action] ?? root.actions.none).text
                cell: TableCell {
                    id: todo
                    readonly property var action: root.actions[entry?.action] ?? root.actions.none
                    readonly property color tint: accented ? GlassTheme.accentLabel : entry?.action === "remove" ? GlassTheme.destructive
                        : entry?.action === "none" ? GlassTheme.secondaryLabel : GlassTheme.accent
                    label.color: tint
                    leading: Symbol {
                        anchors.verticalCenter: parent.verticalCenter
                        size: 14 * root.unit
                        name: todo.action.symbol
                        color: todo.tint
                    }
                    MouseArea {
                        objectName: "DifferenceAction"
                        anchors.fill: parent
                        hoverEnabled: true
                        Accessible.role: Accessible.Button
                        Accessible.name: todo.text
                        Accessible.onPressAction: root.comparison.change(todo.entry.index)
                        onClicked: {
                            table.currentIndex = todo.entry.index
                            table.forceActiveFocus()
                            root.comparison.change(todo.entry.index)
                        }
                        ToolTip {
                            visible: parent.containsMouse
                            text: qsTranslate("Muxora", "Click for something else")
                        }
                    }
                }
            },
            TableColumn {
                title: qsTranslate("Muxora", "Right")
                role: "right"
                secondary: true
                width: 150
                minimumWidth: 60
            }
        ]
    }
    Item {
        y: table.y
        width: parent.width
        height: parent.height - y
        visible: !table.visible
        EmptyNote {
            objectName: "CompareNote"
            symbol: "compare"
            title: root.comparison.busy ? qsTranslate("Muxora", "Working…") : root.comparison.keeping ? qsTranslate("Muxora", "Kept up to date")
                : root.comparison.message || qsTranslate("Muxora", "Nothing compared yet")
            detail: root.comparison.busy ? root.comparison.message : root.comparison.keeping ? root.comparison.message || qsTranslate("Muxora", "Every change is carried over as it is made.") : ""
        }
    }
}
