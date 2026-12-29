// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Items arranged in rows or columns, as the icon and list views of Finder.
// Shares the same model, selection, drag, drop, typing and bar contract as Table.
FocusScope {
    id: control
    property alias model: grid.model
    property alias currentIndex: grid.currentIndex
    readonly property alias count: grid.count
    readonly property var currentEntry: grid.currentItem?.entry ?? null
    property string selectedRole
    property string nameRole: "name"
    property T.Menu menu: null
    property bool draggable: false
    property Toolbar bar: null
    property int dropIndex: -1
    property bool keepsPlace: false
    property bool findsTyped: false
    property bool bandSelectable: selectedRole !== ""

    // GridView.FlowLeftToRight (vertical scrolling) or GridView.FlowTopToBottom (horizontal scrolling).
    property int flow: GridView.FlowLeftToRight
    property real preferredCellWidth: 108 * unit
    property real cellHeight: 118 * unit
    // For FlowLeftToRight: evenly divides available width across columns.
    property bool fillsWidth: true
    // What a rubber band does not touch at the edges of a cell.
    property real contentInsetX: 0
    property real contentInsetY: 0
    // What each cell draws: an ItemGridCell.
    property Component delegate: null

    signal activated(index: int)
    signal selectionRequested(index: int, modifiers: int)
    // What a rubber band touches: the first and the last index of each part, in
    // order. `start` is true on the first update so the model can snapshot its
    // selection before applying Shift/Ctrl; `current` is the item at the dragged end, or -1.
    signal bandSelectionRequested(ranges: list<int>, modifiers: int, start: bool, current: int)
    signal bandSelectionCanceled()
    signal dragStarted(index: int)
    signal typed(text: string)

    readonly property real unit: GlassTheme.unit
    readonly property real inset: 10 * unit
    readonly property bool isVertical: flow === GridView.FlowLeftToRight
    readonly property alias contentX: grid.contentX
    readonly property alias contentY: grid.contentY
    // Of the cells in a line, which are beside each other or below each other.
    readonly property int perLine: Math.max(1, isVertical
        ? Math.floor((width - 2 * inset) / Math.max(1, preferredCellWidth))
        : Math.floor((height - grid.topMargin - grid.bottomMargin) / Math.max(1, cellHeight)))
    readonly property int lines: Math.max(1, Math.ceil(grid.count / perLine))
    readonly property int columns: isVertical ? perLine : lines
    readonly property int rows: isVertical ? lines : perLine
    readonly property real effectiveCellWidth: isVertical && fillsWidth
        ? Math.max(1, Math.floor(Math.max(1, width - 2 * inset) / columns))
        : Math.max(1, Math.round(preferredCellWidth))

    function showItem(index: int) { if (!band.active) grid.positionViewAtIndex(index, GridView.Contain) }
    function showRow(index: int) { showItem(index) }
    function showBeginning() { grid.positionViewAtBeginning() }
    // The item whose content lies at a point of this control, or -1.
    function itemAt(x: real, y: real): int {
        const at = mapToItem(grid.contentItem, x, y)
        const index = grid.indexAt(at.x, at.y)
        if (index < 0) return -1
        const tile = grid.itemAtIndex(index)
        if (!tile) return index
        const local = mapToItem(tile, x, y)
        return tile.hitsContent(local.x, local.y) ? index : -1
    }
    // Cell geometry in control coordinates, for overlays such as inline rename.
    function cellRect(index: int): rect {
        if (index < 0) return Qt.rect(0, 0, 0, 0)
        const col = isVertical ? index % columns : Math.floor(index / rows)
        const row = isVertical ? Math.floor(index / columns) : index % rows
        return Qt.rect(col * grid.cellWidth - grid.contentX, row * grid.cellHeight - grid.contentY,
                       grid.cellWidth, grid.cellHeight)
    }

    // By the place of the cells alone, so it is the same for those that have
    // been scrolled out of sight.
    function updateBand(modifiers: int, start: bool) {
        const range = (from, to, size, inset, count) =>
            [Math.max(0, Math.floor((from + inset) / size)), Math.min(count, Math.ceil((to - inset) / size)) - 1]
        const across = range(band.bandLeft, band.bandRight, grid.cellWidth, contentInsetX, columns)
        const down = range(band.bandTop, band.bandBottom, grid.cellHeight, contentInsetY, rows)
        const [first, last] = isVertical ? down : across
        const [from, to] = isVertical ? across : down
        const ranges = []
        for (let line = first; from <= to && line <= last && line * perLine + from < grid.count; ++line)
            ranges.push(line * perLine + from, Math.min(grid.count - 1, line * perLine + to))
        let lead = -1
        if (ranges.length > 0) {
            const atEndLine = isVertical ? band.current.y >= band.origin.y : band.current.x >= band.origin.x
            const atEndInLine = isVertical ? band.current.x >= band.origin.x : band.current.y >= band.origin.y
            const lineAt = atEndLine ? ranges.length - 2 : 0
            lead = ranges[atEndInLine ? lineAt + 1 : lineAt]
        }
        band.tell(ranges, modifiers, start, lead)
    }

    implicitWidth: 400 * unit
    implicitHeight: 200 * unit

    Component {
        id: fallbackCell
        ItemGridCell {
            Label {
                anchors.fill: parent
                anchors.margins: 4 * control.unit
                text: String(parent.entry?.[control.nameRole] ?? "")
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideMiddle
                color: parent.accented ? GlassTheme.accentLabel : GlassTheme.label
            }
        }
    }

    Binding { target: control.bar; when: control.visible; property: "view"; value: grid; restoreMode: Binding.RestoreNone }
    Binding { target: control.bar; when: control.visible; property: "headerHeight"; value: 0; restoreMode: Binding.RestoreNone }

    Item {
        y: -(control.bar?.height ?? 0)
        width: parent.width
        height: parent.height - y
        clip: control.isVertical
            ? grid.contentHeight + grid.topMargin + grid.bottomMargin > grid.height
            : grid.contentWidth + grid.leftMargin + grid.rightMargin > grid.width

        GridView {
            id: grid
            objectName: "ItemGridView"
            y: parent.height - height
            width: parent.width
            height: control.height
            flow: control.flow
            cellWidth: control.effectiveCellWidth
            cellHeight: control.cellHeight
            displayMarginBeginning: control.isVertical ? Math.ceil(y) : 0
            topMargin: (control.isVertical ? 8 : 5) * control.unit
            bottomMargin: (control.isVertical ? 8 : 5) * control.unit
            leftMargin: control.inset
            rightMargin: control.inset
            focus: true
            activeFocusOnTab: true
            currentIndex: -1
            highlightFollowsCurrentItem: !band.active
            keyNavigationEnabled: false
            reuseItems: true
            highlightMoveDuration: 0
            boundsBehavior: Flickable.StopAtBounds
            acceptedButtons: Qt.NoButton
            T.ScrollBar.vertical: ScrollBar { policy: control.isVertical ? T.ScrollBar.AsNeeded : T.ScrollBar.AlwaysOff }
            T.ScrollBar.horizontal: ScrollBar {
                policy: control.isVertical ? T.ScrollBar.AlwaysOff : T.ScrollBar.AsNeeded
                takesVertical: !control.isVertical
            }
            Accessible.role: Accessible.List

            readonly property int pageStep: control.isVertical
                ? Math.max(1, Math.floor(height / Math.max(1, cellHeight))) * control.perLine
                : Math.max(1, Math.floor(width / Math.max(1, cellWidth))) * control.perLine

            function choose(index: int, modifiers: int) {
                if (!control.selectedRole) ControlValue.set(grid, "currentIndex", index)
                control.selectionRequested(index, modifiers)
            }
            function moveFocusOnly(index: int) {
                if (count === 0) return
                index = Math.max(0, Math.min(count - 1, index))
                ControlValue.set(grid, "currentIndex", index)
                grid.positionViewAtIndex(index, GridView.Contain)
            }
            function targetFor(key: int): int {
                if (count === 0) return -1
                if (currentIndex < 0) return key === Qt.Key_End ? count - 1 : 0
                const per = control.perLine
                const line = Math.floor(currentIndex / per)
                switch (key) {
                case Qt.Key_Home: return 0
                case Qt.Key_End: return count - 1
                case Qt.Key_PageUp: return Math.max(0, currentIndex - pageStep)
                case Qt.Key_PageDown: return Math.min(count - 1, currentIndex + pageStep)
                case control.isVertical ? Qt.Key_Left : Qt.Key_Up: return Math.max(0, currentIndex - 1)
                case control.isVertical ? Qt.Key_Right : Qt.Key_Down: return Math.min(count - 1, currentIndex + 1)
                case control.isVertical ? Qt.Key_Up : Qt.Key_Left: return line > 0 ? currentIndex - per : currentIndex
                case control.isVertical ? Qt.Key_Down : Qt.Key_Right:
                    return line < Math.floor((count - 1) / per) ? Math.min(count - 1, currentIndex + per) : currentIndex
                }
                return -1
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
                mouseArea.banding = false
                mouseArea.dragging = true // Ignore moves until release.
            }
            onModelChanged: cancelActiveBand()
            Connections {
                target: grid.model && typeof grid.model.rowCount === "function" ? grid.model : null
                function onModelAboutToBeReset() {
                    if (control.keepsPlace) {
                        grid.keptX = grid.contentX
                        grid.keptY = grid.contentY
                    }
                }
                function onModelReset() {
                    grid.cancelActiveBand()
                    if (!control.keepsPlace) return
                    grid.forceLayout()
                    if (control.isVertical) grid.contentY = grid.keptY
                    else grid.contentX = grid.keptX
                    grid.returnToBounds()
                }
            }

            Keys.onPressed: event => {
                if (event.key === Qt.Key_Escape && band.active) {
                    band.cancel()
                    mouseArea.banding = false
                    mouseArea.dragging = true // Until it is released, nothing more is selected.
                    event.accepted = true
                    return
                }
                if (event.modifiers & Qt.AltModifier) {
                    event.accepted = false
                    return
                }
                if (event.modifiers & Qt.ControlModifier) {
                    switch (event.key) {
                    case Qt.Key_Left:
                    case Qt.Key_Right:
                    case Qt.Key_Up:
                    case Qt.Key_Down:
                    case Qt.Key_Home:
                    case Qt.Key_End: {
                        const target = targetFor(event.key)
                        if (target >= 0) {
                            if (control.selectedRole) moveFocusOnly(target)
                            else {
                                choose(target, Qt.NoModifier)
                                grid.positionViewAtIndex(target, GridView.Contain)
                            }
                        }
                        event.accepted = true
                        return
                    }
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
                case Qt.Key_Left:
                case Qt.Key_Right:
                case Qt.Key_Up:
                case Qt.Key_Down:
                case Qt.Key_Home:
                case Qt.Key_End:
                case Qt.Key_PageUp:
                case Qt.Key_PageDown: {
                    const target = targetFor(event.key)
                    if (target >= 0) {
                        choose(target, event.modifiers & Qt.ShiftModifier)
                        grid.positionViewAtIndex(target, GridView.Contain)
                    }
                    break
                }
                case Qt.Key_Return:
                case Qt.Key_Enter:
                    if (currentIndex >= 0 && currentIndex < count) control.activated(currentIndex)
                    break
                case Qt.Key_Menu:
                    if (control.menu) openMenu()
                    else event.accepted = false
                    break
                case Qt.Key_F10:
                    if (control.menu && event.modifiers === Qt.ShiftModifier) openMenu()
                    else event.accepted = false
                    break
                default:
                    event.accepted = control.findsTyped && (event.text > " " || (event.text === " " && pause.running))
                    if (!event.accepted) return
                    search = pause.running ? search + event.text : event.text
                    pause.restart()
                    control.typed(search)
                }
            }
            function openMenu() {
                if (currentIndex < 0 || currentIndex >= count) return
                positionViewAtIndex(currentIndex, GridView.Contain)
                forceLayout()
                if (currentItem) ContextMenu.openAtItem(control.menu, currentItem)
            }

            MouseArea {
                id: mouseArea
                parent: grid
                z: -1
                anchors.fill: parent
                preventStealing: true
                property point pressAt
                property Item pressedItem: null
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
                    grid.forceActiveFocus(Qt.MouseFocusReason)
                    pressAt = Qt.point(mouse.x, mouse.y)
                    pressModifiers = mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)
                    dragging = false
                    banding = false
                    waits = false
                    doubleActivated = false
                    const at = grid.contentItem.mapFromItem(grid, mouse.x, mouse.y)
                    const idx = grid.indexAt(at.x, at.y)
                    const tile = idx >= 0 ? grid.itemAtIndex(idx) : null
                    pressedItem = tile
                    if (tile) {
                        const local = tile.mapFromItem(grid, mouse.x, mouse.y)
                        onItem = tile.chosen || tile.hitsContent(local.x, local.y)
                    } else {
                        onItem = false
                    }
                    if (onItem && tile) {
                        waits = control.selectedRole !== "" && tile.chosen && !pressModifiers
                        if (!waits) grid.choose(tile.index, pressModifiers)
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
                    } else if (!onItem && !pressModifiers) {
                        grid.choose(-1, Qt.NoModifier)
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
                    const at = grid.contentItem.mapFromItem(grid, mouse.x, mouse.y)
                    const idx = grid.indexAt(at.x, at.y)
                    const tile = idx >= 0 ? grid.itemAtIndex(idx) : null
                    if (!tile) return
                    const local = tile.mapFromItem(grid, mouse.x, mouse.y)
                    if (tile.chosen || tile.hitsContent(local.x, local.y)) {
                        doubleActivated = true
                        control.activated(tile.index)
                    }
                }
            }

            SelectionBand {
                id: band
                parent: grid
                view: grid
                vertical: control.isVertical
                onUpdated: control.updateBand(mouseArea.pressModifiers, false)
                onTouches: (ranges, modifiers, start, current) => control.bandSelectionRequested(ranges, modifiers, start, current)
                onCanceled: control.bandSelectionCanceled()
            }

            PointHandler {
                parent: grid
                acceptedButtons: Qt.RightButton
                onActiveChanged: {
                    if (!active) return
                    grid.forceActiveFocus(Qt.MouseFocusReason)
                    const at = grid.contentItem.mapFromItem(grid, point.position)
                    const idx = grid.indexAt(at.x, at.y)
                    const tile = idx >= 0 ? grid.itemAtIndex(idx) : null
                    const local = tile ? tile.mapFromItem(grid, point.position) : Qt.point(0, 0)
                    const hit = tile && (tile.chosen || tile.hitsContent(local.x, local.y)) ? tile : null
                    if (!hit?.chosen) grid.choose(hit ? hit.index : -1, Qt.NoModifier)
                }
            }
            ContextMenu.enabled: control.menu !== null
            ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) => {
                if (byKeyboard) {
                    openMenu()
                    return
                }
                const local = grid.mapFromGlobal(globalPos)
                const at = grid.contentItem.mapFromItem(grid, local)
                const idx = grid.indexAt(at.x, at.y)
                const tile = idx >= 0 ? grid.itemAtIndex(idx) : null
                const tileLocal = tile ? tile.mapFromItem(grid, local) : Qt.point(0, 0)
                if (tile && (tile.chosen || tile.hitsContent(tileLocal.x, tileLocal.y)))
                    ContextMenu.open(control.menu, grid, globalPos, anchorRect, false)
            }

            delegate: Item {
                id: tile
                required property int index
                required property var model
                readonly property var entry: model?.modelData ?? model ?? null
                readonly property bool chosen: control.selectedRole ? entry?.[control.selectedRole] ?? false : GridView.isCurrentItem
                readonly property bool dropTarget: control.dropIndex === index
                readonly property bool emphasized: grid.activeFocus && Window.active
                readonly property bool accented: dropTarget || (chosen && emphasized)
                readonly property bool current: GridView.isCurrentItem

                objectName: "GridItem/" + String(entry?.[control.nameRole] ?? "")
                width: grid.cellWidth
                height: grid.cellHeight
                Accessible.role: Accessible.ListItem
                Accessible.name: String(entry?.[control.nameRole] ?? "")
                Accessible.selected: chosen
                Accessible.onPressAction: control.activated(index)
                GridView.onPooled: if (mouseArea.pressedItem === tile) mouseArea.pressedItem = null

                function hitsContent(x: real, y: real): bool {
                    const cell = content.item as ItemGridCell
                    return cell ? cell.hitsContent(x, y) : (x >= 0 && y >= 0 && x <= width && y <= height)
                }

                Loader {
                    id: content
                    anchors.fill: parent
                    sourceComponent: control.delegate ?? fallbackCell
                    onLoaded: {
                        const cell = item as ItemGridCell
                        cell.row = Qt.binding(() => tile.index)
                        cell.entry = Qt.binding(() => tile.entry)
                        cell.chosen = Qt.binding(() => tile.chosen)
                        cell.accented = Qt.binding(() => tile.accented)
                        cell.current = Qt.binding(() => tile.current)
                        cell.emphasized = Qt.binding(() => tile.emphasized)
                        cell.dropTarget = Qt.binding(() => tile.dropTarget)
                    }
                }
            }
        }
    }
}
