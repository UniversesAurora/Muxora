// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Rows of several columns under a header, as the inset tables of macOS. The
// header sorts and the lines in it change the widths. Its model does the
// sorting: it follows sortRequested() and sets `sortRole`.
//
// One row is selected, `currentIndex`. Where several can be, the model keeps
// which: `selectedRole` names the role that tells it, and `currentIndex` too is
// left to whoever follows selectionRequested().
FocusScope {
    id: control
    property list<TableColumn> columns
    property alias model: list.model
    property alias currentIndex: list.currentIndex
    readonly property alias count: list.count
    // The selected row in the model.
    readonly property var currentEntry: list.currentItem?.entry ?? null
    property string sortRole
    property bool sortDescending: false
    property string selectedRole
    // For the row it is opened on, which is selected first.
    property T.Menu menu: null
    // Whether a row that is dragged goes to dragStarted().
    property bool draggable: false
    // The bar right above, if the rows are to scroll under it. It has to be
    // there whenever the table is: the header is in it. Tables of which one is
    // shown at a time may have the same.
    property Toolbar bar: null
    // The row that something dragged would go to.
    property int dropIndex: -1
    // Stays where it is when the model is reset.
    property bool keepsPlace: false
    // Whether typing goes to typed(), for the model to find a row.
    property bool findsTyped: false
    signal sortRequested(role: string, descending: bool)
    // By a double click or Enter.
    signal activated(index: int)
    // By the user; with `index` -1 beside the rows. Shift extends the selection to the row,
    // Ctrl adds or removes it, as elsewhere.
    signal selectionRequested(index: int, modifiers: int)
    signal dragStarted(index: int)
    // What was typed without a pause.
    signal typed(text: string)

    function showRow(index: int) { list.positionViewAtIndex(index, ListView.Contain) }
    function showBeginning() { list.positionViewAtBeginning() }
    // The row at a point of the table, or -1.
    function rowAt(x: real, y: real): int {
        const at = mapToItem(list.contentItem, x, y)
        return y < header.height ? -1 : list.indexAt(at.x, at.y)
    }

    readonly property real unit: GlassTheme.unit
    readonly property real inset: 10 * unit
    property real rowHeight: 24 * unit
    // For the columns, in their unit.
    readonly property real room: (width - 2 * inset) / unit
    readonly property var shown: columns.filter(column => column.shown)
    readonly property var widths: {
        let fixed = 0, filling = 0
        for (const column of shown) {
            if (column.fills) filling += column.width
            else fixed += column.width
        }
        const share = Math.max(0, room - fixed) / filling
        return shown.map(column => unit * (column.fills ? Math.max(column.minimumWidth, share * column.width) : column.width))
    }
    // Moves the line after a column. Everything beyond the next one stays.
    function moveLine(index: int, by: real) {
        const before = shown[index], after = shown[index + 1]
        const now = widths.map(width => width / unit)
        const change = Math.max(before.minimumWidth - now[index], Math.min(now[index + 1] - after.minimumWidth, by / unit))
        now[index] += change
        now[index + 1] -= change
        // What gets less first, or they need more room than there is meanwhile
        // and a column that goes away for want of it takes the line along.
        const all = shown
        all.forEach((column, at) => column.width = Math.min(column.width, now[at]))
        all.forEach((column, at) => column.width = now[at])
    }

    implicitWidth: 400 * unit
    implicitHeight: 200 * unit

    component Cells: Row {
        id: cells
        required property int row
        required property var entry
        required property bool accented
        x: control.inset
        height: parent.height
        Repeater {
            model: control.shown
            delegate: Item {
                id: place
                required property int index
                required property TableColumn modelData
                width: control.widths[index] ?? 0
                height: cells.height
                Loader {
                    x: (place.index === 0 ? 8 : 11) * control.unit
                    width: place.width - x - 6 * control.unit
                    height: parent.height
                    sourceComponent: place.modelData.cell ?? plain
                    onLoaded: {
                        const cell = item as TableCell
                        cell.column = place.modelData
                        cell.entry = Qt.binding(() => cells.entry)
                        cell.accented = Qt.binding(() => cells.accented)
                    }
                }
            }
        }
    }
    Component { id: plain; TableCell {} }

    Binding { target: control.bar; when: control.visible; property: "view"; value: list; restoreMode: Binding.RestoreNone }
    Binding { target: control.bar; when: control.visible; property: "headerHeight"; value: header.height; restoreMode: Binding.RestoreNone }
    Item {
        id: header
        parent: control.bar ?? control
        y: control.bar?.height ?? 0
        z: 1
        visible: control.visible
        enabled: control.enabled
        width: control.width
        height: 28 * control.unit
        ScrollEdge {
            anchors.fill: parent
            view: control.bar ? null : list
            strong: true
        }
        Repeater {
            model: control.shown
            delegate: Item {
                id: heading
                required property int index
                required property TableColumn modelData
                readonly property bool sorted: modelData.sortable && control.sortRole === modelData.role
                // Not from a Row: the lines lie over the headings beside them.
                x: control.inset + control.widths.slice(0, index).reduce((sum, width) => sum + width, 0)
                width: control.widths[index] ?? 0
                height: header.height
                objectName: "TableHeading/" + modelData.role
                Accessible.role: Accessible.ColumnHeader
                Accessible.name: modelData.title
                Accessible.onPressAction: sort()
                function sort() {
                    if (modelData.sortable) control.sortRequested(modelData.role, sorted && !control.sortDescending)
                }
                Rectangle {
                    visible: heading.index > 0
                    x: -1
                    y: 6 * control.unit
                    width: 1
                    height: 16 * control.unit
                    color: GlassTheme.separator
                }
                Label {
                    x: (heading.index === 0 ? 8 : 11) * control.unit
                    width: chevron.x - 4 * control.unit - x
                    height: parent.height
                    text: heading.modelData.title
                    font.pixelSize: 11 * control.unit
                    font.weight: heading.sorted ? Font.DemiBold : Font.Normal
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                }
                Mark {
                    id: chevron
                    x: parent.width - (heading.sorted ? 15 : 0) * control.unit
                    y: (parent.height - height) / 2
                    visible: heading.sorted
                    width: 6.5 * control.unit
                    height: 3.5 * control.unit
                    thickness: 1.2 * control.unit
                    color: GlassTheme.secondaryLabel
                    path: control.sortDescending ? "M 0 0 L 0.5 1 L 1 0" : "M 0 1 L 0.5 0 L 1 1"
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: heading.sort()
                }
                MouseArea {
                    objectName: "TableLine/" + heading.modelData.role
                    visible: heading.index > 0
                    x: -4 * control.unit
                    width: 8 * control.unit
                    height: parent.height
                    cursorShape: Qt.SplitHCursor
                    preventStealing: true
                    property real grip: 0
                    onPressed: mouse => grip = mouse.x
                    onPositionChanged: mouse => control.moveLine(heading.index - 1, mouse.x - grip)
                }
            }
        }
        Rectangle {
            y: parent.height - 1
            width: parent.width
            height: 1
            color: GlassTheme.separator
        }
    }

    component Stripe: RoundRect {
        x: control.inset
        width: control.width - 2 * x
        height: control.rowHeight
        radius: 6 * control.unit
        color: GlassTheme.stripe
    }
    Item {
        y: -(control.bar?.height ?? 0)
        width: parent.width
        height: parent.height - y
        clip: list.contentHeight + list.topMargin + list.bottomMargin > list.height
        // The stripes go on where the rows end.
        Item {
            anchors.fill: list
            clip: true
            Repeater {
                model: Math.max(0, Math.ceil((list.height - list.topMargin) / control.rowHeight) - list.count)
                delegate: Stripe {
                    required property int index
                    y: list.topMargin + (list.count + index) * control.rowHeight
                    visible: (list.count + index) % 2 === 1
                }
            }
        }
        ListView {
            id: list
            objectName: "TableRows"
            y: parent.height - height
            width: parent.width
            height: control.height - header.height
            displayMarginBeginning: Math.ceil(y)
            topMargin: 5 * control.unit
            bottomMargin: 5 * control.unit
            focus: true
            activeFocusOnTab: true
            currentIndex: -1
            keyNavigationEnabled: false
            reuseItems: true
            highlightMoveDuration: 0
            highlightResizeDuration: 0
            boundsBehavior: Flickable.StopAtBounds
            acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
            T.ScrollBar.vertical: ScrollBar {}
            Accessible.role: Accessible.Table

            readonly property int page: Math.max(1, Math.floor(height / control.rowHeight) - 1)
            function select(index: int, modifiers: int) {
                if (count === 0) return
                index = Math.max(0, Math.min(count - 1, index))
                choose(index, modifiers & Qt.ShiftModifier)
            }
            function choose(index: int, modifiers: int) {
                if (!control.selectedRole) currentIndex = index
                control.selectionRequested(index, modifiers)
            }
            property string search
            Timer {
                id: pause
                interval: 1000
            }
            property real kept: 0
            Connections {
                target: control.keepsPlace ? control.model : null
                function onModelAboutToBeReset() { list.kept = list.contentY }
                function onModelReset() {
                    list.forceLayout()
                    list.contentY = list.kept
                    list.returnToBounds()
                }
            }
            Keys.onPressed: event => {
                event.accepted = true
                if (event.modifiers & (Qt.AltModifier | Qt.ControlModifier)) {
                    event.accepted = false
                    return
                }
                switch (event.key) {
                case Qt.Key_Up:
                    if (currentIndex === 0) event.accepted = false // Perhaps on to what is above.
                    else select(currentIndex - 1, event.modifiers)
                    break
                case Qt.Key_Down: select(currentIndex + 1, event.modifiers); break
                case Qt.Key_Home: select(0, event.modifiers); break
                case Qt.Key_End: select(count - 1, event.modifiers); break
                case Qt.Key_PageUp: select(currentIndex - page, event.modifiers); break
                case Qt.Key_PageDown: select(currentIndex + page, event.modifiers); break
                case Qt.Key_Return:
                case Qt.Key_Enter: if (currentItem) control.activated(currentIndex); break
                case Qt.Key_Menu:
                    if (control.menu) openMenu()
                    else event.accepted = false
                    break
                case Qt.Key_F10:
                    if (control.menu && event.modifiers === Qt.ShiftModifier) openMenu()
                    else event.accepted = false
                    break
                default:
                    // A space only within a word: by itself it is for the row.
                    event.accepted = control.findsTyped && (event.text > " " || (event.text === " " && pause.running))
                    if (!event.accepted) return
                    search = pause.running ? search + event.text : event.text
                    pause.restart()
                    control.typed(search)
                }
            }
            function openMenu() {
                if (currentItem) control.menu.popup(currentItem, Qt.point(control.inset + 8 * control.unit, currentItem.height))
            }

            MouseArea {
                parent: list
                z: -1
                anchors.fill: parent
                onPressed: {
                    list.forceActiveFocus(Qt.MouseFocusReason)
                    list.choose(-1, Qt.NoModifier)
                }
            }
            // Before a menu opens for what is chosen then. Qt asks for none
            // where a MouseArea takes the right button.
            PointHandler {
                parent: list
                acceptedButtons: Qt.RightButton
                onActiveChanged: {
                    if (!active) return
                    list.forceActiveFocus(Qt.MouseFocusReason)
                    const at = list.contentItem.mapFromItem(list, point.position)
                    const row = list.itemAtIndex(list.indexAt(at.x, at.y))
                    if (!row?.chosen) list.choose(row?.index ?? -1, Qt.NoModifier)
                    if (row && control.menu) control.menu.popup()
                }
            }

            delegate: Item {
                id: row
                required property int index
                required property var model
                readonly property var entry: model.modelData ?? model
                readonly property bool chosen: control.selectedRole ? entry[control.selectedRole] ?? false : ListView.isCurrentItem
                readonly property bool accented: control.dropIndex === index || (chosen && list.activeFocus && Window.active)
                objectName: "TableRow/" + (entry[control.shown[0]?.role] ?? "")
                width: list.width
                height: control.rowHeight
                Accessible.role: Accessible.ListItem
                Accessible.name: control.shown.map(column => entry[column.role] ?? "").filter(text => text !== "").join(", ")
                Accessible.selected: chosen
                Accessible.onPressAction: control.activated(index)
                Stripe {
                    visible: row.accented || row.chosen || row.index % 2 === 1
                    color: row.accented ? GlassTheme.selection : row.chosen ? GlassTheme.inactiveSelection : GlassTheme.stripe
                }
                MouseArea {
                    anchors.fill: parent
                    preventStealing: true
                    property point start
                    property bool waits: false // One of several, which may all be dragged.
                    property bool drags: false
                    onPressed: mouse => {
                        list.forceActiveFocus(Qt.MouseFocusReason)
                        start = Qt.point(mouse.x, mouse.y)
                        drags = false
                        const modifiers = mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)
                        waits = control.selectedRole !== "" && row.chosen && !modifiers
                        if (!waits) list.choose(row.index, modifiers)
                    }
                    onPositionChanged: mouse => {
                        if (!control.draggable || drags
                            || Math.hypot(mouse.x - start.x, mouse.y - start.y) < Application.styleHints.startDragDistance) return
                        drags = true
                        control.dragStarted(row.index)
                    }
                    onClicked: {
                        if (waits && !drags) control.selectionRequested(row.index, Qt.NoModifier)
                    }
                    onDoubleClicked: control.activated(row.index)
                }
                Cells {
                    row: row.index
                    entry: row.entry
                    accented: row.accented
                }
            }
        }
    }
}
