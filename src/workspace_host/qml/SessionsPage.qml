import QtQuick
import QtQuick.Templates as T
import GlassUi

// The user's own sessions in their folders, and the hosts of the OpenSSH
// configuration. A double click or Enter opens a terminal on one.
Page {
    id: root
    required property QtObject sessions
    readonly property real unit: GlassTheme.unit

    Toolbar {
        id: bar
        width: parent.width
        view: notice.visible ? null : list
        leading: SearchField {
            id: search
            objectName: "SessionsFilter"
            width: Math.max(110 * root.unit, bar.groupsStart - 20 * root.unit)
            placeholderText: qsTranslate("Muxora", "Search for a name or an address…")
            onTextChanged: root.sessions.filter = text
            Keys.onDownPressed: list.forceActiveFocus(Qt.TabFocusReason)
            onAccepted: root.sessions.activate()
        }
        ToolGroup {
            ToolButton {
                objectName: "SessionsConnect"
                icon.name: "connect"
                tip: qsTranslate("Muxora", "Connect to a server…")
                onClicked: root.sessions.connectQuickly()
            }
            ToolButton {
                id: sortButton
                objectName: "SessionsSort"
                separated: true
                icon.name: "list"
                tip: qsTranslate("Muxora", "Sort")
                onClicked: ContextMenu.openAtItem(sortMenu, visible ? sortButton : bar.moreButton)
                Menu {
                    id: sortMenu
                    objectName: "SessionsSortMenu"
                    onAboutToShow: {
                        ControlValue.set(sortManualItem, "checked", root.sessions.sortOrder === "manual")
                        ControlValue.set(sortNameItem, "checked", root.sessions.sortOrder === "name")
                        ControlValue.set(sortRecentItem, "checked", root.sessions.sortOrder === "recent")
                    }
                    MenuItem {
                        id: sortManualItem
                        objectName: "SessionsSort/manual"
                        text: qsTranslate("Muxora", "Default order")
                        checkable: true
                        checked: root.sessions.sortOrder === "manual"
                        onTriggered: root.sessions.sortOrder = "manual"
                    }
                    MenuItem {
                        id: sortNameItem
                        objectName: "SessionsSort/name"
                        text: qsTranslate("Muxora", "Name")
                        checkable: true
                        checked: root.sessions.sortOrder === "name"
                        onTriggered: root.sessions.sortOrder = "name"
                    }
                    MenuItem {
                        id: sortRecentItem
                        objectName: "SessionsSort/recent"
                        text: qsTranslate("Muxora", "Recently used")
                        checkable: true
                        checked: root.sessions.sortOrder === "recent"
                        onTriggered: root.sessions.sortOrder = "recent"
                    }
                }
            }
            ToolButton {
                objectName: "SessionsNew"
                separated: true
                icon.name: "add"
                tip: qsTranslate("Muxora", "New session…")
                onClicked: root.sessions.create()
            }
        }
    }
    Label {
        id: notice
        objectName: "SessionsNotice"
        x: 20 * root.unit
        y: bar.height
        width: parent.width - 2 * x
        visible: text !== ""
        wrapMode: Text.Wrap
        color: GlassTheme.destructive
        text: root.sessions.problem
    }
    EmptyNote {
        visible: list.count === 0 && !notice.visible
        symbol: search.text ? "search" : "server"
        title: search.text ? qsTranslate("Muxora", "No Results") : qsTranslate("Muxora", "No sessions")
        Button {
            objectName: "SessionsEmptyNew"
            visible: !search.text
            text: qsTranslate("Muxora", "New session…")
            onClicked: root.sessions.runNewSession()
        }
    }

    ListView {
        id: list
        objectName: "SessionsList"
        property int dragIndex: -1
        property int dropIndex: -1
        y: notice.visible ? notice.y + notice.height : bar.height
        width: parent.width
        height: parent.height - y
        topMargin: 4 * root.unit
        bottomMargin: 8 * root.unit
        clip: notice.visible
        displayMarginBeginning: Math.ceil(y)
        focus: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
        T.ScrollBar.vertical: ScrollBar {}
        currentIndex: -1
        highlightMoveDuration: 0
        model: root.sessions
        Accessible.role: Accessible.List
        onCurrentIndexChanged: root.sessions.current = currentIndex
        onActiveFocusChanged: if (!activeFocus) cancelDrag()
        function rowAt(x: real, y: real): int {
            const at = contentItem.mapFromItem(list, x, y)
            return indexAt(at.x, at.y)
        }
        function cancelDrag() {
            dragIndex = -1
            dropIndex = -1
        }
        Shortcut {
            sequence: "Escape"
            enabled: list.dragIndex >= 0
            onActivated: list.cancelDrag()
        }
        Connections {
            target: list.Window.window
            function onActiveChanged() { if (!list.Window.active) list.cancelDrag() }
        }
        Connections {
            target: root.sessions
            function onCurrentChanged() { list.currentIndex = root.sessions.current }
            function onModelReset() { list.cancelDrag() }
            function onRowsInserted() { list.cancelDrag() }
            function onRowsRemoved() { list.cancelDrag() }
        }
        DragHandler {
            id: drag
            target: null
            enabled: list.count > 0
            acceptedDevices: PointerDevice.Mouse
            acceptedButtons: Qt.LeftButton
            onActiveChanged: {
                if (!active) return
                const from = list.rowAt(centroid.pressPosition.x, centroid.pressPosition.y)
                if (root.sessions.canDrag(from)) {
                    list.dragIndex = from
                    const over = list.rowAt(centroid.position.x, centroid.position.y)
                    list.dropIndex = root.sessions.canDrop(from, over) ? over : -1
                }
            }
            // Qt emits activeChanged(false) before canceled, so distinguish drop
            // from grab cancellation by the grab transition.
            onGrabChanged: (transition, point) => {
                if (transition === PointerDevice.UngrabExclusive) {
                    const from = list.dragIndex
                    const to = list.dropIndex
                    list.cancelDrag()
                    if (from >= 0 && to >= 0) root.sessions.dropRow(from, to)
                } else if (transition === PointerDevice.CancelGrabExclusive) {
                    list.cancelDrag()
                }
            }
            onCanceled: list.cancelDrag()
            onCentroidChanged: {
                if (!active || list.dragIndex < 0) return
                const over = list.rowAt(centroid.position.x, centroid.position.y)
                list.dropIndex = root.sessions.canDrop(list.dragIndex, over) ? over : -1
            }
        }
        // As in the outlines of macOS.
        function fold(open: bool) {
            const entry = currentItem?.model
            if (entry?.kind === "folder" && entry.open !== open) root.sessions.activate()
        }
        Keys.onLeftPressed: fold(false)
        Keys.onRightPressed: fold(true)
        Keys.onReturnPressed: root.sessions.activate()
        Keys.onEnterPressed: root.sessions.activate()
        Keys.onDeletePressed: if (currentItem && ["session", "host"].includes(currentItem.model.kind)) root.sessions.remove()
        delegate: ItemDelegate {
            id: row
            required property var model
            required property int index
            readonly property bool heading: model.kind === "group"
            readonly property bool folder: model.kind === "folder"
            objectName: "Session-" + model.name
            margin: 10 * root.unit
            width: list.width
            implicitHeight: 28 * root.unit
            cornerRadius: 8 * root.unit
            leftPadding: margin + (heading ? 8 : 4 + 14 * model.depth) * root.unit
            highlighted: ListView.isCurrentItem || list.dropIndex === index
            emphasized: list.activeFocus || list.dropIndex === index
            opacity: list.dragIndex === index ? 0.5 : 1
            truncated: name.truncated || address.truncated
            tip: model.address ? model.name + "\n" + model.address : model.name
            Accessible.name: model.address ? model.name + ", " + model.address : model.name
            Accessible.expandable: folder
            Accessible.expanded: folder && model.open
            function activate() {
                list.currentIndex = row.index
                root.sessions.activate()
            }
            onDoubleClicked: root.sessions.activate()
            // Before the menu of the right button opens, for which Qt leaves no
            // room with a TapHandler.
            PointHandler {
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onActiveChanged: if (active) {
                    list.forceActiveFocus(Qt.MouseFocusReason)
                    list.currentIndex = row.index
                }
            }
            contentItem: Item {
                readonly property real trailing: badges.width > 0 ? badges.width + 6 * root.unit : 0
                Disclosure {
                    id: arrow
                    objectName: "SessionFold-" + row.model.name
                    anchors.verticalCenter: parent.verticalCenter
                    visible: row.folder
                    width: 16 * root.unit
                    focusPolicy: Qt.NoFocus
                    Accessible.ignored: true
                    enabled: root.sessions.filter === ""
                    checked: row.model.open
                    onClicked: {
                        checked = Qt.binding(() => row.model.open)
                        list.currentIndex = row.index
                        root.sessions.activate()
                    }
                }
                Symbol {
                    id: glyph
                    visible: !row.heading
                    x: 16 * root.unit
                    anchors.verticalCenter: parent.verticalCenter
                    name: row.model.symbol
                    shaded: true
                    color: row.accented ? GlassTheme.accentLabel : glyph.isLogo ? glyph.ownColor : GlassTheme.accent
                }
                Label {
                    id: name
                    x: row.heading ? 0 : glyph.x + glyph.width + 7 * root.unit
                    width: Math.max(0, Math.min(implicitWidth, parent.width - parent.trailing - x))
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    text: row.model.name
                    font.pixelSize: (row.heading ? 11 : 13) * root.unit
                    font.weight: row.heading ? Font.DemiBold : Font.Normal
                    color: row.accented ? GlassTheme.accentLabel : row.heading ? GlassTheme.secondaryLabel : GlassTheme.label
                }
                Label {
                    id: address
                    x: name.x + name.width + 8 * root.unit
                    width: Math.max(0, parent.width - parent.trailing - x)
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    text: row.model.address
                    color: row.accented ? GlassTheme.accentSecondaryLabel : GlassTheme.secondaryLabel
                }
                Row {
                    id: badges
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 6 * root.unit
                    RoundRect {
                        objectName: "SessionColor-" + row.model.name
                        visible: row.model.color.a > 0
                        anchors.verticalCenter: parent.verticalCenter
                        width: 8 * root.unit
                        height: width
                        radius: width / 2
                        color: row.model.color
                        borderWidth: 1
                        borderColor: row.accented ? GlassTheme.accentLabel : GlassTheme.ink(0.15)
                    }
                    Symbol {
                        objectName: "SessionFavorite-" + row.model.name
                        visible: row.model.favorite
                        anchors.verticalCenter: parent.verticalCenter
                        size: 12 * root.unit
                        name: "star"
                        filled: true
                        color: row.accented ? GlassTheme.accentLabel : GlassTheme.secondaryLabel
                    }
                }
            }
        }
    }
}
