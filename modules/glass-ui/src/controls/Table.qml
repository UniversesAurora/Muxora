// SPDX-License-Identifier: MIT
import QtQuick
import QtQml.Models
import QtQuick.Templates as T
import GlassUi

// Rows of several columns under a header, as the inset list view of Finder.
// Column widths belong to the user: narrowing the table scrolls horizontally
// with the header moving alongside the rows; widening past the total gives
// extra space to the first column. The first column stays first and visible.
//
// One row is selected, `currentIndex`. Where several can be, the model keeps
// which: `selectedRole` names the role that tells it, and `currentIndex` too is
// left to whoever follows selectionRequested().
FocusScope {
    id: control
    property list<TableColumn> columns
    // Roles in display order; the first and any non-movable columns always stay
    // first and unlisted columns follow in declaration order.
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
    property bool customizable: true
    // Whether movable column headers can be dragged to reorder.
    property bool reorderable: true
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
    // Emitted after any user edit to column visibility, order or width.
    signal columnsEdited()

    function showRow(index: int) { if (!band.active) list.positionViewAtIndex(index, ListView.Contain) }
    function showBeginning() { list.positionViewAtBeginning() }
    function showColumn(index: int) {
        const col = shown[index]
        if (!col) return
        const left = col.displayX
        const right = left + col.displayWidth
        const maxX = Math.max(0, contentWidth - list.width)
        if (left < list.contentX) list.contentX = Math.max(0, left)
        else if (right + 2 * inset > list.contentX + list.width)
            list.contentX = Math.min(maxX, right + 2 * inset - list.width)
    }
    // The row at a point of the table, or -1.
    function rowAt(x: real, y: real): int {
        const at = mapToItem(list.contentItem, x, y)
        return y < header.height ? -1 : list.indexAt(at.x, at.y)
    }
    // Row geometry in table coordinates, for overlays such as inline rename.
    function rowRect(index: int): rect {
        if (index < 0) return Qt.rect(0, 0, 0, 0)
        return Qt.rect(inset - list.contentX, header.height + index * rowHeight - list.contentY, rowWidth, rowHeight)
    }
    function columnState(): var {
        return orderedColumns.map(col => ({
            role: col.role,
            shown: canHide(col) ? col.wanted : true,
            width: Math.round(col.width)
        }))
    }
    function restoreColumns(saved: var) {
        if (!saved || saved.length === 0) return
        const order = []
        const byRole = new Map()
        for (const col of columns) byRole.set(col.role, col)
        for (const entry of saved) {
            if (!entry || typeof entry !== "object") continue
            const role = typeof entry.role === "string" ? entry.role : ""
            if (!role) continue
            order.push(role)
            const col = byRole.get(role)
            if (!col) continue
            if (canHide(col) && entry.shown !== undefined) ControlValue.set(col, "wanted", Boolean(entry.shown))
            if (entry.width !== undefined && Number.isFinite(entry.width) && entry.width >= col.minimumWidth && entry.width <= 4000)
                col.width = entry.width
        }
        ControlValue.set(control, "columnOrder", order)
    }

    readonly property real unit: GlassTheme.unit
    readonly property real inset: 10 * unit
    readonly property real headerHeight: header.height
    readonly property alias contentX: list.contentX
    readonly property alias contentY: list.contentY
    property real rowHeight: 24 * unit
    readonly property TableColumn firstColumn: columns.length > 0 ? columns[0] : null
    function canHide(column: TableColumn): bool { return column !== null && column !== firstColumn && column.hidable }
    function canMove(column: TableColumn): bool { return column !== null && column !== firstColumn && column.movable }

    readonly property var orderedColumns: {
        const all = Array.from(columns)
        const fixed = all.filter(column => !canMove(column))
        const movable = all.filter(column => canMove(column))
        if (!columnOrder || columnOrder.length === 0) return fixed.concat(movable)
        const byRole = new Map()
        for (const column of all) byRole.set(column.role, column)
        const result = fixed.slice()
        const seen = new Set(fixed.map(column => column.role))
        for (const role of columnOrder) {
            const col = byRole.get(role)
            if (col && !seen.has(role)) {
                result.push(col)
                seen.add(role)
            }
        }
        for (const column of all) {
            if (!seen.has(column.role)) result.push(column)
        }
        return result
    }
    readonly property var shown: orderedColumns.filter(column => column.available && (!canHide(column) || column.wanted) && column.shown)

    // Pure geometry pass; applyLayout() writes displayX/displayWidth only to
    // columns that changed so unaffected columns evaluate zero row bindings.
    readonly property var columnBoxes: {
        const cols = shown
        const indexByCol = new Map()
        for (let i = 0; i < columns.length; ++i) indexByCol.set(columns[i], i)
        const u = unit
        const avail = Math.max(0, width - 2 * inset)
        let baseSum = 0
        for (let i = 0; i < cols.length; ++i)
            baseSum += Math.max(cols[i].minimumWidth, cols[i].width) * u
        const extra = cols.length > 0 && baseSum < avail ? avail - baseSum : 0
        const boxes = []
        let pos = 0
        for (let i = 0; i < cols.length; ++i) {
            const col = cols[i]
            const w = Math.max(col.minimumWidth, col.width) * u + (i === 0 ? extra : 0)
            boxes.push({col: col, colId: indexByCol.get(col) ?? -1, x: pos, w: w})
            pos += w
        }
        return {total: cols.length > 0 ? Math.max(avail, pos) : avail, overflows: baseSum > avail + 0.5, boxes: boxes}
    }
    readonly property real contentWidth: columnBoxes.overflows ? Math.ceil(columnBoxes.total + 2 * inset) : width
    readonly property real rowWidth: Math.max(0, contentWidth - 2 * inset)

    // Indices of columns currently intersecting the horizontal viewport; row
    // delegates instantiate cells only for entries in visibleColumnModel.
    ListModel { id: visibleColumnModel }
    property int firstVisibleColumn: 0
    property int lastVisibleColumn: -1

    function syncVisibleColumns() {
        const boxes = columnBoxes.boxes
        const w = list.width
        if (boxes.length === 0 || w <= 0) {
            if (visibleColumnModel.count > 0) visibleColumnModel.clear()
            firstVisibleColumn = 0
            lastVisibleColumn = -1
            return
        }
        const viewLeft = list.contentX - inset
        const viewRight = list.contentX + w - inset
        // Binary search for the first column whose right edge passes viewLeft.
        let lo = 0, hi = boxes.length
        while (lo < hi) {
            const mid = (lo + hi) >> 1
            if (boxes[mid].x + boxes[mid].w <= viewLeft) lo = mid + 1
            else hi = mid
        }
        let first = lo
        let last = first - 1
        for (let i = first; i < boxes.length && boxes[i].x < viewRight; ++i) last = i
        if (first > last) { first = 0; last = -1 }
        firstVisibleColumn = first
        lastVisibleColumn = last
        const wantedCount = last >= first ? last - first + 1 : 0
        if (visibleColumnModel.count === wantedCount) {
            let same = true
            for (let i = 0; i < wantedCount; ++i) {
                if (visibleColumnModel.get(i).colId !== boxes[first + i].colId) { same = false; break }
            }
            if (same) return
        }
        const wantedSet = new Set()
        for (let i = first; i <= last; ++i) wantedSet.add(boxes[i].colId)
        for (let i = visibleColumnModel.count - 1; i >= 0; --i) {
            if (!wantedSet.has(visibleColumnModel.get(i).colId))
                visibleColumnModel.remove(i, 1)
        }
        for (let i = 0; i < wantedCount; ++i) {
            const id = boxes[first + i].colId
            if (i < visibleColumnModel.count && visibleColumnModel.get(i).colId === id)
                continue
            let existing = -1
            for (let j = i + 1; j < visibleColumnModel.count; ++j) {
                if (visibleColumnModel.get(j).colId === id) { existing = j; break }
            }
            if (existing >= 0) visibleColumnModel.move(existing, i, 1)
            else visibleColumnModel.insert(i, {colId: id})
        }
    }
    function applyLayout() {
        for (const box of columnBoxes.boxes) {
            box.col.displayX = box.x
            box.col.displayWidth = box.w
        }
        const maxX = Math.max(0, contentWidth - list.width)
        if (list.contentX > maxX) list.contentX = maxX
        else if (list.contentX < 0) list.contentX = 0
        syncVisibleColumns()
    }
    onColumnBoxesChanged: applyLayout()
    Component.onCompleted: applyLayout()

    function resizeColumn(colIndex: int, startWidth: real, startCol0Displayed: real, startCol0Stored: real, dxUnits: real) {
        const col = shown[colIndex]
        if (!col) return
        const first = shown[0]
        if (colIndex === 0) {
            col.width = dxUnits > 0
                ? Math.max(col.minimumWidth, startCol0Displayed + dxUnits)
                : Math.max(col.minimumWidth, Math.min(startCol0Stored, startCol0Displayed + dxUnits))
        } else {
            // Preserve column 0's displayed width while widening a later column so
            // the dragged divider stays under the pointer and later columns shift
            // into horizontal scroll rather than shrinking column 0 behind it.
            if (first && startCol0Displayed > startCol0Stored + 0.5)
                first.width = dxUnits > 0 ? startCol0Displayed : startCol0Stored
            col.width = Math.max(col.minimumWidth, startWidth + dxUnits)
        }
    }
    TextMetrics {
        id: measureMetrics
        font: GlassTheme.fontOf(GlassTheme.Regular)
    }
    function measureColumn(colIndex: int): real {
        const column = shown[colIndex]
        if (!column) return 0
        const heading = headingRepeater.itemAt(colIndex)
        let needed = heading ? heading.naturalWidth : 0
        const top = list.contentY
        const bottom = top + list.height
        const materialized = colIndex >= firstVisibleColumn && colIndex <= lastVisibleColumn
        const cellPad = ((colIndex === 0 ? 8 : 11) + 6 + (colIndex === 0 && column.cell !== null ? 22 : 0)) * unit
        for (const child of list.contentItem.children) {
            if (!child || !child.visible || typeof child.cellNaturalWidth !== "function") continue
            if (child.y + child.height < top || child.y > bottom) continue
            if (materialized) {
                needed = Math.max(needed, child.cellNaturalWidth(colIndex))
            } else if (child.entry !== null && child.entry !== undefined) {
                measureMetrics.text = column.textFor(child.entry)
                needed = Math.max(needed, cellPad + measureMetrics.advanceWidth)
            }
        }
        return Math.max(column.minimumWidth, Math.ceil(needed / unit))
    }
    function fitColumn(colIndex: int) {
        if (colIndex < 0 || colIndex >= shown.length) return
        shown[colIndex].width = measureColumn(colIndex)
        columnsEdited()
    }
    function fitAllColumns() {
        const widths = []
        for (let i = 0; i < shown.length; ++i)
            widths.push(measureColumn(i))
        for (let i = 0; i < shown.length; ++i)
            shown[i].width = widths[i]
        columnsEdited()
    }
    function updateBand(modifiers: int, start: bool) {
        const beside = band.bandRight <= inset || band.bandLeft >= contentWidth - inset
        const first = Math.max(0, Math.floor(band.bandTop / rowHeight))
        const last = Math.min(list.count, Math.ceil(band.bandBottom / rowHeight)) - 1
        if (beside || first > last) band.tell([], modifiers, start, -1)
        else band.tell([first, last], modifiers, start, band.current.y < band.origin.y ? first : last)
    }

    implicitWidth: 400 * unit
    implicitHeight: 200 * unit

    // Plain Item (not Row) so resizing one column never triggers per-row layout
    // passes; only columns whose displayX or displayWidth changed update.
    component Cells: Item {
        id: cells
        required property int row
        required property var entry
        required property bool accented
        x: control.inset
        width: control.rowWidth
        height: parent.height
        function cellNaturalWidth(colIndex: int): real {
            const col = control.shown[colIndex]
            if (!col) return 0
            for (let i = 0; i < cellRepeater.count; ++i) {
                const place = cellRepeater.itemAt(i)
                if (place && place.column === col) return place.naturalWidth
            }
            return 0
        }
        function firstCellRight(): real {
            const first = control.shown[0]
            if (!first) return control.inset
            for (let i = 0; i < cellRepeater.count; ++i) {
                const place = cellRepeater.itemAt(i)
                if (place && place.column === first) return control.inset + place.contentRight
            }
            return control.inset
        }
        Repeater {
            id: cellRepeater
            model: visibleColumnModel
            delegate: Item {
                id: place
                required property int colId
                readonly property TableColumn column: control.columns[colId] ?? null
                readonly property bool isFirst: column === control.shown[0]
                readonly property real naturalWidth: loader.item ? loader.x + (loader.item as TableCell).naturalWidth + 6 * control.unit : 0
                readonly property real contentRight: loader.item ? loader.x + Math.min(loader.width, (loader.item as TableCell).contentWidth) : 0
                objectName: "TableCell/" + (column?.role ?? "")
                x: column ? column.displayX : 0
                width: column ? column.displayWidth : 0
                height: cells.height
                Loader {
                    id: loader
                    x: (place.isFirst ? 8 : 11) * control.unit
                    width: Math.max(0, place.width - x - 6 * control.unit)
                    height: parent.height
                    sourceComponent: place.column ? (place.column.cell ?? plain) : null
                    onLoaded: {
                        const cell = item as TableCell
                        cell.column = Qt.binding(() => place.column)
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
        property int columnIndex: -1
        Instantiator {
            id: columnMenuItems
            model: control.customizable ? control.orderedColumns.filter(column => column.available && column.shown && column.title !== "") : []
            delegate: MenuItem {
                required property TableColumn modelData
                objectName: "TableColumnItem/" + modelData.role
                text: modelData.title
                checkable: true
                checked: !control.canHide(modelData) || modelData.wanted
                enabled: control.canHide(modelData)
                onTriggered: {
                    const next = !modelData.wanted
                    ControlValue.set(modelData, "wanted", next)
                    control.columnsEdited()
                }
            }
            onObjectAdded: (index, object) => headerMenu.insertItem(index, object as T.MenuItem)
            onObjectRemoved: (index, object) => headerMenu.removeItem(object as T.MenuItem)
        }
        MenuSeparator {
            visible: columnMenuItems.count > 0
            height: visible ? implicitHeight : 0
        }
        MenuItem {
            objectName: "TableAutoFitColumn"
            text: qsTr("Auto-fit this column")
            enabled: headerMenu.columnIndex >= 0
            onTriggered: control.fitColumn(headerMenu.columnIndex)
        }
        MenuItem {
            objectName: "TableAutoFitAll"
            text: qsTr("Auto-fit all columns")
            onTriggered: control.fitAllColumns()
        }
    }

    component DividerArea: MouseArea {
        id: area
        required property int targetIndex
        width: 8 * control.unit
        height: parent.height
        z: 1
        cursorShape: Qt.SplitHCursor
        preventStealing: true
        property real pressX: 0
        property real startWidth: 0
        property real startCol0Displayed: 0
        property real startCol0Stored: 0
        property bool moved: false
        onPressed: mouse => {
            const col = control.shown[targetIndex]
            const first = control.shown[0]
            pressX = area.mapToItem(header, mouse.x, 0).x
            startWidth = col ? Math.max(col.minimumWidth, col.width) : 0
            startCol0Displayed = first ? first.displayWidth / control.unit : 0
            startCol0Stored = first ? Math.max(first.minimumWidth, first.width) : 0
            header.resizeStartWidth = col ? col.width : 0
            header.resizeStartCol0Width = first ? first.width : 0
            header.resizeCanceled = false
            header.resizing = targetIndex
            moved = false
        }
        onPositionChanged: mouse => {
            if (header.resizeCanceled || header.resizing !== targetIndex || !(mouse.buttons & Qt.LeftButton)) return
            const curX = area.mapToItem(header, mouse.x, 0).x
            const dx = curX - pressX
            if (!moved && Math.abs(dx) < 1) return
            moved = true
            control.resizeColumn(targetIndex, startWidth, startCol0Displayed, startCol0Stored, dx / control.unit)
        }
        onReleased: {
            if (header.resizeCanceled) {
                moved = false
                header.resizeCanceled = false
                return
            }
            header.resizing = -1
            if (moved) {
                moved = false
                control.columnsEdited()
            }
        }
        onCanceled: {
            moved = false
            header.cancelResize(false)
        }
        onDoubleClicked: {
            moved = false
            header.resizing = -1
            header.resizeCanceled = false
            control.fitColumn(targetIndex)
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
        property real dragPointerX: 0
        property real dragGrabOffset: 0
        property bool dragCanceled: false
        property int resizing: -1
        property real resizeStartWidth: 0
        property real resizeStartCol0Width: 0
        property bool resizeCanceled: false
        readonly property int firstMovable: {
            for (let i = 0; i < control.shown.length; ++i) {
                if (control.canMove(control.shown[i])) return i
            }
            return control.shown.length
        }
        readonly property real movableMinX: control.inset + (firstMovable < control.shown.length ? control.shown[firstMovable].displayX : control.columnBoxes.total)
        readonly property real totalEnd: control.inset + control.columnBoxes.total

        function slotFor(x: real): int {
            const first = firstMovable
            const count = control.shown.length
            if (dragged < first || count <= first) return dragged
            const origin = control.inset + control.shown[dragged].displayX
            if (x < origin) {
                let pos = movableMinX
                for (let i = first; i < dragged; ++i) {
                    const w = control.shown[i].displayWidth
                    if (x < pos + w / 2) return i
                    pos += w
                }
                return dragged
            }
            const right = x + dragWidth
            let pos = origin + dragWidth
            let slot = dragged
            for (let i = dragged + 1; i < count; ++i) {
                const w = control.shown[i].displayWidth
                if (right > pos + w / 2) slot = i
                pos += w
            }
            return slot
        }
        function updateDragPosition(headerX: real) {
            dragPointerX = headerX
            const minX = movableMinX
            const maxX = Math.max(minX, totalEnd - dragWidth)
            dragX = Math.max(minX, Math.min(maxX, headerX + list.contentX - dragGrabOffset))
            dragTarget = slotFor(dragX)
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
            control.columnsEdited()
        }
        function cancelDrag(byEscape: bool) {
            dragged = -1
            dragTarget = -1
            if (byEscape) dragCanceled = true
        }
        function cancelResize(byEscape: bool) {
            if (resizing < 0) return
            const col = control.shown[resizing]
            const first = control.shown[0]
            if (col) col.width = resizeStartWidth
            if (resizing > 0 && first) first.width = resizeStartCol0Width
            resizing = -1
            if (byEscape) resizeCanceled = true
        }

        Timer {
            interval: 16
            repeat: true
            running: header.dragged >= 0
            onTriggered: {
                const edge = 24 * control.unit
                let delta = 0
                if (header.dragPointerX < edge)
                    delta = -Math.min(28 * control.unit, Math.max(4 * control.unit, (edge - header.dragPointerX) * 0.4))
                else if (header.dragPointerX > header.width - edge)
                    delta = Math.min(28 * control.unit, Math.max(4 * control.unit, (header.dragPointerX - (header.width - edge)) * 0.4))
                if (delta === 0) return
                const maxX = Math.max(0, control.contentWidth - list.width)
                const next = Math.max(0, Math.min(maxX, list.contentX + delta))
                if (next === list.contentX) return
                list.contentX = next
                header.updateDragPosition(header.dragPointerX)
            }
        }
        Shortcut {
            sequence: "Escape"
            enabled: header.dragged >= 0 || header.resizing >= 0
            onActivated: {
                if (header.dragged >= 0) header.cancelDrag(true)
                else if (header.resizing >= 0) header.cancelResize(true)
            }
        }
        ScrollEdge {
            anchors.fill: parent
            view: control.bar ? null : list
            strong: true
        }
        // Right-clicking the inset margins beside the headings opens the column
        // menu instead of the pane menu.
        ContextMenu.enabled: control.customizable
        ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) => {
            headerMenu.columnIndex = -1
            ContextMenu.open(headerMenu, header, globalPos, anchorRect, byKeyboard)
        }
        Item {
            id: headerClip
            anchors.fill: parent
            clip: true
            Item {
                id: headerContent
                x: -list.contentX
                width: control.contentWidth
                height: parent.height
                Repeater {
                    id: headingRepeater
                    model: control.shown
                    delegate: Item {
                        id: heading
                        required property int index
                        required property TableColumn modelData
                        readonly property bool sorted: modelData.sortable && control.sortRole === modelData.role
                        readonly property real baseX: control.inset + modelData.displayX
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
                        width: modelData.displayWidth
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
                            width: Math.max(0, chevron.x - 4 * control.unit - x)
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
                        ContextMenu.enabled: control.customizable
                        ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) => {
                            headerMenu.columnIndex = heading.index
                            ContextMenu.open(headerMenu, heading, globalPos, anchorRect, byKeyboard)
                        }
                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton
                            preventStealing: true
                            property real startX: 0
                            property real startHeadingX: 0
                            property bool dragging: false
                            onPressed: mouse => {
                                header.dragCanceled = false
                                startX = heading.mapToItem(headerContent, mouse.x, 0).x
                                startHeadingX = heading.baseX
                                dragging = false
                            }
                            onPositionChanged: mouse => {
                                if (header.dragCanceled || !(mouse.buttons & Qt.LeftButton) || !control.reorderable || !control.canMove(heading.modelData)) return
                                const cur = heading.mapToItem(headerContent, mouse.x, 0).x
                                const headerX = heading.mapToItem(header, mouse.x, 0).x
                                if (!dragging) {
                                    if (Math.abs(cur - startX) < Application.styleHints.startDragDistance) return
                                    dragging = true
                                    header.dragged = heading.index
                                    header.dragTarget = heading.index
                                    header.dragWidth = heading.width
                                    header.dragGrabOffset = startX - startHeadingX
                                }
                                header.updateDragPosition(headerX)
                            }
                            onReleased: mouse => {
                                if (mouse.button !== Qt.LeftButton) return
                                if (header.dragCanceled) {
                                    dragging = false
                                    header.dragCanceled = false
                                    return
                                }
                                if (dragging) {
                                    const from = header.dragged
                                    const to = header.dragTarget
                                    dragging = false
                                    header.cancelDrag(false)
                                    if (from >= 0 && to >= 0 && from !== to) header.commitReorder(from, to)
                                } else {
                                    heading.sort()
                                }
                            }
                            onCanceled: {
                                if (dragging) {
                                    dragging = false
                                    header.cancelDrag(false)
                                }
                            }
                        }
                        DividerArea {
                            objectName: "TableLine/" + heading.modelData.role
                            visible: heading.index > 0 && header.dragged < 0
                            x: -4 * control.unit
                            targetIndex: heading.index - 1
                        }
                        DividerArea {
                            objectName: "TableLineEnd/" + heading.modelData.role
                            visible: heading.index === control.shown.length - 1 && header.dragged < 0
                            x: heading.width - 4 * control.unit
                            targetIndex: heading.index
                        }
                    }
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
        width: control.rowWidth
        height: control.rowHeight
        radius: 6 * control.unit
        color: GlassTheme.stripe
    }
    Item {
        y: -(control.bar?.height ?? 0)
        width: parent.width
        height: parent.height - y
        clip: list.contentHeight + list.topMargin + list.bottomMargin > list.height || list.contentWidth > list.width
        // The stripes go on where the rows end.
        Item {
            anchors.fill: list
            clip: true
            Repeater {
                model: Math.max(0, Math.ceil((list.height - list.topMargin) / control.rowHeight) - list.count)
                delegate: Stripe {
                    required property int index
                    x: control.inset - list.contentX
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
            contentWidth: control.contentWidth
            flickableDirection: Flickable.AutoFlickIfNeeded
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
            T.ScrollBar.horizontal: ScrollBar {}
            Accessible.role: Accessible.Table

            onContentXChanged: control.syncVisibleColumns()
            onWidthChanged: control.syncVisibleColumns()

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
            property real keptX: 0
            property real keptY: 0
            function cancelActiveBand() {
                if (!band.active) return
                band.cancel()
                bandMouse.banding = false
                bandMouse.dragging = true // Ignore moves until release.
            }
            onModelChanged: cancelActiveBand()
            Connections {
                target: list.model && typeof list.model.rowCount === "function" ? list.model : null
                function onModelAboutToBeReset() {
                    if (control.keepsPlace) {
                        list.keptX = list.contentX
                        list.keptY = list.contentY
                    }
                }
                function onModelReset() {
                    list.cancelActiveBand()
                    if (!control.keepsPlace) return
                    list.forceLayout()
                    list.contentX = list.keptX
                    list.contentY = list.keptY
                    list.returnToBounds()
                }
            }
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Escape && (header.dragged >= 0 || header.resizing >= 0)) {
                    if (header.dragged >= 0) header.cancelDrag(true)
                    else header.cancelResize(true)
                    event.accepted = true
                    return
                }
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
                if (currentIndex < 0 || currentIndex >= count) return
                positionViewAtIndex(currentIndex, ListView.Contain)
                forceLayout()
                if (currentItem) ContextMenu.openAtItem(control.menu, currentItem)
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
                        onItem = row.chosen || (at.x >= leftEdge && at.x <= rightEdge)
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
                    if (mouse.button !== Qt.LeftButton) return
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
                horizontal: true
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
                }
            }
            ContextMenu.enabled: control.menu !== null
            ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) => {
                if (byKeyboard) {
                    openMenu()
                    return
                }
                const local = list.mapFromGlobal(globalPos)
                const at = list.contentItem.mapFromItem(list, local)
                // Choosing it may have been refused, as with a draft in the way.
                if (list.itemAtIndex(list.indexAt(at.x, at.y))?.chosen) ContextMenu.open(control.menu, list, globalPos, anchorRect, false)
            }

            delegate: Item {
                id: row
                required property int index
                required property var model
                readonly property var entry: model?.modelData ?? model ?? null
                readonly property bool chosen: control.selectedRole ? entry?.[control.selectedRole] ?? false : ListView.isCurrentItem
                readonly property bool accented: control.dropIndex === index || (chosen && list.activeFocus && Window.active)
                objectName: "TableRow/" + String(entry?.[control.shown[0]?.role] ?? "")
                width: control.contentWidth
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
                    width: control.rowWidth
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
