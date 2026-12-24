// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Rows of several columns under a header, one of them selected, as the inset
// tables of macOS. The header sorts and the lines in it change the widths. Its
// model does the sorting: it follows sortRequested() and sets `sortRole`.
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
    // For the row it is opened on, which is selected first.
    property T.Menu menu: null
    signal sortRequested(role: string, descending: bool)
    // By a double click or Enter.
    signal activated(index: int)

    function showRow(index: int) { list.positionViewAtIndex(index, ListView.Contain) }

    readonly property real unit: GlassTheme.unit
    readonly property real inset: 10 * unit
    readonly property real rowHeight: 24 * unit
    readonly property var shown: columns.filter(column => column.shown)
    readonly property var widths: {
        let fixed = 0, filling = 0
        for (const column of shown) {
            if (column.fills) filling += column.width
            else fixed += column.width
        }
        const share = Math.max(0, (width - 2 * inset) / unit - fixed) / filling
        return shown.map(column => unit * (column.fills ? Math.max(column.minimumWidth, share * column.width) : column.width))
    }
    // Moves the line after a column. Everything beyond the next one stays.
    function moveLine(index: int, by: real) {
        const before = shown[index], after = shown[index + 1]
        const now = widths.map(width => width / unit)
        const change = Math.max(before.minimumWidth - now[index], Math.min(now[index + 1] - after.minimumWidth, by / unit))
        now[index] += change
        now[index + 1] -= change
        shown.forEach((column, at) => column.width = now[at])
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
                        cell.role = place.modelData.role
                        cell.entry = Qt.binding(() => cells.entry)
                        cell.accented = Qt.binding(() => cells.accented)
                    }
                }
            }
        }
    }
    Component { id: plain; TableCell {} }

    Item {
        id: header
        width: parent.width
        height: 28 * control.unit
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
        y: header.height
        width: parent.width
        height: parent.height - y
        topMargin: 5 * control.unit
        bottomMargin: 5 * control.unit
        clip: contentHeight + topMargin + bottomMargin > height
        focus: true
        activeFocusOnTab: true
        currentIndex: -1
        keyNavigationEnabled: true
        reuseItems: true
        highlightMoveDuration: 0
        highlightResizeDuration: 0
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
        T.ScrollBar.vertical: ScrollBar {}
        Accessible.role: Accessible.Table

        readonly property int page: Math.max(1, Math.floor(height / control.rowHeight) - 1)
        function select(index: int) {
            if (count === 0) return
            currentIndex = Math.max(0, Math.min(count - 1, index))
        }
        Keys.onPressed: event => {
            event.accepted = true
            switch (event.key) {
            case Qt.Key_Home: select(0); break
            case Qt.Key_End: select(count - 1); break
            case Qt.Key_PageUp: select(currentIndex - page); break
            case Qt.Key_PageDown: select(currentIndex + page); break
            case Qt.Key_Return:
            case Qt.Key_Enter: if (currentIndex >= 0) control.activated(currentIndex); break
            case Qt.Key_Menu: openMenu(); break
            case Qt.Key_F10:
                if (event.modifiers === Qt.ShiftModifier) openMenu()
                else event.accepted = false
                break
            default: event.accepted = false
            }
        }
        function openMenu() {
            if (control.menu && currentItem) control.menu.popup(currentItem, Qt.point(control.inset + 8 * control.unit, currentItem.height))
        }

        delegate: Item {
            id: row
            required property int index
            required property var model
            readonly property var entry: model.modelData ?? model
            readonly property bool current: ListView.isCurrentItem
            readonly property bool accented: current && list.activeFocus && Window.active
            width: list.width
            height: control.rowHeight
            Accessible.role: Accessible.ListItem
            Accessible.name: control.shown.map(column => entry[column.role] ?? "").filter(text => text !== "").join(", ")
            Accessible.selected: current
            Accessible.onPressAction: control.activated(index)
            Stripe {
                visible: row.current || row.index % 2 === 1
                color: row.accented ? GlassTheme.selection : row.current ? GlassTheme.inactiveSelection : GlassTheme.stripe
            }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: mouse => {
                    list.forceActiveFocus(Qt.MouseFocusReason)
                    list.currentIndex = row.index
                    if (mouse.button === Qt.RightButton && control.menu) control.menu.popup()
                }
                onDoubleClicked: mouse => { if (mouse.button === Qt.LeftButton) control.activated(row.index) }
            }
            Cells {
                row: row.index
                entry: row.entry
                accented: row.accented
            }
        }
    }
}
