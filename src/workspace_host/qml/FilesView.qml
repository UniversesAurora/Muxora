import QtQuick
import GlassUi

// One folder, as a window of the Finder shows it: what is in it, and below
// that the way to it.
FocusScope {
    id: view
    required property var page
    required property var browser
    required property int side
    readonly property real unit: GlassTheme.unit
    readonly property var places: page.places
    readonly property string placeName: places.find(place => place.value === browser.place)?.text ?? ""
    readonly property bool narrow: width < 480 * unit
    property bool searching: false // In a narrow one, in place of the title.
    onActiveFocusChanged: if (activeFocus) page.active = side
    onBrowserChanged: filter.follow()

    function askForAddress() {
        address.editing = true
        address.text = browser.address
        address.selectAll()
        address.forceActiveFocus(Qt.ShortcutFocusReason)
    }

    // Those with something in them, as far as there is room beside the name. A
    // name that the user made narrower leaves just what the others got.
    function hasRoomFor(column: TableColumn): bool {
        let room = table.room - Math.min(180, name.width)
        for (const other of [modified, size, permissions, owner]) {
            room -= other.width
            if (other === column) return room > -0.5
        }
        return false
    }

    Toolbar {
        id: bar
        width: parent.width
        title: view.searching ? "" : view.browser.names[view.browser.names.length - 1] ?? ""
        subtitle: {
            if (view.searching) return ""
            const amount = view.browser.busy ? qsTranslate("Muxora", "Working…")
                : view.browser.selectedCount > 0 ? qsTranslate("Muxora", "%1 items, %2 selected").arg(table.count).arg(view.browser.selectedCount)
                : qsTranslate("Muxora", "%1 items").arg(table.count)
            return view.placeName ? view.placeName + " — " + amount : amount
        }
        leading: ToolGroup {
            id: way
            ToolButton {
                objectName: "FilesBack"
                icon.name: "back"
                tip: qsTranslate("Muxora", "Back")
                enabled: view.browser.canGoBack
                onClicked: {
                    view.browser.back()
                    table.forceActiveFocus()
                }
            }
            ToolButton {
                objectName: "FilesForward"
                separated: true
                icon.name: "forward"
                tip: qsTranslate("Muxora", "Forward")
                enabled: view.browser.canGoForward
                onClicked: {
                    view.browser.forward()
                    table.forceActiveFocus()
                }
            }
        }
        ToolGroup {
            // In the narrowest ones the bar below leads up, and the keys do both.
            visible: !view.searching && view.width >= way.width + implicitWidth + (view.narrow ? 76 : 0) * view.unit
            ToolButton {
                objectName: "FilesUp"
                icon.name: "upward"
                tip: qsTranslate("Muxora", "Up")
                onClicked: {
                    view.browser.up()
                    table.forceActiveFocus()
                }
            }
            ToolButton {
                objectName: "FilesRefresh"
                separated: true
                icon.name: "reload"
                tip: qsTranslate("Muxora", "Refresh")
                onClicked: {
                    view.browser.refresh()
                    table.forceActiveFocus()
                }
            }
            ToolButton {
                objectName: "FilesOther"
                visible: !view.narrow
                separated: true
                icon.name: "splitRight"
                checked: view.page.right !== null
                tip: qsTranslate("Muxora", "Show one or two folders")
                onClicked: view.page.toggleOther()
            }
        }
        ToolGroup {
            visible: view.narrow && !view.searching
            ToolButton {
                objectName: "FilesSearch"
                icon.name: "search"
                tip: qsTranslate("Muxora", "Filter")
                onClicked: {
                    view.searching = true
                    filter.forceActiveFocus(Qt.OtherFocusReason)
                }
            }
        }
        SearchField {
            id: filter
            objectName: "FilesFilter"
            visible: !view.narrow || view.searching
            width: view.narrow ? view.width - way.width - 32 * view.unit : Math.min(200, 100 + (view.width / view.unit - 480) / 2) * view.unit
            placeholderText: qsTranslate("Muxora", "Filter")
            function follow() {
                if (text !== view.browser.filter) text = view.browser.filter
                if (view.browser.filter === "" && !activeFocus) view.searching = false
            }
            onTextEdited: view.browser.filter = text
            onActiveFocusChanged: if (!activeFocus && text === "") view.searching = false
            Keys.onEscapePressed: {
                if (clearable) empty()
                table.forceActiveFocus()
            }
            Keys.onDownPressed: table.forceActiveFocus()
            onAccepted: table.forceActiveFocus()
            Connections {
                target: view.browser
                function onViewChanged() { filter.follow() }
            }
        }
    }

    Table {
        id: table
        objectName: "FilesList"
        readonly property var windowSystemContextKeys: ({filesFocus: true}) // For the keys of the commands.
        bar: bar
        y: bar.height
        width: parent.width
        height: foot.y - y
        focus: true
        rowHeight: 22 * view.unit
        model: view.browser
        currentIndex: view.browser.current
        selectedRole: "selected"
        keepsPlace: true
        findsTyped: true
        draggable: true
        sortRole: columns[view.browser.sortedBy].role
        sortDescending: view.browser.descending
        onSortRequested: role => view.browser.sortBy(columns.findIndex(column => column.role === role))
        onActivated: index => view.browser.activate(index)
        onTyped: text => view.browser.find(text)
        onSelectionRequested: (index, modifiers) => {
            if (index < 0) view.browser.selectNone()
            else view.browser.select(index, modifiers & Qt.ShiftModifier ? 2 : modifiers & Qt.ControlModifier ? 1 : 0)
        }
        onDragStarted: {
            if (view.page.dragFromServer(view.side)) return
            dragged.Drag.mimeData = view.page.dragged(view.side)
            dragged.Drag.active = true
        }
        Connections {
            target: view.browser
            function onFolderChanged() { table.showBeginning() }
            function onSelectionChanged() { if (view.browser.current >= 0) table.showRow(view.browser.current) }
        }

        // In the order of FileBrowser::Column.
        columns: [
            TableColumn {
                id: name
                title: qsTranslate("Muxora", "Name")
                role: "name"
                width: 250
                minimumWidth: 120
                fills: true
                cell: TableCell {
                    id: cell
                    leading: Symbol {
                        anchors.verticalCenter: parent.verticalCenter
                        name: cell.entry?.isFolder ? "folder" : "file"
                        filled: cell.entry?.isFolder ?? false
                        color: cell.accented ? GlassTheme.accentLabel : cell.entry?.isFolder ? GlassTheme.accent : GlassTheme.secondaryLabel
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
                id: size
                title: qsTranslate("Muxora", "Size")
                role: "size"
                width: 80
                secondary: true
                alignRight: true
                shown: view.hasRoomFor(size)
                cell: TableCell { text: entry?.size === undefined ? "--" : view.page.sizeText(entry.size) }
            },
            TableColumn {
                id: modified
                title: qsTranslate("Muxora", "Modified")
                role: "modified"
                width: 152
                secondary: true
                shown: view.hasRoomFor(modified)
                cell: TableCell { text: entry?.modified === undefined ? "--" : view.page.timeText(entry.modified) }
            },
            TableColumn {
                id: permissions
                title: qsTranslate("Muxora", "Permissions")
                role: "permissions"
                width: 90
                secondary: true
                shown: view.browser.place !== "local" && view.hasRoomFor(permissions)
                cell: TableCell { text: entry?.permissions === undefined ? "--" : view.page.permissionsText(entry.permissions) }
            },
            TableColumn {
                id: owner
                title: qsTranslate("Muxora", "Owner")
                role: "owner"
                width: 80
                secondary: true
                shown: view.browser.place !== "local" && view.hasRoomFor(owner)
            }
        ]

        Item {
            id: dragged
            Drag.dragType: Drag.Automatic
            Drag.supportedActions: Qt.CopyAction | Qt.MoveAction
            Drag.proposedAction: Qt.MoveAction
        }
        DropArea {
            readonly property string type: "application/x-muxora-files"
            anchors.fill: parent
            function takes(drag) { return drag.hasUrls || drag.formats.includes(type) }
            function folderAt(x: real, y: real): int {
                const row = table.rowAt(x, y)
                return row >= 0 && view.browser.isFolderAt(row) ? row : -1
            }
            onEntered: drag => drag.accepted = takes(drag)
            onPositionChanged: drag => table.dropIndex = folderAt(drag.x, drag.y)
            onExited: table.dropIndex = -1
            onDropped: drop => {
                table.dropIndex = -1
                const ours = drop.formats.includes(type) ? drop.getDataAsArrayBuffer(type) : new ArrayBuffer(0)
                view.page.drop(view.side, folderAt(drop.x, drop.y), drop.urls, ours)
                // The files are taken care of here, whatever the other side would do after a move.
                drop.accept(Qt.CopyAction)
            }
        }
    }
    Rectangle {
        objectName: "FilesProblem"
        z: 2 // Over the header, which is in the bar.
        visible: view.browser.problem !== ""
        y: table.y
        width: table.width
        height: table.height
        color: GlassTheme.window
        EmptyNote {
            symbol: "warning"
            title: qsTranslate("Muxora", "The folder cannot be shown")
            detail: view.browser.problem
        }
    }

    // The computer, the folders above this one, and room to type another path.
    Item {
        id: foot
        y: parent.height - height
        width: parent.width
        height: 29 * view.unit
        Rectangle {
            width: parent.width
            height: 1
            color: GlassTheme.separator
        }
        ComboBox {
            id: place
            objectName: "FilesPlace"
            x: 8 * view.unit
            anchors.verticalCenter: parent.verticalCenter
            controlSize: GlassTheme.Small
            width: Math.min(implicitWidth, 0.45 * view.width)
            Accessible.name: qsTranslate("Muxora", "Computer")
            model: view.places
            textRole: "text"
            currentIndex: view.places.findIndex(place => place.value === view.browser.place)
            onActivated: index => {
                view.page.setPlace(view.side, view.places[index].value)
                table.forceActiveFocus()
            }
        }
        Item {
            id: path
            x: place.x + place.width + 6 * view.unit
            width: parent.width - x - 8 * view.unit
            height: parent.height
            visible: !address.editing
            clip: folders.x < 0
            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.IBeamCursor
                onClicked: view.askForAddress()
                ToolTip {
                    visible: parent.containsMouse
                    text: qsTranslate("Muxora", "Go to a folder by its path")
                }
            }
            Row {
                id: folders
                x: Math.min(0, parent.width - width) // The end matters more.
                height: parent.height
                Repeater {
                    model: view.browser.names
                    delegate: Row {
                        id: folder
                        required property int index
                        required property string modelData
                        height: folders.height
                        // Opens the folders beside this one.
                        Item {
                            id: chevron
                            objectName: "FilesBeside/" + folder.modelData
                            readonly property bool opens: beside.opened && beside.level === folder.index
                            z: 1
                            visible: folder.index > 0
                            width: 7 * view.unit
                            height: parent.height
                            Accessible.role: Accessible.ButtonMenu
                            Accessible.name: qsTranslate("Muxora", "Folders beside %1").arg(folder.modelData)
                            Accessible.onPressAction: beside.find(folder.index, title)
                            RoundRect {
                                anchors.centerIn: parent
                                width: 13 * view.unit
                                height: 18 * view.unit
                                radius: 5 * view.unit
                                visible: around.containsMouse || chevron.opens
                                color: GlassTheme.fill
                            }
                            Mark {
                                anchors.centerIn: parent
                                width: 3 * view.unit
                                height: 6 * view.unit
                                rotation: chevron.opens ? 90 : 0
                                path: "M 0 0 L 1 0.5 L 0 1"
                                color: around.containsMouse || chevron.opens ? GlassTheme.label : GlassTheme.tertiaryLabel
                            }
                            MouseArea {
                                id: around
                                anchors.fill: parent
                                anchors.leftMargin: -3 * view.unit
                                anchors.rightMargin: -3 * view.unit
                                hoverEnabled: true
                                cursorShape: Qt.ArrowCursor
                                onClicked: beside.find(folder.index, title)
                            }
                        }
                        Symbol { // Of the top, which has no name.
                            visible: folder.index === 0
                            anchors.verticalCenter: parent.verticalCenter
                            size: 14 * view.unit
                            name: "drive"
                            color: mouse.containsMouse ? GlassTheme.label : GlassTheme.secondaryLabel
                        }
                        Label {
                            id: title
                            objectName: "FilesFolder/" + folder.modelData
                            height: parent.height
                            leftPadding: 5 * view.unit
                            rightPadding: 5 * view.unit
                            verticalAlignment: Text.AlignVCenter
                            font: GlassTheme.fontOf(GlassTheme.Small)
                            color: mouse.containsMouse ? GlassTheme.label : GlassTheme.secondaryLabel
                            text: folder.index === 0 ? "" : folder.modelData
                            Accessible.role: Accessible.Button
                            Accessible.name: folder.modelData
                            Accessible.onPressAction: open()
                            function open() {
                                table.forceActiveFocus()
                                view.browser.up(view.browser.names.length - 1 - folder.index) // This is gone then.
                            }
                            MouseArea {
                                id: mouse
                                anchors.fill: parent
                                anchors.leftMargin: folder.index === 0 ? -14 * view.unit : 0
                                hoverEnabled: true
                                cursorShape: Qt.ArrowCursor
                                onClicked: parent.open()
                            }
                        }
                    }
                }
            }
        }
        // Only its list is seen, with the folder of the way over its name.
        ComboBox {
            id: beside
            objectName: "FilesBeside"
            property int level: -1
            readonly property bool opened: popup.visible
            function find(index: int, title: Item) {
                level = index
                const at = title.mapToItem(foot, 0, 0)
                x = at.x
                width = title.width
                view.browser.findBeside(view.browser.names.length - 1 - index)
            }
            height: parent.height
            leftPadding: 5 * view.unit
            controlSize: GlassTheme.Small
            opacity: 0
            z: -1 // The path gets the pointer.
            activeFocusOnTab: false
            Accessible.ignored: true
            onActivated: index => view.browser.openBeside(index)
            Connections {
                target: beside.popup
                function onClosed() { if (beside.activeFocus) table.forceActiveFocus() }
            }
            Connections {
                target: view.browser
                function onBesideFound(names: list<string>, current: int) {
                    beside.model = names
                    beside.currentIndex = current
                    beside.forceActiveFocus() // For the keys.
                    beside.popup.open()
                }
            }
        }
        TextField {
            id: address
            objectName: "FilesAddress"
            property bool editing: false
            x: path.x
            width: path.width
            anchors.verticalCenter: parent.verticalCenter
            controlSize: GlassTheme.Small
            visible: editing
            Accessible.name: qsTranslate("Muxora", "Folder")
            onAccepted: {
                view.browser.openAddress(text)
                table.forceActiveFocus()
            }
            onActiveFocusChanged: if (!activeFocus) editing = false
            Keys.onEscapePressed: table.forceActiveFocus()
        }
    }
}
