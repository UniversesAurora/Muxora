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
    // Fallback content insets inside a cell for off-screen rubber-band math.
    property real contentInsetX: 0
    property real contentInsetY: 0
    // What each cell draws: an ItemGridCell.
    property Component delegate: null

    signal activated(index: int)
    signal selectionRequested(index: int, modifiers: int)
    // Indices touched by a rubber-band drag. `start` is true on the first update
    // so the model can snapshot its selection before applying Shift/Ctrl.
    signal bandSelectionRequested(indices: list<int>, modifiers: int, start: bool)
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

    function showItem(index: int) { grid.positionViewAtIndex(index, GridView.Contain) }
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

    function cellIntersectsBand(idx: int, cellX: real, cellY: real): bool {
        const tile = grid.itemAtIndex(idx)
        let left = cellX + contentInsetX
        let top = cellY + contentInsetY
        let right = cellX + grid.cellWidth - contentInsetX
        let bottom = cellY + grid.cellHeight - contentInsetY
        if (tile) {
            const bounds = tile.contentBounds()
            left = cellX + bounds.x
            top = cellY + bounds.y
            right = left + bounds.width
            bottom = top + bounds.height
        }
        return band.bandRight > left && band.bandLeft < right && band.bandBottom > top && band.bandTop < bottom
    }
    function updateBand(modifiers: int, start: bool) {
        const indices = []
        const range = (from, to, size, last) => [Math.max(0, Math.floor(from / size)), Math.min(last, Math.floor((to - 0.001) / size))]
        const [left, right] = range(band.bandLeft, band.bandRight, grid.cellWidth, columns - 1)
        const [top, bottom] = range(band.bandTop, band.bandBottom, grid.cellHeight, rows - 1)
        for (let row = top; row <= bottom; ++row) {
            for (let column = left; column <= right; ++column) {
                const index = isVertical ? row * perLine + column : column * perLine + row
                if (index < grid.count && cellIntersectsBand(index, column * grid.cellWidth, row * grid.cellHeight)) indices.push(index)
            }
        }
        if (!isVertical) indices.sort((a, b) => a - b)
        bandSelectionRequested(indices, modifiers, start)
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
            Connections {
                target: control.keepsPlace ? control.model : null
                function onModelAboutToBeReset() { grid.keptX = grid.contentX; grid.keptY = grid.contentY }
                function onModelReset() {
                    grid.forceLayout()
                    if (control.isVertical) grid.contentY = grid.keptY
                    else grid.contentX = grid.keptX
                    grid.returnToBounds()
                }
            }

            Keys.onPressed: event => {
                if (event.key === Qt.Key_Escape && band.active) {
                    band.stop()
                    mouseArea.banding = false
                    control.bandSelectionRequested([], Qt.ShiftModifier, false)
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
                        if (target >= 0) moveFocusOnly(target)
                        event.accepted = true
                        return
                    }
                    case Qt.Key_Space:
                        if (currentIndex >= 0 && currentIndex < count) {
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
                if (currentItem) control.menu.popup(currentItem, Qt.point(currentItem.width / 2, currentItem.height))
            }

            MouseArea {
                id: mouseArea
                parent: grid
                z: -1
                anchors.fill: parent
                preventStealing: true
                property point pressAt
                property int pressIndex: -1
                property int pressModifiers: Qt.NoModifier
                property bool onItem: false
                property bool waits: false
                property bool dragging: false
                property bool banding: false
                property bool doubleActivated: false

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
                    pressIndex = tile ? tile.index : -1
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
                    if (onItem && pressIndex >= 0) {
                        if (!control.draggable) return
                        dragging = true
                        control.dragStarted(pressIndex)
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
                    if (waits && pressIndex >= 0) {
                        control.selectionRequested(pressIndex, Qt.NoModifier)
                    } else if (!onItem && !pressModifiers) {
                        grid.choose(-1, Qt.NoModifier)
                    }
                }
                onCanceled: {
                    if (banding) {
                        band.stop()
                        banding = false
                        control.bandSelectionRequested([], Qt.ShiftModifier, false)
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
                    if (hit && control.menu) control.menu.popup(grid, point.position.x, point.position.y)
                }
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

                function hitsContent(x: real, y: real): bool {
                    const cell = content.item as ItemGridCell
                    return cell ? cell.hitsContent(x, y) : (x >= 0 && y >= 0 && x <= width && y <= height)
                }
                function contentBounds(): rect {
                    const cell = content.item as ItemGridCell
                    return cell ? cell.contentBounds() : Qt.rect(0, 0, width, height)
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
