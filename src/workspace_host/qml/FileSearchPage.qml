import QtQuick
import QtQuick.Dialogs
import GlassUi

// Recursive search in a folder of this computer or of a server.
Page {
    id: root
    required property QtObject search
    readonly property real unit: GlassTheme.unit
    readonly property var places: search.places

    Toolbar {
        id: bar
        width: parent.width
        title: qsTranslate("Muxora", "Find files")
        ToolGroup {
            ToolButton {
                objectName: "SearchStart"
                icon.name: root.search.busy ? "stop" : "search"
                text: root.search.busy ? qsTranslate("Muxora", "Stop") : qsTranslate("Muxora", "Find")
                onClicked: root.search.busy ? root.search.stop() : root.search.start()
            }
        }
        ToolGroup {
            enabled: root.search.selectedCount > 0
            ToolButton {
                objectName: "SearchLocate"
                enabled: root.search.selectedCount === 1
                icon.name: "folder"
                tip: qsTranslate("Muxora", "Locate in files")
                onClicked: root.search.locate()
            }
            ToolButton {
                objectName: "SearchOpen"
                separated: true
                enabled: root.search.selectedCount === 1
                icon.name: "open"
                tip: qsTranslate("Muxora", "Open")
                onClicked: root.search.open()
            }
            ToolButton {
                objectName: "SearchEdit"
                separated: true
                enabled: root.search.hasSelectedFile
                icon.name: "edit"
                tip: qsTranslate("Muxora", "Edit")
                onClicked: root.search.edit()
            }
            ToolButton {
                objectName: "SearchDownload"
                separated: true
                wanted: root.search.elsewhere
                icon.name: "download"
                tip: qsTranslate("Muxora", "Download")
                onClicked: root.search.download()
            }
            ToolButton {
                objectName: "SearchCopyPath"
                separated: true
                icon.name: "copy"
                tip: qsTranslate("Muxora", "Copy the path")
                onClicked: root.search.copyPath()
            }
            ToolButton {
                objectName: "SearchDelete"
                separated: true
                icon.name: "trash"
                tip: qsTranslate("Muxora", "Delete files…")
                onClicked: root.search.remove()
            }
        }
    }

    Column {
        id: options
        x: 20 * root.unit
        y: bar.height + 4 * root.unit
        width: parent.width - 2 * x
        spacing: 8 * root.unit
        bottomPadding: 10 * root.unit

        Row {
            width: parent.width
            spacing: 8 * root.unit
            ComboBox {
                id: placeBox
                objectName: "SearchPlace"
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(implicitWidth, 0.35 * parent.width)
                Accessible.name: qsTranslate("Muxora", "Computer")
                model: root.places
                textRole: "text"
                currentIndex: root.places.findIndex(item => item.value === root.search.place)
                onActivated: index => root.search.setPlace(root.places[index].value)
            }
            TextField {
                id: folderField
                objectName: "SearchFolder"
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(80 * root.unit, parent.width - placeBox.width - parent.spacing)
                placeholderText: qsTranslate("Muxora", "Folder to search in")
                Accessible.name: qsTranslate("Muxora", "Folder to search in")
                Binding on text { value: root.search.folder; when: !folderField.activeFocus; restoreMode: Binding.RestoreNone }
                onTextEdited: root.search.folder = text
                onAccepted: root.search.start()
            }
        }
        Row {
            width: parent.width
            spacing: 8 * root.unit
            Label {
                id: maskLabel
                anchors.verticalCenter: parent.verticalCenter
                text: qsTranslate("Muxora", "Mask")
            }
            TextField {
                id: maskField
                objectName: "SearchMask"
                focus: true
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(80 * root.unit, parent.width - maskLabel.width - parent.spacing)
                placeholderText: qsTranslate("Muxora", "* or text, *.log; *.txt | build/")
                Accessible.name: qsTranslate("Muxora", "Mask")
                Binding on text { value: root.search.mask; when: !maskField.activeFocus; restoreMode: Binding.RestoreNone }
                onTextEdited: root.search.mask = text
                onAccepted: root.search.start()
            }
        }
        Label {
            objectName: "SearchMaskProblem"
            width: parent.width
            visible: root.search.maskProblem !== ""
            text: root.search.maskProblem
            font: GlassTheme.fontOf(GlassTheme.Small)
            color: GlassTheme.destructive
            wrapMode: Text.Wrap
        }
    }

    Table {
        id: table
        objectName: "SearchResults"
        y: options.y + options.height
        width: parent.width
        height: foot.y - y
        visible: count > 0
        rowHeight: 22 * root.unit
        model: root.search
        currentIndex: root.search.current
        selectedRole: "selected"
        sortRole: root.search.sortRole
        sortDescending: root.search.sortDescending
        onSortRequested: role => root.search.sortBy(role)
        onActivated: index => root.search.activate(index)
        onSelectionRequested: (index, modifiers) => {
            if (index < 0) root.search.selectNone()
            else root.search.select(index, modifiers & Qt.ShiftModifier ? 2 : modifiers & Qt.ControlModifier ? 1 : 0)
        }
        onBandSelectionRequested: (ranges, modifiers, start, current) => root.search.selectBand(ranges, modifiers, start, current)
        onBandSelectionCanceled: root.search.cancelBand()
        onColumnsEdited: root.search.setColumns(table.columnState())
        Component.onCompleted: table.restoreColumns(root.search.columns)
        Keys.onPressed: event => {
            if (event.key === Qt.Key_A && (event.modifiers & Qt.ControlModifier)) {
                root.search.selectAll()
                event.accepted = true
            } else if (event.key === Qt.Key_Delete) {
                if (root.search.selectedCount > 0) {
                    if (event.modifiers & Qt.ShiftModifier) root.search.removeForGood()
                    else root.search.remove()
                    event.accepted = true
                }
            } else if (event.key === Qt.Key_F4 && event.modifiers === Qt.NoModifier) {
                if (root.search.hasSelectedFile) {
                    root.search.edit()
                    event.accepted = true
                }
            } else if (event.key === Qt.Key_C && (event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) === (Qt.ControlModifier | Qt.ShiftModifier)) {
                if (root.search.selectedCount > 0) {
                    root.search.copyPath()
                    event.accepted = true
                }
            } else if (event.key === Qt.Key_Escape && root.search.busy) {
                root.search.stop()
                event.accepted = true
            }
        }
        columns: [
            TableColumn {
                title: qsTranslate("Muxora", "Name")
                role: "name"
                width: 220
                minimumWidth: 120
                cell: TableCell {
                    id: cell
                    label.elide: Text.ElideMiddle
                    leading: FileIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: cell.entry?.name ?? ""
                        folder: cell.entry?.isFolder ?? false
                        localPath: cell.entry?.localPath ?? ""
                        accented: cell.accented
                    }
                    trailing: Label {
                        height: parent.height
                        verticalAlignment: Text.AlignVCenter
                        text: cell.entry?.kind === 2 ? " ↗" : ""
                        color: cell.accented ? GlassTheme.accentSecondaryLabel : GlassTheme.secondaryLabel
                    }
                }
            },
            TableColumn {
                title: qsTranslate("Muxora", "Folder")
                role: "folder"
                width: 240
                minimumWidth: 100
                secondary: true
                cell: TableCell {
                    label.elide: Text.ElideMiddle
                }
            },
            TableColumn {
                title: qsTranslate("Muxora", "Size")
                role: "size"
                width: 90
                secondary: true
                alignRight: true
                format: entry => entry.size === undefined ? "--" : root.search.sizeText(entry.size)
            },
            TableColumn {
                title: qsTranslate("Muxora", "Modified")
                role: "modified"
                width: 152
                secondary: true
                format: entry => entry.modified === undefined ? "--" : root.search.timeText(entry.modified)
            }
        ]
        menu: Menu {
            MenuItem {
                text: qsTranslate("Muxora", "Open")
                enabled: root.search.selectedCount === 1
                onTriggered: root.search.open()
            }
            MenuItem {
                text: qsTranslate("Muxora", "Locate in files")
                enabled: root.search.selectedCount === 1
                onTriggered: root.search.locate()
            }
            MenuItem {
                text: qsTranslate("Muxora", "Edit")
                enabled: root.search.hasSelectedFile
                onTriggered: root.search.edit()
            }
            MenuSeparator {}
            MenuItem {
                text: qsTranslate("Muxora", "Download")
                visible: root.search.elsewhere
                enabled: root.search.elsewhere && root.search.selectedCount > 0
                onTriggered: root.search.download()
            }
            MenuItem {
                text: qsTranslate("Muxora", "Download to…")
                visible: root.search.elsewhere
                enabled: root.search.elsewhere && root.search.selectedCount > 0
                onTriggered: root.search.chooseDownload()
            }
            MenuItem {
                text: qsTranslate("Muxora", "Copy path")
                enabled: root.search.selectedCount > 0
                onTriggered: root.search.copyPath()
            }
            MenuItem {
                text: qsTranslate("Muxora", "Select all")
                enabled: table.count > 0
                onTriggered: root.search.selectAll()
            }
            MenuSeparator {}
            MenuItem {
                text: qsTranslate("Muxora", "Delete…")
                enabled: root.search.selectedCount > 0
                onTriggered: root.search.remove()
            }
        }
    }

    Item {
        y: table.y
        width: parent.width
        height: table.height
        visible: !table.visible
        EmptyNote {
            objectName: "SearchEmptyNote"
            symbol: root.search.error !== "" ? "warning" : "search"
            title: root.search.busy ? qsTranslate("Muxora", "Searching…")
                : root.search.error !== "" ? qsTranslate("Muxora", "Search failed")
                : root.search.stopped ? qsTranslate("Muxora", "Stopped")
                : root.search.searched ? qsTranslate("Muxora", "No files found")
                : qsTranslate("Muxora", "Find files")
            detail: root.search.error !== "" ? root.search.error
                : root.search.busy ? qsTranslate("Muxora", "Results appear as folders are read.")
                : root.search.stopped ? ""
                : root.search.searched ? qsTranslate("Muxora", "Try another mask or folder.")
                : qsTranslate("Muxora", "Enter a mask or part of a name, then start.")
        }
    }

    Item {
        id: foot
        y: parent.height - height
        width: parent.width
        height: 29 * root.unit
        Rectangle {
            width: parent.width
            height: 1
            color: GlassTheme.separator
        }
        Label {
            objectName: "SearchStatus"
            x: 12 * root.unit
            width: parent.width - 2 * x
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            font: GlassTheme.fontOf(GlassTheme.Small)
            color: GlassTheme.secondaryLabel
            text: {
                if (root.search.error !== "") return root.search.error
                const parts = []
                if (root.search.busy)
                    parts.push(qsTranslate("Muxora", "Searching… %1 found").arg(root.search.foundCount))
                else if (root.search.stopped)
                    parts.push(qsTranslate("Muxora", "Stopped · %1 found").arg(root.search.foundCount))
                else if (root.search.searched)
                    parts.push(qsTranslate("Muxora", "%1 found").arg(root.search.foundCount))
                if (root.search.skippedFolders > 0)
                    parts.push(qsTranslate("Muxora", "%1 folders could not be read").arg(root.search.skippedFolders))
                if (root.search.selectedCount > 0)
                    parts.push(qsTranslate("Muxora", "%1 selected").arg(root.search.selectedCount))
                return parts.join(" · ")
            }
        }
    }

    Loader { id: chooser }
    Component {
        id: folderDialog
        FolderDialog { onAccepted: root.search.downloadTo(selectedFolder) }
    }
    Connections {
        target: root.search
        function onColumnsChanged() { table.restoreColumns(root.search.columns) }
        function onFolderWanted() {
            chooser.sourceComponent = folderDialog
            chooser.item.open()
        }
    }
}
