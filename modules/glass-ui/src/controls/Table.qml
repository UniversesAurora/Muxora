// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Rows of several columns under a header, as the inset tables of macOS. The
// header sorts, reorders columns, offers a column menu and changes widths. Its
// model does the sorting: it follows sortRequested() and sets `sortRole`.
//
// One row is selected, `currentIndex`. Where several can be, the model keeps
// which: `selectedRole` names the role that tells it, and `currentIndex` too is
// left to whoever follows selectionRequested().
FocusScope {
    id: control
    property list<TableColumn> columns
    // Roles in display order; non-movable columns always stay first and any
    // unlisted columns follow in declaration order.
    property var columnOrder: []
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
    // Whether right-clicking the header opens the column picker and auto-fit menu.
    property bool customizable: false
    // Whether movable column headers can be dragged to reorder.
    property bool reorderable: false
    // Whether dragging from blank space draws a rubber-band selection.
    property bool bandSelectable: selectedRole !== ""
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
    // The first and the last row a rubber band touches, or nothing. `start` is
    // true on the first update so the model can snapshot its selection before
    // applying Shift/Ctrl; `current` is the row at the dragged end, or -1.
    signal bandSelectionRequested(ranges: list<int>, modifiers: int, start: bool, current: int)
    signal bandSelectionCanceled()
    signal dragStarted(index: int)
    // What was typed without a pause.
    signal typed(text: string)
    signal columnVisibilityRequested(role: string, shown: bool)
    signal columnOrderRequested(order: list<string>)
    // Emitted after any user edit to column visibility, order or width.
    signal columnsEdited()

    function showRow(index: int) { if (!band.active) list.positionViewAtIndex(index, ListView.Contain) }
    function showBeginning() { list.positionViewAtBeginning() }
    // The row at a point of the table, or -1.
    function rowAt(x: real, y: real): int {
        const at = mapToItem(list.contentItem, x, y)
        return y < header.height ? -1 : list.indexAt(at.x, at.y)
    }
    // Row geometry in table coordinates, for overlays such as inline rename.
    function rowRect(index: int): rect {
        if (index < 0) return Qt.rect(0, 0, 0, 0)
        return Qt.rect(inset, header.height + index * rowHeight - list.contentY, width - 2 * inset, rowHeight)
    }

    readonly property real unit: GlassTheme.unit
    readonly property real inset: 10 * unit
    readonly property real headerHeight: header.height
    readonly property alias contentY: list.contentY
    property real rowHeight: 24 * unit
    // For the columns, in their unit.
    readonly property real room: (width - 2 * inset) / unit
    readonly property var orderedColumns: {
        const all = Array.from(columns)
        const fixed = all.filter(column => !column.movable)
        if (!columnOrder || columnOrder.length === 0) return all
        const byRole = {}
        for (const column of all) byRole[column.role] = column
        const result = fixed.slice()
        const seen = new Set(fixed.map(column => column.role))
        for (const role of columnOrder) {
            if (byRole[role] && !seen.has(role)) {
                result.push(byRole[role])
                seen.add(role)
            }
        }
        for (const column of all) {
            if (!seen.has(column.role)) result.push(column)
        }
        return result
    }
    readonly property var shown: orderedColumns.filter(column => column.available && column.wanted && column.shown)
    readonly property var widths: {
        let fixed = 0, filling = 0
        for (const column of shown) {
            if (column.fills) filling += column.width
            else fixed += column.width
        }
        const share = filling > 0 ? Math.max(0, room - fixed) / filling : 0
        return shown.map(column => unit * (column.fills ? Math.max(Math.min(column.minimumWidth, room), share * column.width) : column.width))
    }
    // Moves the line after a column. Everything beyond the next one stays.
    function moveLine(index: int, by: real) {
        const before = shown[index], after = shown[index + 1]
        if (!before || !after) return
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
    function measureColumn(colIndex: int): real {
        const column = shown[colIndex]
        if (!column) return 0
        const heading = headingRepeater.itemAt(colIndex)
        let needed = heading ? heading.naturalWidth : 0
        const top = list.contentY
        const bottom = top + list.height
        for (const child of list.contentItem.children) {
            if (!child || !child.visible || typeof child.cellNaturalWidth !== "function") continue
            if (child.y + child.height < top || child.y > bottom) continue
            needed = Math.max(needed, child.cellNaturalWidth(colIndex))
        }
        return Math.max(column.minimumWidth, Math.ceil(needed / unit))
    }
    function fitColumn(colIndex: int) {
        if (colIndex < 0 || colIndex >= shown.length) return
        const column = shown[colIndex]
        const wanted = measureColumn(colIndex)
        if (column.fills) {
            if (colIndex + 1 < shown.length) moveLine(colIndex, wanted * unit - widths[colIndex])
        } else {
            let others = 0
            for (let i = 0; i < shown.length; ++i) {
                if (i === colIndex) continue
                others += shown[i].fills ? shown[i].minimumWidth : shown[i].width
            }
            const limit = Math.max(column.minimumWidth, room - others)
            column.width = Math.max(column.minimumWidth, Math.min(wanted, limit))
        }
        columnsEdited()
    }
    function fitAllColumns() {
        let minFilling = 0
        for (const column of shown) {
            if (column.fills) minFilling += column.minimumWidth
        }
        const fixedBudget = Math.max(0, room - minFilling)
        const measured = shown.map((_, i) => measureColumn(i))
        let fixedTotal = 0
        for (let i = 0; i < shown.length; ++i) {
            if (!shown[i].fills) fixedTotal += measured[i]
        }
        const excess = Math.max(0, fixedTotal - fixedBudget)
        for (let i = 0; i < shown.length; ++i) {
            const column = shown[i]
            if (column.fills) {
                column.width = measured[i]
            } else {
                let width = measured[i]
                if (excess > 0 && fixedTotal > 0)
                    width = Math.max(column.minimumWidth, Math.floor(width - excess * (width / fixedTotal)))
                column.width = width
            }
        }
        columnsEdited()
    }
    function updateBand(modifiers: int, start: bool) {
        const beside = band.bandRight <= inset || band.bandLeft >= width - inset
        const first = Math.max(0, Math.floor(band.bandTop / rowHeight))
        const last = Math.min(list.count, Math.ceil(band.bandBottom / rowHeight)) - 1
        if (beside || first > last) band.tell([], modifiers, start, -1)
        else band.tell([first, last], modifiers, start, band.current.y < band.origin.y ? first : last)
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
        function cellNaturalWidth(colIndex: int): real {
            const place = cellRepeater.itemAt(colIndex)
            return place ? place.naturalWidth : 0
        }
        function firstCellRight(): real {
            const place = cellRepeater.itemAt(0)
            return place ? control.inset + place.contentRight : control.inset
        }
        Repeater {
            id: cellRepeater
            model: control.shown
            delegate: Item {
                id: place
                required property int index
                required property TableColumn modelData
                readonly property real naturalWidth: loader.item ? loader.x + (loader.item as TableCell).naturalWidth + 6 * control.unit : 0
                readonly property real contentRight: loader.item ? loader.x + Math.min(loader.width, (loader.item as TableCell).contentWidth) : 0
                width: control.widths[index] ?? 0
                height: cells.height
                Loader {
                    id: loader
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

    Menu {
        id: headerMenu
        objectName: "TableHeaderMenu"
        Instantiator {
            model: control.customizable ? control.orderedColumns.filter(column => column.available) : []
            delegate: MenuItem {
                required property TableColumn modelData
                objectName: "TableColumnItem/" + modelData.role
                text: modelData.title
                checkable: true
                checked: modelData.wanted
                enabled: modelData.hidable
                onTriggered: {
                    const next = !modelData.wanted
                    ControlValue.set(modelData, "wanted", next)
                    control.columnVisibilityRequested(modelData.role, next)
                    control.columnsEdited()
                }
            }
            onObjectAdded: (index, object) => headerMenu.insertItem(index, object as T.MenuItem)
            onObjectRemoved: (index, object) => headerMenu.removeItem(object as T.MenuItem)
        }
        MenuSeparator {}
        MenuItem {
            objectName: "TableAutoFitAll"
            text: qsTr("Auto-fit all columns")
            onTriggered: control.fitAllColumns()
        }
    }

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
        property int dragged: -1
        property int dragTarget: -1
        property real dragX: 0
        property real dragWidth: 0
        readonly property int firstMovable: {
            for (let i = 0; i < control.shown.length; ++i) {
                if (control.shown[i].movable) return i
            }
            return control.shown.length
        }
        readonly property real movableMinX: control.inset + control.widths.slice(0, firstMovable).reduce((sum, width) => sum + width, 0)
        readonly property real totalEnd: control.inset + control.widths.reduce((sum, width) => sum + width, 0)

        function slotFor(x: real): int {
            const first = firstMovable
            const count = control.shown.length
            if (dragged < first || count <= first) return dragged
            const origin = control.inset + control.widths.slice(0, dragged).reduce((sum, width) => sum + width, 0)
            if (x < origin) {
                let pos = movableMinX
                for (let i = first; i < dragged; ++i) {
                    const w = control.widths[i] ?? 0
                    if (x < pos + w / 2) return i
                    pos += w
                }
                return dragged
            }
            const right = x + dragWidth
            let pos = origin + dragWidth
            let slot = dragged
            for (let i = dragged + 1; i < count; ++i) {
                const w = control.widths[i] ?? 0
                if (right > pos + w / 2) slot = i
                pos += w
            }
            return slot
        }
        function commitReorder(from: int, to: int) {
            const fromRole = control.shown[from]?.role ?? ""
            const toRole = control.shown[to]?.role ?? ""
            if (!fromRole || !toRole || fromRole === toRole) return
            const roles = control.orderedColumns.map(column => column.role)
            const fromAt = roles.indexOf(fromRole)
            if (fromAt < 0) return
            roles.splice(fromAt, 1)
            const toAt = roles.indexOf(toRole)
            if (toAt < 0) return
            roles.splice(from < to ? toAt + 1 : toAt, 0, fromRole)
            ControlValue.set(control, "columnOrder", roles)
            control.columnOrderRequested(roles)
            control.columnsEdited()
        }
        function cancelDrag() {
            dragged = -1
            dragTarget = -1
        }

        Shortcut {
            sequence: "Escape"
            enabled: header.dragged >= 0
            onActivated: header.cancelDrag()
        }
        ScrollEdge {
            anchors.fill: parent
            view: control.bar ? null : list
            strong: true
        }
        // Covers the inset margins beside the headings so right-clicking there
        // also opens the column menu instead of the pane menu.
        MouseArea {
            anchors.fill: parent
            visible: control.customizable
            acceptedButtons: Qt.RightButton
            onPressed: mouse => headerMenu.popup(header, mouse.x, mouse.y)
        }
        Repeater {
            id: headingRepeater
            model: control.shown
            delegate: Item {
                id: heading
                required property int index
                required property TableColumn modelData
                readonly property bool sorted: modelData.sortable && control.sortRole === modelData.role
                readonly property real baseX: control.inset + control.widths.slice(0, index).reduce((sum, width) => sum + width, 0)
                readonly property real shift: header.dragged < 0 || header.dragged === index ? 0
                    : header.dragged < header.dragTarget && index > header.dragged && index <= header.dragTarget ? -header.dragWidth
                    : header.dragged > header.dragTarget && index >= header.dragTarget && index < header.dragged ? header.dragWidth : 0
                readonly property real naturalWidth: headingLabel.x + headingLabel.implicitWidth + (sorted ? 20 : 10) * control.unit
                SpringValue {
                    id: shiftSpring
                    target: heading.shift
                    response: 0.25
                    damping: 0.85
                    tolerance: 0.1
                    enabled: !GlassTheme.reduceMotion
                }
                Connections {
                    target: header
                    function onDraggedChanged() { if (header.dragged < 0) shiftSpring.jump(0) }
                }
                // Not from a Row: the lines lie over the headings beside them,
                // and dragged columns move freely while others slide aside.
                x: header.dragged === heading.index ? header.dragX : heading.baseX + shiftSpring.value
                z: header.dragged === heading.index ? 2 : 0
                width: control.widths[index] ?? 0
                height: header.height
                objectName: "TableHeading/" + modelData.role
                Accessible.role: Accessible.ColumnHeader
                Accessible.name: modelData.title
                Accessible.onPressAction: sort()
                function sort() {
                    if (modelData.sortable) control.sortRequested(modelData.role, sorted && !control.sortDescending)
                }
                RoundRect {
                    anchors.fill: parent
                    anchors.margins: 2 * control.unit
                    visible: header.dragged === heading.index
                    radius: 5 * control.unit
                    color: GlassTheme.fill
                }
                Rectangle {
                    visible: heading.index > 0 && header.dragged !== heading.index
                    x: -1
                    y: 6 * control.unit
                    width: 1
                    height: 16 * control.unit
                    color: GlassTheme.separator
                }
                Label {
                    id: headingLabel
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
                    acceptedButtons: control.customizable ? (Qt.LeftButton | Qt.RightButton) : Qt.LeftButton
                    preventStealing: true
                    property real startX: 0
                    property real startHeadingX: 0
                    property bool dragging: false
                    onPressed: mouse => {
                        if (mouse.button === Qt.RightButton) {
                            headerMenu.popup(heading, mouse.x, mouse.y)
                            return
                        }
                        startX = heading.mapToItem(header, mouse.x, 0).x
                        startHeadingX = heading.baseX
                        dragging = false
                    }
                    onPositionChanged: mouse => {
                        if (!(mouse.buttons & Qt.LeftButton) || !control.reorderable || !heading.modelData.movable) return
                        const cur = heading.mapToItem(header, mouse.x, 0).x
                        if (!dragging) {
                            if (Math.abs(cur - startX) < Application.styleHints.startDragDistance) return
                            dragging = true
                            header.dragged = heading.index
                            header.dragTarget = heading.index
                            header.dragWidth = heading.width
                        }
                        const minX = header.movableMinX
                        const maxX = Math.max(minX, header.totalEnd - heading.width)
                        header.dragX = Math.max(minX, Math.min(maxX, startHeadingX + (cur - startX)))
                        header.dragTarget = header.slotFor(header.dragX)
                    }
                    onReleased: mouse => {
                        if (mouse.button !== Qt.LeftButton) return
                        if (dragging) {
                            const from = header.dragged
                            const to = header.dragTarget
                            dragging = false
                            header.cancelDrag()
                            if (from >= 0 && to >= 0 && from !== to) header.commitReorder(from, to)
                        } else {
                            heading.sort()
                        }
                    }
                    onCanceled: {
                        if (dragging) {
                            dragging = false
                            header.cancelDrag()
                        }
                    }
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
                    property bool moved: false
                    onPressed: mouse => { grip = mouse.x; moved = false }
                    onPositionChanged: mouse => {
                        if (Math.abs(mouse.x - grip) > 0) moved = true
                        control.moveLine(heading.index - 1, mouse.x - grip)
                    }
                    onReleased: if (moved) control.columnsEdited()
                    onDoubleClicked: control.fitColumn(heading.index - 1)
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
            highlightFollowsCurrentItem: !band.active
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
            function moveFocusOnly(index: int) {
                if (count === 0) return
                index = Math.max(0, Math.min(count - 1, index))
                ControlValue.set(list, "currentIndex", index)
                list.positionViewAtIndex(index, ListView.Contain)
            }
            function choose(index: int, modifiers: int) {
                if (!control.selectedRole) ControlValue.set(list, "currentIndex", index)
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
                if (event.key === Qt.Key_Escape && band.active) {
                    band.cancel()
                    bandMouse.banding = false
                    bandMouse.dragging = true // Until it is released, nothing more is selected.
                    event.accepted = true
                    return
                }
                if (event.modifiers & Qt.AltModifier) {
                    event.accepted = false
                    return
                }
                if (event.modifiers & Qt.ControlModifier) {
                    const move = index => control.selectedRole ? moveFocusOnly(index) : select(index, Qt.NoModifier)
                    switch (event.key) {
                    case Qt.Key_Up:
                        if (!control.selectedRole && currentIndex === 0) {
                            event.accepted = false
                            return
                        }
                        move(currentIndex < 0 ? 0 : currentIndex - 1)
                        event.accepted = true
                        return
                    case Qt.Key_Down:
                        move(currentIndex < 0 ? 0 : currentIndex + 1)
                        event.accepted = true
                        return
                    case Qt.Key_Home:
                        move(0)
                        event.accepted = true
                        return
                    case Qt.Key_End:
                        move(count - 1)
                        event.accepted = true
                        return
                    case Qt.Key_Space:
                        if (control.selectedRole && currentIndex >= 0 && currentIndex < count) {
                            choose(currentIndex, Qt.ControlModifier)
                            event.accepted = true
                            return
                        }
                        break
                    }
                    event.accepted = false
                    return
                }
                event.accepted = true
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
                case Qt.Key_Enter: if (currentIndex >= 0 && currentIndex < count) control.activated(currentIndex); break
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

            // Single host MouseArea below the rows so interactive controls inside
            // cells still win clicks while drags and rubber bands survive scrolling.
            MouseArea {
                id: bandMouse
                parent: list
                z: -1
                anchors.fill: parent
                preventStealing: true
                property point pressAt
                property Item pressedItem: null
                property bool onRow: false
                property int pressModifiers: Qt.NoModifier
                property bool onItem: false
                property bool waits: false
                property bool dragging: false
                property bool banding: false
                property bool doubleActivated: false

                // -1 once it is gone, as when the model was reset. It has no parent
                // from then on, but lives until the events are through.
                function pressedIndex(): int { return pressedItem?.parent ? pressedItem.index : -1 }

                onPressed: mouse => {
                    list.forceActiveFocus(Qt.MouseFocusReason)
                    pressAt = Qt.point(mouse.x, mouse.y)
                    pressModifiers = mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)
                    dragging = false
                    banding = false
                    waits = false
                    doubleActivated = false
                    const at = list.contentItem.mapFromItem(list, mouse.x, mouse.y)
                    const idx = list.indexAt(at.x, at.y)
                    const row = idx >= 0 ? list.itemAtIndex(idx) : null
                    pressedItem = row
                    onRow = row !== null
                    if (!row) {
                        onItem = false
                    } else if (!control.bandSelectable) {
                        onItem = true
                    } else {
                        const leftEdge = control.inset + 8 * control.unit
                        const rightEdge = row.firstCellRight()
                        onItem = row.chosen || (mouse.x >= leftEdge && mouse.x <= rightEdge)
                    }
                    if (onItem && row) {
                        waits = control.selectedRole !== "" && row.chosen && !pressModifiers
                        if (!waits) list.choose(row.index, pressModifiers)
                    }
                }
                onPositionChanged: mouse => {
                    if (dragging) return
                    if (banding) {
                        band.moveTo(Qt.point(mouse.x, mouse.y))
                        control.updateBand(pressModifiers, false)
                        return
                    }
                    if (Math.hypot(mouse.x - pressAt.x, mouse.y - pressAt.y) < Application.styleHints.startDragDistance) return
                    if (onItem) {
                        if (!control.draggable || pressedIndex() < 0) return
                        dragging = true
                        control.dragStarted(pressedIndex())
                    } else if (control.bandSelectable) {
                        banding = true
                        band.start(pressAt)
                        band.moveTo(Qt.point(mouse.x, mouse.y))
                        control.updateBand(pressModifiers, true)
                    }
                }
                onReleased: {
                    if (doubleActivated) {
                        doubleActivated = false
                        return
                    }
                    if (banding) {
                        band.stop()
                        banding = false
                        return
                    }
                    if (dragging) {
                        dragging = false
                        return
                    }
                    if (waits && pressedIndex() >= 0) {
                        control.selectionRequested(pressedIndex(), Qt.NoModifier)
                    } else if (!onItem && pressedIndex() >= 0) {
                        list.choose(pressedIndex(), pressModifiers)
                    } else if (!onRow && !pressModifiers) {
                        list.choose(-1, Qt.NoModifier)
                    }
                }
                onCanceled: {
                    if (banding) {
                        band.cancel()
                        banding = false
                    }
                    dragging = false
                }
                onDoubleClicked: mouse => {
                    const at = list.contentItem.mapFromItem(list, mouse.x, mouse.y)
                    const idx = list.indexAt(at.x, at.y)
                    if (idx >= 0) {
                        doubleActivated = true
                        control.activated(idx)
                    }
                }
            }

            SelectionBand {
                id: band
                parent: list
                view: list
                vertical: true
                onUpdated: control.updateBand(bandMouse.pressModifiers, false)
                onTouches: (ranges, modifiers, start, current) => control.bandSelectionRequested(ranges, modifiers, start, current)
                onCanceled: control.bandSelectionCanceled()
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
                    if (row && control.menu) control.menu.popup(list, point.position.x, point.position.y)
                }
            }

            delegate: Item {
                id: row
                required property int index
                required property var model
                readonly property var entry: model?.modelData ?? model ?? null
                readonly property bool chosen: control.selectedRole ? entry?.[control.selectedRole] ?? false : ListView.isCurrentItem
                readonly property bool accented: control.dropIndex === index || (chosen && list.activeFocus && Window.active)
                objectName: "TableRow/" + String(entry?.[control.shown[0]?.role] ?? "")
                width: list.width
                height: control.rowHeight
                Accessible.role: Accessible.ListItem
                Accessible.name: control.shown.map(column => {
                    const text = column.textFor(entry)
                    return text === "" ? "" : column.title !== "" ? column.title + ": " + text : text
                }).filter(part => part !== "").join(", ")
                Accessible.selected: chosen
                Accessible.onPressAction: control.activated(index)
                ListView.onPooled: if (bandMouse.pressedItem === row) bandMouse.pressedItem = null

                function cellNaturalWidth(colIndex: int): real { return rowCells.cellNaturalWidth(colIndex) }
                function firstCellRight(): real { return rowCells.firstCellRight() }

                Stripe {
                    visible: row.accented || row.chosen || row.index % 2 === 1
                    color: row.accented ? GlassTheme.selection : row.chosen ? GlassTheme.inactiveSelection : GlassTheme.stripe
                }
                RoundRect {
                    x: control.inset
                    width: control.width - 2 * x
                    height: control.rowHeight
                    radius: 6 * control.unit
                    color: "transparent"
                    borderWidth: 1
                    borderColor: GlassTheme.focusRing
                    visible: row.ListView.isCurrentItem && !row.chosen && list.activeFocus && Window.active && control.selectedRole !== ""
                }
                Cells {
                    id: rowCells
                    row: row.index
                    entry: row.entry
                    accented: row.accented
                }
            }
        }
    }
}
