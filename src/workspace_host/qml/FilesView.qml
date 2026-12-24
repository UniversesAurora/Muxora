import QtQuick
import QtQuick.Controls.Basic as Basic

// One folder: where it is, a list of what is in it, and how much that is.
FocusScope {
    id: view
    required property var look // The page, for colors, fonts and scale.
    required property var page
    required property var browser
    required property int side
    readonly property real unit: look.scale
    readonly property var columns: [
        {key: "name", width: 0},
        {key: "size", width: 80},
        {key: "modified", width: 130},
        {key: "permissions", width: 90},
        {key: "owner", width: 80}
    ]
    // Those with something in them, as far as there is room beside the name.
    readonly property int shownColumns: {
        let room = width - 180 * unit, count = 1
        const all = browser.place === "local" ? 3 : 5
        while (count < all && room >= columns[count].width * unit) room -= columns[count++].width * unit
        return count
    }
    readonly property real nameWidth: columns.slice(1, shownColumns).reduce((left, column) => left - column.width * unit, width)
    // The address gets a line of its own then.
    readonly property bool narrow: width < 480 * unit
    onActiveFocusChanged: if (activeFocus) page.active = side

    component Label: Text {
        color: view.look.colors.text
        font: view.look.bodyFont
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
    }

    Row {
        id: tools
        x: 6 * view.unit
        y: 6 * view.unit
        spacing: 2 * view.unit
        PageButton { objectName: "FilesBack"; look: view.look; drawing: "back"; text: view.look.texts.back; enabled: view.browser.canGoBack; onClicked: { view.browser.back(); list.forceActiveFocus() } }
        PageButton { objectName: "FilesForward"; look: view.look; drawing: "forward"; text: view.look.texts.forward; enabled: view.browser.canGoForward; onClicked: { view.browser.forward(); list.forceActiveFocus() } }
        PageButton { objectName: "FilesUp"; look: view.look; drawing: "upward"; text: view.look.texts.up; onClicked: { view.browser.up(); list.forceActiveFocus() } }
        PageButton { objectName: "FilesRefresh"; look: view.look; drawing: "renew"; text: view.look.texts.refresh; onClicked: { view.browser.refresh(); list.forceActiveFocus() } }
        PageChoice {
            objectName: "FilesPlace"
            look: view.look
            width: Math.min(150 * view.unit, view.width * 0.35)
            popupWidth: 260 * view.unit
            text: view.look.texts.place
            choices: view.page.places()
            value: view.browser.place
            onPressedChanged: if (pressed) choices = view.page.places()
            onChosen: value => view.page.setPlace(view.side, value)
        }
    }
    PageField {
        id: address
        objectName: "FilesAddress"
        look: view.look
        x: view.narrow ? 6 * view.unit : tools.x + tools.width + 6 * view.unit
        y: view.narrow ? tools.y + tools.height + 6 * view.unit : tools.y
        width: (view.narrow ? view.width : filter.x) - 6 * view.unit - x
        text: view.browser.address
        Accessible.name: view.look.texts.address
        onAccepted: { view.browser.openAddress(text); list.forceActiveFocus() }
        Keys.onEscapePressed: { text = view.browser.address; list.forceActiveFocus() }
        Connections {
            target: view.browser
            function onFolderChanged() { address.text = view.browser.address }
        }
    }
    PageField {
        id: filter
        objectName: "FilesFilter"
        look: view.look
        anchors.right: parent.right
        anchors.rightMargin: 6 * view.unit
        y: tools.y
        width: Math.min(140 * view.unit, view.width - 12 * view.unit - tools.x - tools.width)
        placeholderText: view.look.texts.filter
        onTextEdited: view.browser.filter = text
        Keys.onEscapePressed: { view.browser.filter = ""; list.forceActiveFocus() }
        Keys.onDownPressed: list.forceActiveFocus()
        Connections {
            target: view.browser
            function onViewChanged() { if (filter.text !== view.browser.filter) filter.text = view.browser.filter }
        }
    }

    Row {
        id: header
        anchors.top: address.bottom
        anchors.topMargin: 6 * view.unit
        Repeater {
            model: view.shownColumns
            Label {
                required property int index
                readonly property var column: view.columns[index]
                objectName: "FilesColumn-" + column.key
                width: index === 0 ? view.nameWidth : column.width * view.unit
                height: 24 * view.unit
                leftPadding: (index === 0 ? 30 : 6) * view.unit
                color: view.look.colors.mutedText
                text: view.look.texts[column.key] + (view.browser.sortedBy === index ? view.browser.descending ? " ▾" : " ▴" : "")
                TapHandler { onTapped: view.browser.sortBy(parent.index) }
            }
        }
    }
    Rectangle { anchors.top: header.bottom; width: parent.width; height: view.unit; color: view.look.colors.border }

    ListView {
        id: list
        objectName: "FilesList"
        // For the keys of the commands.
        readonly property var windowSystemContextKeys: ({filesFocus: true})
        property real keptY: 0
        property string typed: ""
        anchors.top: header.bottom
        anchors.topMargin: view.unit
        anchors.bottom: status.top
        width: parent.width
        clip: true
        focus: true
        activeFocusOnTab: true
        keyNavigationEnabled: false
        boundsBehavior: Flickable.StopAtBounds
        // Only for who reads the list aloud.
        currentIndex: view.browser.current
        highlightMoveDuration: 0
        highlightFollowsCurrentItem: false
        model: view.browser
        Accessible.role: Accessible.List
        Basic.ScrollBar.vertical: Basic.ScrollBar {}
        Connections {
            target: view.browser
            // It starts from the top each time it gets a new list.
            function onModelAboutToBeReset() { list.keptY = list.contentY }
            function onModelReset() {
                list.forceLayout()
                list.contentY = Math.max(0, Math.min(list.keptY, list.contentHeight - list.height))
            }
            function onFolderChanged() { list.positionViewAtBeginning() }
            function onSelectionChanged() { if (view.browser.current >= 0) list.positionViewAtIndex(view.browser.current, ListView.Contain) }
        }
        function go(to, modifiers) {
            if (count > 0) view.browser.select(Math.max(0, Math.min(count - 1, to)), modifiers & Qt.ShiftModifier ? 2 : 0)
        }
        Keys.onPressed: event => {
            const page = Math.max(1, Math.floor(height / view.look.controlHeight) - 1)
            const steps = {[Qt.Key_Up]: -1, [Qt.Key_Down]: 1, [Qt.Key_PageUp]: -page, [Qt.Key_PageDown]: page, [Qt.Key_Home]: -count, [Qt.Key_End]: count}
            if (steps[event.key] !== undefined && !(event.modifiers & Qt.AltModifier)) {
                go(view.browser.current + steps[event.key], event.modifiers)
            } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && !event.modifiers) {
                if (view.browser.current >= 0) view.browser.activate(view.browser.current)
            } else if (event.text > " " && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier))) {
                typed = typing.running ? typed + event.text : event.text
                typing.restart()
                view.browser.find(typed)
            } else {
                return
            }
            event.accepted = true
        }
        Timer { id: typing; interval: 1000 }

        // Beside the files.
        TapHandler {
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onPressedChanged: if (pressed) { list.forceActiveFocus(); if (list.itemAt(point.position.x, point.position.y + list.contentY) === null) view.browser.selectNone() }
        }

        delegate: Rectangle {
            id: row
            required property var model
            required property int index
            readonly property color ink: model.selected ? view.look.colors.selectionText : view.look.colors.text
            objectName: "File-" + model.name
            width: list.width
            height: view.look.controlHeight
            color: model.selected || dropArea.over === index ? view.look.colors.selection : hover.hovered ? view.look.colors.buttonHover : "transparent"
            Accessible.role: Accessible.ListItem
            Accessible.name: model.name
            Accessible.selected: model.selected
            PageIcon {
                x: 8 * view.unit
                width: 16 * view.unit
                anchors.verticalCenter: parent.verticalCenter
                name: row.model.isFolder ? "folder" : "file"
                color: row.ink
            }
            Row {
                height: parent.height
                Repeater {
                    model: [row.model.name + (row.model.kind === 2 ? " ↗" : ""),
                            row.model.size === undefined ? "" : view.page.sizeText(row.model.size),
                            row.model.modified === undefined ? "" : view.page.timeText(row.model.modified),
                            row.model.permissions === undefined ? "" : view.page.permissionsText(row.model.permissions),
                            row.model.owner ?? ""].slice(0, view.shownColumns)
                    Label {
                        required property int index
                        required property string modelData
                        width: index === 0 ? view.nameWidth : view.columns[index].width * view.unit
                        height: row.height
                        leftPadding: (index === 0 ? 30 : 6) * view.unit
                        rightPadding: 6 * view.unit
                        text: modelData
                        color: index === 0 || row.model.selected ? row.ink : view.look.colors.mutedText
                    }
                }
            }
            HoverHandler { id: hover }
            TapHandler {
                // One of several that are selected may be about to be dragged.
                onTapped: if (!point.modifiers && view.browser.selectedCount > 1) view.browser.select(row.index, 0)
                onDoubleTapped: view.browser.activate(row.index)
            }
            // Before the menu of the right button opens.
            TapHandler {
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressedChanged: {
                    if (!pressed) return
                    list.forceActiveFocus()
                    if (point.modifiers & Qt.ShiftModifier) view.browser.select(row.index, 2)
                    else if (point.modifiers & Qt.ControlModifier) view.browser.select(row.index, 1)
                    else if (!row.model.selected) view.browser.select(row.index, 0)
                }
            }
            DragHandler {
                target: null
                onActiveChanged: {
                    if (active && view.page.dragFromServer(view.side)) return
                    if (active) dragged.Drag.mimeData = view.page.dragged(view.side)
                    dragged.Drag.active = active
                }
            }
            Item {
                id: dragged
                Drag.dragType: Drag.Automatic
                Drag.supportedActions: Qt.CopyAction | Qt.MoveAction
                Drag.proposedAction: Qt.MoveAction
            }
        }

        DropArea {
            id: dropArea
            readonly property string type: "application/x-muxora-files"
            property int over: -1 // The folder below the mouse.
            anchors.fill: parent
            function takes(drag) { return drag.hasUrls || drag.formats.includes(type) }
            function folderAt(x, y) {
                const item = list.itemAt(x, y + list.contentY)
                return item && item.model.isFolder ? item.index : -1
            }
            onEntered: drag => drag.accepted = takes(drag)
            onPositionChanged: drag => over = folderAt(drag.x, drag.y)
            onExited: over = -1
            onDropped: drop => {
                over = -1
                const ours = drop.formats.includes(type) ? drop.getDataAsArrayBuffer(type) : new ArrayBuffer(0)
                view.page.drop(view.side, folderAt(drop.x, drop.y), drop.urls, ours)
                // The files are taken care of here, whatever the other side would do after a move.
                drop.accept(Qt.CopyAction)
            }
        }
    }

    Label {
        objectName: "FilesProblem"
        anchors.fill: list
        anchors.margins: 12 * view.unit
        visible: text !== ""
        verticalAlignment: Text.AlignTop
        wrapMode: Text.Wrap
        elide: Text.ElideNone
        color: view.look.colors.mutedText
        text: view.browser.problem
    }

    Label {
        id: status
        objectName: "FilesStatus"
        anchors.bottom: parent.bottom
        x: 8 * view.unit
        width: parent.width - 16 * view.unit
        height: 22 * view.unit
        color: view.look.colors.mutedText
        text: view.browser.busy ? view.look.texts.busy
            : view.browser.selectedCount > 0 ? view.look.texts.selected.arg(list.count).arg(view.browser.selectedCount) : view.look.texts.items.arg(list.count)
    }
}
