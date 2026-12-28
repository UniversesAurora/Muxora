import QtQuick
import QtQuick.Templates as T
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
    // In a narrow one, in place of the title.
    property bool asked: false
    readonly property bool searching: narrow && (asked || browser.filter !== "")
    readonly property string mode: side === 0 ? page.leftView : page.rightView
    readonly property bool isDetails: mode === "details"
    readonly property bool isLargeIcons: mode === "largeIcons"
    readonly property bool isThumbnails: mode === "thumbnails"
    readonly property bool isSmallIcons: mode === "smallIcons"
    readonly property bool isList: mode === "list"
    readonly property bool isTile: isLargeIcons || isThumbnails
    readonly property Item activeView: isDetails ? table : grid
    readonly property string currentSortRole: page.sortRoleFor(browser.sortedBy)
    readonly property var viewModes: [
        {id: "largeIcons", title: qsTranslate("Muxora", "Large icons"), symbol: "largeIcons"},
        {id: "smallIcons", title: qsTranslate("Muxora", "Small icons"), symbol: "smallIcons"},
        {id: "list", title: qsTranslate("Muxora", "List"), symbol: "list"},
        {id: "details", title: qsTranslate("Muxora", "Details"), symbol: "details"},
        {id: "thumbnails", title: qsTranslate("Muxora", "Thumbnails"), symbol: "picture"}
    ]
    readonly property string viewSymbol: viewModes.find(item => item.id === mode).symbol
    readonly property string sizeFormat: page.sizeFormat
    property bool syncingColumns: false
    property int renameRevision: 0

    function formatSize(bytes: double, _format: string): string {
        return page.sizeText(bytes)
    }

    onActiveFocusChanged: if (activeFocus) page.active = side
    onBrowserChanged: {
        renameField.cancel()
        filter.follow()
    }
    onModeChanged: {
        if (listHost.activeFocus) activeView.forceActiveFocus()
        if (browser.current >= 0) Qt.callLater(() => activeView.showRow(browser.current))
        renameRevision += 1
    }
    TapHandler { acceptedButtons: Qt.BackButton; onTapped: back.click() }
    TapHandler { acceptedButtons: Qt.ForwardButton; onTapped: forward.click() }

    function askForAddress() {
        address.editing = true
        address.text = browser.address
        address.selectAll()
        address.forceActiveFocus(Qt.ShortcutFocusReason)
    }

    function beginRename() {
        const target = page.beginRename(side)
        if (!target.name) return
        activeView.showRow(target.row)
        renameRevision += 1
        renameField.begin(target.name, target.chosen)
    }

    // Those the user wants shown, as far as there is room beside the name. A
    // name that the user made narrower leaves just what the others got.
    function hasRoomFor(column: TableColumn): bool {
        if (!column.available || !column.wanted) return false
        let room = table.room - Math.min(180, name.width)
        for (const other of table.orderedColumns) {
            if (other === name || !other.available || !other.wanted) continue
            room -= other.width
            if (other === column) return room > -0.5
        }
        return false
    }

    function applyColumns() {
        const saved = page.columns
        if (!saved || saved.length === 0) return
        syncingColumns = true
        const order = []
        const byRole = {}
        for (const col of table.columns) byRole[col.role] = col
        for (const entry of saved) {
            const role = entry.role
            order.push(role)
            const col = byRole[role]
            if (!col) continue
            if (col.hidable && entry.shown !== undefined) ControlValue.set(col, "wanted", Boolean(entry.shown))
            if (entry.width !== undefined && entry.width >= col.minimumWidth) col.width = entry.width
        }
        ControlValue.set(table, "columnOrder", order)
        syncingColumns = false
    }

    function saveColumns() {
        if (syncingColumns) return
        const data = table.orderedColumns.map(col => ({
            role: col.role,
            shown: col.hidable ? col.wanted : true,
            width: Math.round(col.width)
        }))
        page.setColumns(data)
    }

    Component.onCompleted: applyColumns()
    Connections {
        target: view.page
        function onColumnsChanged() { view.applyColumns() }
    }

    Toolbar {
        id: bar
        objectName: "FilesToolbar"
        width: parent.width
        title: view.searching ? "" : view.browser.names[view.browser.names.length - 1] ?? ""
        subtitle: {
            if (view.searching) return ""
            const parts = [] // The first tells most.
            if (view.browser.filterProblem) {
                parts.push(view.browser.filterProblem)
            } else if (view.browser.busy) {
                parts.push(qsTranslate("Muxora", "Working…"))
            } else if (view.browser.selectedCount > 0) {
                parts.push(qsTranslate("Muxora", "%n selected", "", view.browser.selectedCount), view.formatSize(view.browser.selectedSize, view.sizeFormat))
            } else {
                const items = view.activeView.count
                parts.push(qsTranslate("Muxora", "%n items", "", items))
                if (items > 0) parts.push(view.formatSize(view.browser.shownSize, view.sizeFormat))
                const hidden = view.browser.hiddenCount + view.browser.filteredCount
                if (hidden > 0) parts.push(qsTranslate("Muxora", "%n hidden", "", hidden))
            }
            const amounts = parts.map((part, last) => parts.slice(0, last + 1).reduce((all, one) => qsTranslate("Muxora", "%1, %2").arg(all).arg(one))).reverse()
            if (!view.placeName) return amounts.join("\u009c")
            // Text shows the first of these that it has room for. This computer
            // is what one takes it for when nothing is said.
            const texts = amounts.map(amount => view.placeName + " — " + amount)
            return (view.browser.place === "local" ? texts.concat(amounts) : texts.concat(view.placeName)).join("\u009c")
        }
        leading: ToolGroup {
            id: way
            ToolButton {
                id: back
                objectName: "FilesBack"
                icon.name: "back"
                tip: qsTranslate("Muxora", "Back")
                enabled: view.browser.canGoBack
                onClicked: {
                    view.browser.back()
                    view.activeView.forceActiveFocus()
                }
            }
            ToolButton {
                id: forward
                objectName: "FilesForward"
                separated: true
                icon.name: "forward"
                tip: qsTranslate("Muxora", "Forward")
                enabled: view.browser.canGoForward
                onClicked: {
                    view.browser.forward()
                    view.activeView.forceActiveFocus()
                }
            }
        }
        ToolGroup {
            visible: !view.searching
            ToolButton {
                objectName: "FilesUp"
                icon.name: "upward"
                tip: qsTranslate("Muxora", "Up")
                onClicked: {
                    view.browser.up()
                    view.activeView.forceActiveFocus()
                }
            }
            ToolButton {
                objectName: "FilesRefresh"
                separated: true
                icon.name: "reload"
                tip: qsTranslate("Muxora", "Refresh")
                onClicked: {
                    view.browser.refresh()
                    view.activeView.forceActiveFocus()
                }
            }
            ToolButton {
                id: viewButton
                objectName: "FilesViewMode"
                separated: true
                icon.name: view.viewSymbol
                tip: qsTranslate("Muxora", "View options")
                onClicked: {
                    const from = visible ? viewButton : bar
                    viewMenu.popup(from, visible ? 0 : bar.width - viewMenu.width, from.height + 4 * view.unit)
                }
                Menu {
                    id: viewMenu
                    objectName: "FilesViewMenu"
                    onAboutToShow: {
                        for (let i = 0; i < viewItems.count; ++i) {
                            const item = viewItems.objectAt(i) as MenuItem
                            if (item) ControlValue.set(item, "checked", view.mode === view.viewModes[i].id)
                        }
                        ControlValue.set(showHiddenItem, "checked", view.browser.showsHidden)
                    }
                    Instantiator {
                        id: viewItems
                        model: view.viewModes
                        delegate: MenuItem {
                            required property var modelData
                            objectName: "FilesViewMode/" + modelData.id
                            icon.name: modelData.symbol
                            text: modelData.title
                            checkable: true
                            checked: view.mode === modelData.id
                            onTriggered: {
                                view.page.setView(view.side, modelData.id)
                                view.activeView.forceActiveFocus()
                            }
                        }
                        onObjectAdded: (index, object) => viewMenu.insertItem(index, object as T.MenuItem)
                        onObjectRemoved: (index, object) => viewMenu.removeItem(object as T.MenuItem)
                    }
                    MenuSeparator {}
                    Menu {
                        id: sortMenu
                        objectName: "FilesSortMenu"
                        title: qsTranslate("Muxora", "Sort by")
                        onAboutToShow: {
                            for (let i = 0; i < sortItems.count; ++i) {
                                const item = sortItems.objectAt(i) as MenuItem
                                if (item) ControlValue.set(item, "checked", view.currentSortRole === item.role)
                            }
                            ControlValue.set(sortAscending, "checked", !view.browser.descending)
                            ControlValue.set(sortDescending, "checked", view.browser.descending)
                        }
                        Instantiator {
                            id: sortItems
                            model: table.orderedColumns.filter(column => column.available && column.sortable)
                            delegate: MenuItem {
                                required property TableColumn modelData
                                readonly property string role: modelData.role
                                objectName: "FilesSort/" + modelData.role
                                text: modelData.title
                                checkable: true
                                checked: view.currentSortRole === modelData.role
                                onTriggered: {
                                    view.page.sortByRole(view.side, modelData.role)
                                    view.activeView.forceActiveFocus()
                                }
                            }
                            onObjectAdded: (index, object) => sortMenu.insertItem(index, object as T.MenuItem)
                            onObjectRemoved: (index, object) => sortMenu.removeItem(object as T.MenuItem)
                        }
                        MenuSeparator {}
                        MenuItem {
                            id: sortAscending
                            objectName: "FilesSortAscending"
                            text: qsTranslate("Muxora", "Ascending")
                            checkable: true
                            checked: !view.browser.descending
                            onTriggered: {
                                view.page.setSortDescending(view.side, false)
                                view.activeView.forceActiveFocus()
                            }
                        }
                        MenuItem {
                            id: sortDescending
                            objectName: "FilesSortDescending"
                            text: qsTranslate("Muxora", "Descending")
                            checkable: true
                            checked: view.browser.descending
                            onTriggered: {
                                view.page.setSortDescending(view.side, true)
                                view.activeView.forceActiveFocus()
                            }
                        }
                    }
                    MenuItem {
                        id: showHiddenItem
                        objectName: "FilesShowHidden"
                        text: qsTranslate("Muxora", "Show hidden files")
                        checkable: true
                        checked: view.browser.showsHidden
                        onTriggered: {
                            view.browser.showsHidden = !view.browser.showsHidden
                            view.activeView.forceActiveFocus()
                        }
                    }
                }
            }
            ToolButton {
                objectName: "FilesTreeToggle"
                wanted: view.side === 0
                separated: true
                icon.name: "sidebar"
                checked: view.page.treeVisible
                tip: qsTranslate("Muxora", "Show or hide the folder tree")
                onClicked: view.page.toggleTree()
            }
            ToolButton {
                objectName: "FilesOther"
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
                essential: true
                icon.name: "search"
                tip: qsTranslate("Muxora", "Filter")
                onClicked: {
                    view.asked = true
                    filter.forceActiveFocus(Qt.OtherFocusReason)
                }
            }
        }
        SearchField {
            id: filter
            objectName: "FilesFilter"
            visible: !view.narrow || view.searching
            width: view.narrow ? view.width - 24 * view.unit - (way.width > 0 ? way.width + 8 * view.unit : 0) - (bar.crowdedOut.length > 0 ? 44 * view.unit : 0) : Math.min(200, 100 + (view.width / view.unit - 480) / 2) * view.unit
            placeholderText: qsTranslate("Muxora", "Filter")
            function follow() {
                if (text !== view.browser.filter) text = view.browser.filter
                if (view.browser.filter === "" && !activeFocus) view.asked = false
            }
            onTextEdited: view.browser.filter = text
            onActiveFocusChanged: if (!activeFocus && text === "") view.asked = false
            Keys.onEscapePressed: {
                if (clearable) empty()
                view.activeView.forceActiveFocus()
            }
            // Where there is no line below the title to say it.
            ToolTip {
                visible: view.searching && view.browser.filterProblem !== ""
                text: view.browser.filterProblem
            }
            Keys.onDownPressed: view.activeView.forceActiveFocus()
            onAccepted: view.activeView.forceActiveFocus()
            Connections {
                target: view.browser
                function onViewChanged() {
                    filter.follow()
                    view.renameRevision += 1
                }
            }
        }
    }

    FocusScope {
        id: listHost
        objectName: "FilesList"
        readonly property var windowSystemContextKeys: ({filesFocus: !renameField.active})
        y: bar.height
        width: parent.width
        height: foot.y - y
        focus: true

        function startDrag() {
            if (view.page.dragFromServer(view.side)) return
            dragged.Drag.mimeData = view.page.dragged(view.side)
            dragged.Drag.active = true
        }
        function handleSelection(index: int, modifiers: int) {
            if (index < 0) view.browser.selectNone()
            else view.browser.select(index, modifiers & Qt.ShiftModifier ? 2 : modifiers & Qt.ControlModifier ? 1 : 0)
        }

        Connections {
            target: view.browser
            function onFolderChanged() {
                renameField.cancel()
                view.activeView.showBeginning()
            }
            function onSelectionChanged() {
                if (view.browser.current >= 0) view.activeView.showRow(view.browser.current)
            }
            function onModelReset() { view.renameRevision += 1 }
        }

        Table {
            id: table
            objectName: "FilesTable"
            anchors.fill: parent
            visible: view.isDetails
            focus: view.isDetails
            bar: bar
            rowHeight: 22 * view.unit
            model: view.isDetails ? view.browser : null
            currentIndex: view.browser.current
            selectedRole: "selected"
            keepsPlace: true
            findsTyped: true
            draggable: true
            customizable: true
            reorderable: true
            sortRole: view.currentSortRole
            sortDescending: view.browser.descending
            onSortRequested: role => view.page.sortByRole(view.side, role)
            onActivated: index => view.browser.activate(index)
            onTyped: text => view.browser.find(text)
            onSelectionRequested: (index, modifiers) => listHost.handleSelection(index, modifiers)
            onBandSelectionRequested: (ranges, modifiers, start, current) => view.browser.selectBand(ranges, modifiers, start, current)
            onBandSelectionCanceled: view.browser.cancelBand()
            onDragStarted: listHost.startDrag()
            onColumnsEdited: view.saveColumns()

            columns: [
                TableColumn {
                    id: name
                    title: qsTranslate("Muxora", "Name")
                    role: "name"
                    width: 250
                    minimumWidth: 120
                    fills: true
                    hidable: false
                    movable: false
                    cell: TableCell {
                        id: cell
                        readonly property bool renamingHere: renameField.active && (cell.entry?.name ?? "") === renameField.originalName
                        label.visible: !renamingHere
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
                            visible: !cell.renamingHere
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
                    cell: TableCell { text: entry?.size === undefined ? "--" : view.formatSize(entry.size, view.sizeFormat) }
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
                    available: view.browser.place !== "local"
                    shown: view.hasRoomFor(permissions)
                    cell: TableCell { text: entry?.permissions === undefined ? "--" : view.page.permissionsText(entry.permissions) }
                },
                TableColumn {
                    id: owner
                    title: qsTranslate("Muxora", "Owner")
                    role: "owner"
                    width: 80
                    secondary: true
                    available: view.browser.place !== "local"
                    shown: view.hasRoomFor(owner)
                },
                TableColumn {
                    id: type
                    title: qsTranslate("Muxora", "Type")
                    role: "type"
                    width: 130
                    secondary: true
                    wanted: false
                    shown: view.hasRoomFor(type)
                },
                TableColumn {
                    id: extension
                    title: qsTranslate("Muxora", "Extension")
                    role: "extension"
                    width: 80
                    secondary: true
                    wanted: false
                    shown: view.hasRoomFor(extension)
                },
                TableColumn {
                    id: group
                    title: qsTranslate("Muxora", "Group")
                    role: "group"
                    width: 80
                    secondary: true
                    available: view.browser.place !== "local"
                    wanted: false
                    shown: view.hasRoomFor(group)
                },
                TableColumn {
                    id: linkTarget
                    title: qsTranslate("Muxora", "Link target")
                    role: "linkTarget"
                    width: 160
                    secondary: true
                    wanted: false
                    shown: view.hasRoomFor(linkTarget)
                }
            ]
            Binding {
                target: view.browser
                property: "wantsLinkTargets"
                value: view.visible && view.isDetails && linkTarget.shown
                restoreMode: Binding.RestoreNone
            }
        }

        Component {
            id: tileCell
            ItemGridCell {
                id: cell
                readonly property real iconSize: (view.isThumbnails ? 96 : 64) * view.unit
                readonly property real boxPad: 6 * view.unit
                readonly property real boxSize: iconSize + 2 * boxPad
                readonly property real boxX: Math.round((width - boxSize) / 2)
                readonly property real boxY: 6 * view.unit
                readonly property bool renamingHere: renameField.active && (cell.entry?.name ?? "") === renameField.originalName
                readonly property string displayName: (cell.entry?.name ?? "") + (cell.entry?.kind === 2 ? " ↗" : "")
                readonly property real pillWidth: Math.min(nameText.width, Math.max(24 * view.unit, nameText.paintedWidth + 10 * view.unit))
                readonly property real pillX: (width - pillWidth) / 2

                function hitsContent(x: real, y: real): bool {
                    const inBox = x >= boxX && x <= boxX + boxSize && y >= boxY && y <= boxY + boxSize
                    const inLabel = x >= pillX && x <= pillX + pillWidth
                        && y >= nameText.y - 2 * view.unit && y <= nameText.y + Math.max(nameText.paintedHeight, 14 * view.unit) + 2 * view.unit
                    return inBox || inLabel
                }

                RoundRect {
                    x: cell.boxX
                    y: cell.boxY
                    width: cell.boxSize
                    height: cell.boxSize
                    radius: 6 * view.unit
                    visible: cell.chosen || cell.dropTarget
                    color: GlassTheme.fill
                }
                RoundRect {
                    x: cell.boxX
                    y: cell.boxY
                    width: cell.boxSize
                    height: cell.boxSize
                    radius: 6 * view.unit
                    visible: cell.current && !cell.chosen && cell.emphasized
                    color: "transparent"
                    borderWidth: 1
                    borderColor: GlassTheme.focusRing
                }
                FileIcon {
                    x: cell.boxX + cell.boxPad
                    y: cell.boxY + cell.boxPad
                    size: cell.iconSize
                    name: cell.entry?.name ?? ""
                    folder: cell.entry?.isFolder ?? false
                    localPath: cell.entry?.localPath ?? ""
                    thumbnail: view.isThumbnails
                    modified: cell.entry?.modified ?? 0
                    accented: false
                }
                RoundRect {
                    x: cell.pillX
                    y: nameText.y - 1 * view.unit
                    width: cell.pillWidth
                    height: nameText.paintedHeight + 2 * view.unit
                    radius: 4 * view.unit
                    visible: !cell.renamingHere && (cell.accented || cell.chosen)
                    color: cell.accented ? GlassTheme.selection : GlassTheme.inactiveSelection
                }
                Label {
                    id: nameText
                    x: 4 * view.unit
                    y: cell.boxY + cell.boxSize + 4 * view.unit
                    width: cell.width - 8 * view.unit
                    visible: !cell.renamingHere
                    text: cell.displayName
                    font: GlassTheme.fontOf(GlassTheme.Small)
                    color: cell.accented ? GlassTheme.accentLabel : GlassTheme.label
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight // In the middle only a single line can be.
                }
            }
        }

        Component {
            id: compactCell
            ItemGridCell {
                id: cell
                readonly property bool renamingHere: renameField.active && (cell.entry?.name ?? "") === renameField.originalName
                readonly property string displayName: (cell.entry?.name ?? "") + (cell.entry?.kind === 2 ? " ↗" : "")
                readonly property real contentRight: Math.min(width - 6 * view.unit, compactLabel.x + compactLabel.paintedWidth + 4 * view.unit)

                function hitsContent(x: real, y: real): bool {
                    return y >= 1 * view.unit && y <= height - 1 * view.unit
                        && x >= 6 * view.unit && x <= Math.max(compactLabel.x + 16 * view.unit, contentRight)
                }

                RoundRect {
                    x: 2 * view.unit
                    y: 1 * view.unit
                    width: parent.width - 4 * view.unit
                    height: parent.height - 2 * view.unit
                    radius: 6 * view.unit
                    visible: cell.accented || cell.chosen
                    color: cell.accented ? GlassTheme.selection : GlassTheme.inactiveSelection
                }
                RoundRect {
                    x: 2 * view.unit
                    y: 1 * view.unit
                    width: parent.width - 4 * view.unit
                    height: parent.height - 2 * view.unit
                    radius: 6 * view.unit
                    visible: cell.current && !cell.chosen && cell.emphasized
                    color: "transparent"
                    borderWidth: 1
                    borderColor: GlassTheme.focusRing
                }
                FileIcon {
                    x: 8 * view.unit
                    anchors.verticalCenter: parent.verticalCenter
                    size: 16 * view.unit
                    name: cell.entry?.name ?? ""
                    folder: cell.entry?.isFolder ?? false
                    localPath: cell.entry?.localPath ?? ""
                    accented: cell.accented
                }
                Label {
                    id: compactLabel
                    x: 30 * view.unit
                    width: parent.width - x - 8 * view.unit
                    height: parent.height
                    visible: !cell.renamingHere
                    text: cell.displayName
                    color: cell.accented ? GlassTheme.accentLabel : GlassTheme.label
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
            }
        }

        ItemGrid {
            id: grid
            objectName: "FilesGrid"
            anchors.fill: parent
            visible: !view.isDetails
            focus: !view.isDetails
            bar: bar
            model: !view.isDetails ? view.browser : null
            currentIndex: view.browser.current
            selectedRole: "selected"
            nameRole: "name"
            keepsPlace: true
            findsTyped: true
            draggable: true
            flow: view.isList ? GridView.FlowTopToBottom : GridView.FlowLeftToRight
            fillsWidth: !view.isList
            preferredCellWidth: (view.isThumbnails ? 140 : view.isLargeIcons ? 108 : 200) * view.unit
            cellHeight: (view.isThumbnails ? 154 : view.isLargeIcons ? 122 : 22) * view.unit
            contentInsetX: (view.isTile ? 8 : 2) * view.unit
            contentInsetY: (view.isTile ? 6 : 1) * view.unit
            delegate: view.isTile ? tileCell : compactCell
            onActivated: index => view.browser.activate(index)
            onTyped: text => view.browser.find(text)
            onSelectionRequested: (index, modifiers) => listHost.handleSelection(index, modifiers)
            onBandSelectionRequested: (ranges, modifiers, start, current) => view.browser.selectBand(ranges, modifiers, start, current)
            onBandSelectionCanceled: view.browser.cancelBand()
            onDragStarted: listHost.startDrag()
        }

        // Stays outside the view's delegates so directory refreshes never destroy it.
        FileRenameField {
            id: renameField
            z: 3
            anchors.fill: parent
            readonly property int targetRow: active && view.renameRevision >= 0 ? view.page.renamedRow(view.side) : -1
            readonly property rect targetRect: targetRow >= 0
                ? (view.isDetails ? table.rowRect(targetRow) : grid.cellRect(targetRow))
                : Qt.rect(0, 0, 0, 0)
            readonly property real tileBoxSize: (view.isThumbnails ? 96 : 64) * view.unit + 12 * view.unit
            property real keptX: 0
            property real keptY: 0
            property real keptMaxWidth: 200 * view.unit
            readonly property real computedX: view.isDetails ? table.inset + 30 * view.unit
                : view.isTile ? targetRect.x + targetRect.width / 2
                : targetRect.x + 30 * view.unit
            readonly property real computedY: view.isTile ? targetRect.y + 6 * view.unit + tileBoxSize + 2 * view.unit
                : targetRect.y
            readonly property real computedMaxWidth: view.isDetails
                ? Math.max(48 * view.unit, (table.widths[0] ?? 200 * view.unit) - 36 * view.unit + 8 * view.unit)
                : view.isTile ? Math.max(48 * view.unit, targetRect.width - 8 * view.unit)
                : Math.max(48 * view.unit, targetRect.width - 36 * view.unit + 8 * view.unit)
            onTargetRectChanged: if (targetRow >= 0) { keptX = computedX; keptY = computedY; keptMaxWidth = computedMaxWidth }
            anchorX: targetRow >= 0 ? computedX : keptX
            anchorY: targetRow >= 0 ? computedY : keptY
            maxWidth: targetRow >= 0 ? computedMaxWidth : keptMaxWidth
            fieldHeight: view.isTile ? 20 * view.unit : 22 * view.unit
            centered: view.isTile
            textFont: view.isTile ? GlassTheme.fontOf(GlassTheme.Small) : GlassTheme.fontOf(GlassTheme.Regular)
            validate: newName => view.page.renameProblem(view.side, newName)
            onCommitted: (newName, restoreFocus) => {
                view.page.finishRename(view.side, newName)
                if (restoreFocus) view.activeView.forceActiveFocus()
            }
            onCanceled: view.activeView.forceActiveFocus()
        }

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
                const row = view.isDetails ? table.rowAt(x, y) : grid.itemAt(x, y)
                return row >= 0 && view.browser.isFolderAt(row) ? row : -1
            }
            function setDrop(index: int) {
                if (view.isDetails) table.dropIndex = index
                else grid.dropIndex = index
            }
            onEntered: drag => drag.accepted = takes(drag)
            onPositionChanged: drag => setDrop(folderAt(drag.x, drag.y))
            onExited: setDrop(-1)
            onDropped: drop => {
                setDrop(-1)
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
        y: listHost.y
        width: listHost.width
        height: listHost.height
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
            width: Math.min(implicitWidth, Math.max(72 * view.unit, 0.45 * view.width))
            Accessible.name: qsTranslate("Muxora", "Computer")
            model: view.places
            textRole: "text"
            currentIndex: view.places.findIndex(place => place.value === view.browser.place)
            onActivated: index => {
                view.page.setPlace(view.side, view.places[index].value)
                view.activeView.forceActiveFocus()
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
                    id: steps
                    model: view.browser.names
                    delegate: Row {
                        id: folder
                        required property int index
                        required property string modelData
                        readonly property Item arrow: chevron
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
                            Accessible.onPressAction: beside.find(folder.index)
                            DisclosureMark {
                                anchors.centerIn: parent
                                unit: 6 / 7 * view.unit
                                open: chevron.opens
                                color: around.containsMouse || chevron.opens ? GlassTheme.label : GlassTheme.tertiaryLabel
                            }
                            MouseArea {
                                id: around
                                anchors.fill: parent
                                anchors.leftMargin: -3 * view.unit
                                anchors.rightMargin: -3 * view.unit
                                hoverEnabled: true
                                cursorShape: Qt.ArrowCursor
                                onClicked: beside.find(folder.index)
                            }
                        }
                        Symbol { // Of the top, which has no name.
                            visible: folder.index === 0
                            anchors.verticalCenter: parent.verticalCenter
                            size: 14 * view.unit
                            name: "drive"
                            shaded: true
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
                                view.activeView.forceActiveFocus()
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
        // Only its list is seen, above the arrow that asked for it.
        ComboBox {
            id: beside
            objectName: "FilesBeside"
            property int level: -1
            readonly property bool opened: popup.visible
            function find(index: int) {
                level = index
                view.browser.findBeside(view.browser.names.length - 1 - index)
            }
            width: 0
            height: parent.height
            controlSize: GlassTheme.Small
            opensAbove: true
            opacity: 0
            z: -1 // The path gets the pointer.
            activeFocusOnTab: false
            Accessible.ignored: true
            onActivated: index => view.browser.openBeside(index)
            Connections {
                target: beside.popup
                function onClosed() { if (beside.activeFocus) view.activeView.forceActiveFocus() }
            }
            Connections {
                target: view.browser
                function onBesideFound(names: list<string>, current: int) {
                    const folder = steps.itemAt(beside.level)
                    if (!folder) return // The way is another one by now.
                    beside.x = folder.arrow.mapToItem(foot, 0, 0).x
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
                view.activeView.forceActiveFocus()
            }
            onActiveFocusChanged: if (!activeFocus) editing = false
            Keys.onEscapePressed: view.activeView.forceActiveFocus()
        }
    }
}
